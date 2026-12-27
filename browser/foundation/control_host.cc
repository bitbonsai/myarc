#include "myarc/control_host.h"

#include "build/build_config.h"
#if BUILDFLAG(IS_POSIX)
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

#include <cstdint>
#include <limits>
#include <list>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/command_line.h"
#include "base/environment.h"
#include "base/files/file_path.h"
#include "base/files/file_path_watcher.h"
#include "base/files/file_util.h"
#if BUILDFLAG(IS_POSIX)
#include "base/files/scoped_file.h"
#include "base/posix/eintr_wrapper.h"
#endif
#include "base/functional/bind.h"
#include "base/location.h"
#include "base/logging.h"
#include "base/memory/raw_ptr.h"
#include "base/no_destructor.h"
#include "base/strings/string_util.h"
#include "base/strings/utf_string_conversions.h"
#include "base/task/sequenced_task_runner.h"
#include "base/task/single_thread_task_runner.h"
#include "base/task/thread_pool.h"
#include "base/threading/scoped_blocking_call.h"
#include "base/time/time.h"
#include "base/timer/timer.h"
#include "chrome/browser/browser_process.h"
#include "chrome/browser/lifetime/browser_shutdown.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/profiles/profile_attributes_entry.h"
#include "chrome/browser/profiles/profile_attributes_storage.h"
#include "chrome/browser/profiles/profile_manager.h"
#include "chrome/browser/ui/browser_commands.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/browser_window/public/global_browser_collection.h"
#include "chrome/common/pref_names.h"
#include "components/prefs/pref_change_registrar.h"
#include "components/prefs/pref_service.h"
#include "content/public/browser/browser_task_traits.h"
#include "content/public/browser/browser_thread.h"
#include "myarc/agent_profile.h"
#include "myarc/browser_workspace_adapter.h"
#include "myarc/command_ids.h"
#include "myarc/control_prompt.h"
#include "myarc/onboarding_prefs.h"
#include "myarc/settings_window.h"
#include "myarc/test_buildflags.h"
#include "myarc/toast.h"
#include "myarc/workspace_service.h"
#include "ui/base/base_window.h"
#include "ui/views/widget/widget.h"

namespace myarc {
namespace {

// Epoch of the running host; 0 while stopped.
uint64_t g_epoch = 0;

// Client names the user allowed in this browser session. Names come from
// each client's own hello, so this records consent, not identity.
std::set<std::string>& Approved() {
  static base::NoDestructor<std::set<std::string>> approved;
  return *approved;
}

// The raw name of the client the footer shows as active, or empty.
std::string& Active() {
  static base::NoDestructor<std::string> active;
  return *active;
}

base::RepeatingTimer& ActivityTimer() {
  static base::NoDestructor<base::RepeatingTimer> timer;
  return *timer;
}

PrefChangeRegistrar& Registrar() {
  static base::NoDestructor<PrefChangeRegistrar> registrar;
  return *registrar;
}

// A client name waiting for the user's answer, with every hello under that
// name. The first one in the list shows its prompt.
struct Prompt {
  explicit Prompt(uint64_t prompt_id) : id(prompt_id) {}

  const uint64_t id;
  std::string name;
  std::u16string label;
  std::vector<rust::Box<foundation::ControlReply>> hellos;
  std::unique_ptr<ControlPrompt> view;
  // The user had shared tabs when the prompt showed, so "Switch to Agent
  // Space" started unchecked and its answer isn't remembered as the default.
  bool shared_tabs = false;
  base::OneShotTimer timeout;
};

std::list<std::unique_ptr<Prompt>>& Prompts() {
  static base::NoDestructor<std::list<std::unique_ptr<Prompt>>> prompts;
  return *prompts;
}

std::u16string Label(std::string_view text) {
  return base::UTF8ToUTF16(
      std::string(foundation::control_client_label(std::string(text))));
}

std::u16string ClientLabel(std::string_view name) {
  std::u16string label = Label(name);
  return label.empty() ? u"An unnamed tool" : label;
}

// Automated captures and tests launch myArc in the background and expect it
// to stay there, so an approval prompt must not bring the app forward.
bool GuardedLaunch() {
  const base::CommandLine* command_line =
      base::CommandLine::ForCurrentProcess();
  return command_line->HasSwitch("myarc-skip-onboarding") ||
         command_line->HasSwitch("myarc-background-launch");
}

// The most recently active window on screen that isn't private: the prompt
// shows there, and the Agent Profile's window joins its window group.
BrowserWindowInterface* UserWindow() {
  BrowserWindowInterface* found = nullptr;
  GlobalBrowserCollection::GetInstance()->ForEach(
      [&](BrowserWindowInterface* browser) {
        if (!browser->GetProfile()->IsOffTheRecord() &&
            browser->GetWindow()->IsVisible() &&
            BrowserWorkspaceAdapter::ForBrowser(*browser)) {
          found = browser;
        }
        return found == nullptr;
      },
      BrowserCollection::Order::kActivation);
  return found;
}

// The most recently active window of the Agent Profile, shown or not.
// Requests run only there, so agents never reach a user Profile's tabs,
// cookies or logins.
BrowserWindowInterface* AgentWindow() {
  BrowserWindowInterface* found = nullptr;
  GlobalBrowserCollection::GetInstance()->ForEach(
      [&](BrowserWindowInterface* browser) {
        Profile* profile = browser->GetProfile();
        if (!profile->IsOffTheRecord() &&
            IsAgentProfileDir(profile->GetBaseName().AsUTF8Unsafe())) {
          found = browser;
        }
        return found == nullptr;
      },
      BrowserCollection::Order::kActivation);
  return found;
}

BrowserWorkspaceAdapter* AgentAdapter() {
  BrowserWindowInterface* window = AgentWindow();
  return window ? BrowserWorkspaceAdapter::ForBrowser(*window) : nullptr;
}

// space.show_agent: shows the Agent Profile's sidebar and brings its window to
// the front, even when the window was ordered out or the sidebar was hidden.
// The request only runs for a client the user approved, and only the Agent
// Profile's window comes forward.
void PresentAgentWindow() {
  BrowserWindowInterface* window = AgentWindow();
  const AgentWindowPresenter present = GetAgentWindowPresenter();
  if (!window || !present) {
    return;
  }
  present(*window);
}

constexpr char kNoWindowReason[] =
    "No myArc window is open; open one and retry";
constexpr char kNoAgentProfileReason[] =
    "myArc couldn't open the Agent Profile; retry, or restart myArc";
// How long requests wait for the Agent Profile's window to get ready.
constexpr base::TimeDelta kAgentWindowTimeout = base::Seconds(15);
constexpr base::TimeDelta kAgentWindowPoll = base::Milliseconds(100);

// Requests waiting for the Agent Profile's window, oldest first.
std::vector<rust::Box<foundation::ControlReply>>& Waiting() {
  static base::NoDestructor<std::vector<rust::Box<foundation::ControlReply>>>
      waiting;
  return *waiting;
}

// When the wait for the Agent Profile's window began; null while none runs.
base::TimeTicks g_agent_wait_start;

// Set when the user approves an agent while the Agent Space window is not yet
// open, so the window comes forward as soon as it finishes loading.
bool g_present_agent_on_ready = false;

void AnswerRequest(rust::Box<foundation::ControlReply> reply);

void RefuseWaiting(const std::string& reason) {
  g_agent_wait_start = base::TimeTicks();
  g_present_agent_on_ready = false;
  for (auto& reply : std::exchange(Waiting(), {})) {
    foundation::refuse_control_request(*reply, reason);
  }
}

// Answers the waiting requests once the Agent Profile's window is ready.
void PollAgentWindow() {
  if (g_agent_wait_start.is_null()) {
    return;
  }
  BrowserWorkspaceAdapter* adapter = AgentAdapter();
  if (adapter && adapter->ready()) {
    g_agent_wait_start = base::TimeTicks();
    const bool present_now = std::exchange(g_present_agent_on_ready, false);
    for (auto& reply : std::exchange(Waiting(), {})) {
      AnswerRequest(std::move(reply));
    }
    if (present_now) {
      PresentAgentWindow();
    }
    return;
  }
  if (base::TimeTicks::Now() - g_agent_wait_start > kAgentWindowTimeout) {
    RefuseWaiting(kNoAgentProfileReason);
    return;
  }
  base::SingleThreadTaskRunner::GetCurrentDefault()->PostDelayedTask(
      FROM_HERE, base::BindOnce(&PollAgentWindow), kAgentWindowPoll);
}

// Launch never shows Chromium's Profile picker for the extra Profile, and
// Profile menus show it by its own name. A value set before stays.
void PrepareAgentProfile(Profile& agent) {
  PrefService* local_state = g_browser_process->local_state();
  if (local_state &&
      !local_state->HasPrefPath(prefs::kBrowserShowProfilePickerOnStartup)) {
    local_state->SetBoolean(prefs::kBrowserShowProfilePickerOnStartup, false);
  }
  ProfileAttributesEntry* entry = g_browser_process->profile_manager()
                                      ->GetProfileAttributesStorage()
                                      .GetProfileAttributesWithPath(
                                          agent.GetPath());
  if (entry && entry->GetLocalProfileName() != kAgentProfileName) {
    entry->SetLocalProfileName(kAgentProfileName, /*is_default_name=*/false);
  }
}

void OnAgentProfileLoaded(Profile* agent) {
  if (g_agent_wait_start.is_null()) {
    return;
  }
  BrowserWindowInterface* user = UserWindow();
  const AgentWindowOpener open = GetAgentWindowOpener();
  if (!agent || !open) {
    RefuseWaiting(kNoAgentProfileReason);
    return;
  }
  if (!user) {
    RefuseWaiting(kNoWindowReason);
    return;
  }
  PrepareAgentProfile(*agent);
  if (!open(*user, *agent)) {
    RefuseWaiting(kNoAgentProfileReason);
    return;
  }
  PollAgentWindow();
}

// Holds `reply` until the Agent Profile has a ready window, loading the
// Profile, creating it the first time, and opening its window ordered out.
void WaitForAgentWindow(rust::Box<foundation::ControlReply> reply) {
  Waiting().push_back(std::move(reply));
  if (!g_agent_wait_start.is_null()) {
    return;
  }
  g_agent_wait_start = base::TimeTicks::Now();
  if (AgentAdapter()) {
    // The window is there and still getting ready.
    PollAgentWindow();
    return;
  }
  ProfileManager* manager = g_browser_process->profile_manager();
  if (!manager) {
    RefuseWaiting(kNoAgentProfileReason);
    return;
  }
  manager->CreateProfileAsync(
      manager->user_data_dir().AppendASCII(kAgentProfileDir),
      base::BindOnce(&OnAgentProfileLoaded));
}

// Tells every window to redraw its footer and Space title.
void NotifyWindows() {
  GlobalBrowserCollection::GetInstance()->ForEach(
      [](BrowserWindowInterface* browser) {
        if (auto* adapter = BrowserWorkspaceAdapter::ForBrowser(*browser)) {
          adapter->NotifyControlChanged();
        }
        return true;
      });
}

void PollActivity() {
  std::string active(foundation::active_control_client());
  if (active != Active()) {
    Active() = std::move(active);
    NotifyWindows();
  }
}

void ShowNextPrompt();

// The user answered the first prompt, or it closed or ran out of time.
void FinishPrompt(uint64_t prompt_id, ControlPrompt::Answer answer) {
  auto& prompts = Prompts();
  if (prompts.empty() || prompts.front()->id != prompt_id) {
    return;
  }
  std::unique_ptr<Prompt> prompt = std::move(prompts.front());
  prompts.pop_front();
  prompt->timeout.Stop();
  prompt->view->Cancel();
  if (answer == ControlPrompt::Answer::kAllow) {
    Approved().insert(prompt->name);
    const bool show_agent = prompt->view->option_checked();
    if (!prompt->shared_tabs && g_browser_process &&
        g_browser_process->local_state()) {
      SetShowAgentOnAllow(g_browser_process->local_state(), show_agent);
    }
    if (show_agent && !GuardedLaunch()) {
      if (AgentWindow()) {
        PresentAgentWindow();
      } else {
        g_present_agent_on_ready = true;
      }
    }
  }
  for (auto& hello : prompt->hellos) {
    switch (answer) {
      case ControlPrompt::Answer::kAllow:
        foundation::decide_control_hello(*hello, true);
        break;
      case ControlPrompt::Answer::kDecline:
        foundation::decide_control_hello(*hello, false);
        break;
      case ControlPrompt::Answer::kClosed:
        foundation::refuse_control_request(
            *hello,
            "the myArc window closed before anyone answered; try again");
        break;
    }
  }
  // The prompt's view may be running this; destroy it after it unwinds.
  base::SingleThreadTaskRunner::GetCurrentDefault()->DeleteSoon(
      FROM_HERE, std::move(prompt));
  base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, base::BindOnce(&ShowNextPrompt));
}

// The client already got "denied: waiting for approval timed out".
void TimeOutPrompt(uint64_t prompt_id) {
  auto& prompts = Prompts();
  if (prompts.empty() || prompts.front()->id != prompt_id) {
    return;
  }
  prompts.front()->view->Cancel();
  base::SingleThreadTaskRunner::GetCurrentDefault()->DeleteSoon(
      FROM_HERE, std::move(prompts.front()));
  prompts.pop_front();
  ShowNextPrompt();
}

void ShowNextPrompt() {
  auto& prompts = Prompts();
  while (!prompts.empty()) {
    Prompt& prompt = *prompts.front();
    if (prompt.view) {
      return;
    }
    std::erase_if(prompt.hellos, [](const auto& hello) {
      return !foundation::control_request_live(*hello);
    });
    BrowserWindowInterface* user = UserWindow();
    views::Widget* widget =
        user ? views::Widget::GetWidgetForNativeWindow(
                   user->GetWindow()->GetNativeWindow())
             : nullptr;
    if (prompt.hellos.empty() || !widget) {
      for (auto& hello : prompt.hellos) {
        foundation::refuse_control_request(*hello, kNoWindowReason);
      }
      prompts.pop_front();
      continue;
    }
    if (!GuardedLaunch()) {
      // A client run from a terminal asks while myArc is in the background; the
      // card would wait unseen behind the terminal. Show it in front instead.
      widget->Activate();
    }
    // An agent the user shared tabs with works in those tabs, so switching
    // to the Agent Space would show an empty Space.
    prompt.shared_tabs =
        !BrowserWorkspaceAdapter::CollectSharedAgentTabs().empty();
    const bool show_agent_default =
        !prompt.shared_tabs &&
        ShouldShowAgentOnAllow(
            g_browser_process ? g_browser_process->local_state() : nullptr);
    prompt.view = std::make_unique<ControlPrompt>(
        *widget, prompt.label, show_agent_default, prompt.shared_tabs,
        base::BindOnce(&FinishPrompt, prompt.id));
    // A little after the client's own deadline, which answers it.
    prompt.timeout.Start(
        FROM_HERE,
        base::Milliseconds(foundation::control_approval_timeout_ms()) +
            base::Seconds(1),
        base::BindOnce(&TimeOutPrompt, prompt.id));
    return;
  }
}

// A client finished its hello. A name the user allowed in this session
// passes at once; any other waits for the prompt.
void AnswerHello(rust::Box<foundation::ControlReply> reply) {
  std::string name(foundation::control_hello_name(*reply));
  if (Approved().contains(name)) {
    foundation::decide_control_hello(*reply, true);
    return;
  }
  if (IsControlAutoApproveEnabled()) {
    LOG(INFO) << "Auto-approving browser control client: "
              << base::UTF16ToUTF8(ClientLabel(name));
    Approved().insert(name);
    foundation::decide_control_hello(*reply, true);
    return;
  }
  auto& prompts = Prompts();
  for (auto& prompt : prompts) {
    if (prompt->name == name) {
      prompt->hellos.push_back(std::move(reply));
      return;
    }
  }
  static uint64_t next_prompt_id = 0;
  CHECK_LT(next_prompt_id, std::numeric_limits<uint64_t>::max());
  auto prompt = std::make_unique<Prompt>(++next_prompt_id);
  prompt->label = ClientLabel(name);
  prompt->name = std::move(name);
  prompt->hellos.push_back(std::move(reply));
  prompts.push_back(std::move(prompt));
  ShowNextPrompt();
}

// Runs one request on the UI thread against the Agent Profile's workspace,
// or hands a hello to the approval prompt.
void AnswerRequest(rust::Box<foundation::ControlReply> reply) {
  DCHECK_CURRENTLY_ON(content::BrowserThread::UI);
  if (!foundation::control_request_live(*reply)) {
    return;
  }
  if (foundation::is_control_hello(*reply)) {
    AnswerHello(std::move(reply));
    return;
  }
  BrowserWorkspaceAdapter* adapter = AgentAdapter();
  if (!adapter || !adapter->ready() || !g_agent_wait_start.is_null()) {
    // Queued behind earlier requests, so they keep their order.
    WaitForAgentWindow(std::move(reply));
    return;
  }
  adapter->AnswerControlRequest(std::move(reply));
  if (adapter->TakeShowAgentRequest()) {
    PresentAgentWindow();
  }
}

// Background thread: binds the endpoint, then hands requests and hellos to
// the UI thread until the host stops.
void ServeControl(uint64_t epoch,
                  scoped_refptr<base::SingleThreadTaskRunner> ui) {
  base::ScopedBlockingCall blocking(FROM_HERE, base::BlockingType::WILL_BLOCK);
  const rust::String error = foundation::start_control_host(epoch);
  if (!error.empty()) {
    LOG(ERROR) << "Browser control is off: " << std::string(error);
    return;
  }
  while (true) {
    auto reply = foundation::next_control_request(epoch);
    if (!foundation::has_control_request(*reply)) {
      return;
    }
    ui->PostTask(FROM_HERE, base::BindOnce(&AnswerRequest, std::move(reply)));
  }
}

constexpr char kControlOffToastId[] = "agent_control_off";
constexpr base::TimeDelta kControlOffToastFor = base::Seconds(8);
// Agents retry, so the toast shows at most this often.
constexpr base::TimeDelta kControlOffToastEvery = base::Minutes(10);

void OpenAgentControlSettings(base::WeakPtr<BrowserWindowInterface> browser) {
  if (!browser) {
    return;
  }
  // The open Settings window may belong to another window of this Profile.
  if (!SettingsWindow::ActivateOpen(browser->GetProfile()->GetOriginalProfile(),
                                    /*inactive=*/false)) {
    chrome::ExecuteCommand(browser.get(), IDC_MYARC_HELP_RESTORE_DATA);
  }
  SettingsWindow::ShowAgentControlInOpen();
}

// UI thread. A client found no endpoint. Only tells the user: control stays
// off until they turn it on themselves.
void OnControlHint() {
  PrefService* local_state = g_browser_process->local_state();
  if (!local_state || IsControlEnabled(local_state) ||
      browser_shutdown::IsTryingToQuit()) {
    return;
  }
  // The welcome covers the window and offers the same setup.
  const auto tour = ReadOnboardingTour(*local_state);
  if (tour && std::string(tour->state) != "complete") {
    return;
  }
  static base::TimeTicks last_shown;
  const base::TimeTicks now = base::TimeTicks::Now();
  if (!last_shown.is_null() && now - last_shown < kControlOffToastEvery) {
    return;
  }
  BrowserWindowInterface* user = UserWindow();
  views::Widget* widget =
      user ? views::Widget::GetWidgetForNativeWindow(
                 user->GetWindow()->GetNativeWindow())
           : nullptr;
  if (!widget) {
    return;
  }
  last_shown = now;
  ToastSpec spec;
  spec.id = kControlOffToastId;
  spec.title = u"An agent tried to connect to myArc";
  spec.subtitle = u"Agent Control is turned off.";
  spec.primary_label = u"Open Settings";
  spec.on_primary =
      base::BindOnce(&OpenAgentControlSettings, user->GetWeakPtr());
  spec.show_close = true;
  spec.duration = kControlOffToastFor;
  ShowToast(widget, std::move(spec));
}

// Background sequence: watches for the empty file `myarc` leaves in the
// control directory when it finds no endpoint, for as long as myArc runs.
void WatchControlHint(scoped_refptr<base::SingleThreadTaskRunner> ui) {
  const std::string path(foundation::control_hint_path());
  if (path.empty()) {
    return;
  }
  // Never destroyed: its sequence may not run again at shutdown.
  static base::NoDestructor<base::FilePathWatcher> watcher;
  const bool watching = watcher->Watch(
      base::FilePath(path), base::FilePathWatcher::Type::kNonRecursive,
      base::BindRepeating(
          [](scoped_refptr<base::SingleThreadTaskRunner> ui,
             const base::FilePath&, bool error) {
            // Removing the file reports a change too, with nothing to take.
            if (!error && foundation::take_control_hint()) {
              ui->PostTask(FROM_HERE, base::BindOnce(&OnControlHint));
            }
          },
          std::move(ui)));
  LOG_IF(WARNING, !watching) << "Not watching for refused control clients";
  // One left while myArc wasn't running says nothing about now.
  foundation::take_control_hint();
}

void OnControlPrefChanged() {
  if (IsControlEnabled(g_browser_process->local_state())) {
    DismissToastById(kControlOffToastId);
    if (!browser_shutdown::IsTryingToQuit()) {
      MaybeStartControlHost();
    }
    NotifyWindows();
    return;
  }
  StopControlHost();
  // Turning control off forgets this session's approvals, session-only
  // auto-approve consent and every shared-tab grant, and lets go of pages
  // stopped at a dialog no agent can answer now.
  Approved().clear();
  SetControlAutoApproveForSession(false);
  BrowserWorkspaceAdapter::RevokeAllSharedAgentTabs();
  BrowserWorkspaceAdapter::ReleaseAgentTabs();
  NotifyWindows();
}

#if BUILDFLAG(MYARC_TEST_HOOKS)
#if BUILDFLAG(IS_POSIX)
// Test hooks: a test writes one word to $MYARC_CONTROL_DIR/test-hook and the
// browser runs it and removes the file. "allow" and "decline" press the
// prompt's buttons, "stop" stops the active client, and "control-on" and
// "control-off" flip the Settings switch's pref.
// Whether |info| is of |type|, owned by this user and has exactly |mode|.
bool OwnStat(const struct stat& info, mode_t type, mode_t mode) {
  return (info.st_mode & S_IFMT) == type && info.st_uid == geteuid() &&
         (info.st_mode & 07777) == mode;
}

// Reads and removes the hook file only when its folder is this user's own
// mode 0700 directory and the file this user's own mode 0600 regular file,
// neither a symlink, as the control server requires of its own files.
std::string TakeTestHook(const base::FilePath& path) {
  struct stat info;
  if (lstat(path.DirName().value().c_str(), &info) != 0 ||
      !OwnStat(info, S_IFDIR, 0700)) {
    return {};
  }
  base::ScopedFD fd(HANDLE_EINTR(
      open(path.value().c_str(), O_RDONLY | O_NOFOLLOW | O_CLOEXEC)));
  if (!fd.is_valid() || fstat(fd.get(), &info) != 0 ||
      !OwnStat(info, S_IFREG, 0600)) {
    return {};
  }
  char buffer[64];
  const ssize_t read_bytes =
      HANDLE_EINTR(read(fd.get(), buffer, sizeof(buffer)));
  if (read_bytes < 0) {
    return {};
  }
  base::DeleteFile(path);
  return std::string(base::TrimWhitespaceASCII(
      std::string_view(buffer, static_cast<size_t>(read_bytes)),
      base::TRIM_ALL));
}
#else
std::string TakeTestHook(const base::FilePath& path) {
  (void)path;
  return {};
}
#endif  // BUILDFLAG(IS_POSIX)

void RunTestHook(const std::string& hook) {
  if (hook.empty()) {
    return;
  }
  LOG(WARNING) << "myArc control test hook: " << hook;
  if (hook == "allow" || hook == "decline") {
    auto& prompts = Prompts();
    if (!prompts.empty() && prompts.front()->view) {
      prompts.front()->view->PressForTesting(hook == "allow");
    }
  } else if (hook == "stop") {
    StopControlClient();
  } else if (hook == "control-on" || hook == "control-off") {
    g_browser_process->local_state()->SetBoolean(kControlEnabledPref,
                                                 hook == "control-on");
  }
}

void StartTestHooks() {
  const std::optional<std::string> dir =
      base::Environment::Create()->GetVar("MYARC_CONTROL_DIR");
  if (!dir || dir->empty()) {
    return;
  }
  static base::NoDestructor<base::RepeatingTimer> poll;
  const base::FilePath path = base::FilePath(*dir).Append("test-hook");
  poll->Start(FROM_HERE, base::Milliseconds(300),
              base::BindRepeating(
                  [](const base::FilePath& path) {
                    base::ThreadPool::PostTaskAndReplyWithResult(
                        FROM_HERE, {base::MayBlock()},
                        base::BindOnce(&TakeTestHook, path),
                        base::BindOnce(&RunTestHook));
                  },
                  path));
}
#endif  // BUILDFLAG(MYARC_TEST_HOOKS)

}  // namespace

void MaybeStartControlHost() {
  DCHECK_CURRENTLY_ON(content::BrowserThread::UI);
  PrefService* local_state = g_browser_process->local_state();
  if (local_state && !Registrar().prefs()) {
    Registrar().Init(local_state);
    Registrar().Add(kControlEnabledPref,
                    base::BindRepeating(&OnControlPrefChanged));
    // Automated launches leave the default directory's hint to the user's own
    // myArc.
    if (!GuardedLaunch() ||
        base::Environment::Create()->HasVar("MYARC_CONTROL_DIR")) {
      base::ThreadPool::CreateSequencedTaskRunner(
          {base::MayBlock(), base::TaskPriority::USER_VISIBLE,
           base::TaskShutdownBehavior::CONTINUE_ON_SHUTDOWN})
          ->PostTask(FROM_HERE,
                     base::BindOnce(&WatchControlHint,
                                    content::GetUIThreadTaskRunner({})));
    }
#if BUILDFLAG(MYARC_TEST_HOOKS)
    StartTestHooks();
#endif
  }
  if (g_epoch || !IsControlEnabled(local_state)) {
    return;
  }
  g_epoch = foundation::enable_control_host();
  if (!g_epoch) {
    return;
  }
  ActivityTimer().Start(FROM_HERE, base::Seconds(1),
                        base::BindRepeating(&PollActivity));
  base::ThreadPool::PostTask(
      FROM_HERE,
      {base::MayBlock(), base::TaskPriority::BEST_EFFORT,
       base::TaskShutdownBehavior::CONTINUE_ON_SHUTDOWN},
      base::BindOnce(&RefreshAgentSkillIfInstalled));
  base::ThreadPool::CreateSingleThreadTaskRunner(
      {base::MayBlock(), base::TaskShutdownBehavior::CONTINUE_ON_SHUTDOWN},
      base::SingleThreadTaskRunnerThreadMode::DEDICATED)
      ->PostTask(FROM_HERE, base::BindOnce(&ServeControl, g_epoch,
                                           content::GetUIThreadTaskRunner({})));
}

void StopControlHost() {
  DCHECK_CURRENTLY_ON(content::BrowserThread::UI);
  if (!g_epoch) {
    return;
  }
  g_epoch = 0;
  foundation::stop_control_host();
  // The stopped host answered every waiting hello already.
  Prompts().clear();
  // And its requests: nobody waits for them now.
  Waiting().clear();
  g_agent_wait_start = base::TimeTicks();
  ActivityTimer().Stop();
  if (!Active().empty()) {
    Active().clear();
    NotifyWindows();
  }
}

std::u16string ActiveControlClient(const Profile& profile) {
  // Every window's footer lists the agent Space, so every regular window
  // marks it.
  if (Active().empty() || profile.IsOffTheRecord()) {
    return {};
  }
  return ClientLabel(Active());
}

void StopControlClient() {
  DCHECK_CURRENTLY_ON(content::BrowserThread::UI);
  const std::string name = Active();
  if (name.empty()) {
    return;
  }
  Approved().erase(name);
  foundation::revoke_control_client(name);
  Active().clear();
  NotifyWindows();
}

}  // namespace myarc
