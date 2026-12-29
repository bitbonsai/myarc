#include "myarc/onboarding_controller.h"

#include <algorithm>
#include <memory>
#include <optional>
#include <string>
#include <utility>

#include "base/command_line.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/location.h"
#include "base/logging.h"
#include "base/strings/string_number_conversions.h"
#include "base/task/single_thread_task_runner.h"
#include "base/task/thread_pool.h"
#include "base/time/time.h"
#include "build/build_config.h"
#include "chrome/browser/browser_process.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/shell_integration.h"
#include "chrome/browser/ui/chrome_pages.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface_iterator.h"
#include "components/prefs/pref_service.h"
#include "myarc/agent_profile.h"
#include "myarc/arc_import.h"
#include "myarc/browser_workspace_adapter.h"
#include "myarc/control_prefs.h"
#include "myarc/onboarding_prefs.h"
#include "myarc/sidebar_tint.h"
#include "myarc/test_buildflags.h"
#include "myarc/toast.h"
#include "myarc/workspace_service.h"
#include "ui/color/color_id.h"
#include "ui/color/color_provider.h"
#include "ui/compositor/compositor.h"
#include "ui/compositor/compositor_observer.h"
#include "ui/display/display.h"
#include "ui/display/screen.h"
#include "ui/gfx/animation/animation.h"
#include "ui/gfx/color_utils.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/views/focus/focus_manager.h"
#include "ui/views/view.h"
#include "ui/views/widget/widget.h"
#include "url/gurl.h"

#if BUILDFLAG(IS_LINUX)
#include <stdlib.h>

#include "base/environment.h"
#include "base/process/launch.h"
#include "chrome/common/channel_info.h"
#endif

namespace myarc {

namespace {

// The quick start page the welcome's end opens on a fresh workspace.
constexpr char kQuickStartUrl[] = "https://myarc.dev/welcome/";

using EventKind = foundation::OnboardingEventKind;

// The window showing the welcome, so a second window doesn't show it too.
OnboardingController* g_welcome_window = nullptr;

// The sidebar's rows start to settle this long into the sheet's exit, once
// the dim has mostly lifted.
constexpr base::TimeDelta kRowsDelay = base::Milliseconds(200);

#if BUILDFLAG(IS_LINUX)
// Checks, or first sets, the default browser with BROWSER and
// XDG_CURRENT_DESKTOP unset, matching Settings > General and
// omarchy-default-browser. On Hyprland, Chromium's DefaultBrowserWorker runs
// xdg-settings with XDG_CURRENT_DESKTOP=Hyprland, which reads
// hyprland-mimeapps.list (omarchy-browser.desktop) and corrupts
// x-scheme-handler/http in mimeapps.list. Blocks.
shell_integration::DefaultWebClientState DefaultBrowserWithoutDesktop(
    bool set) {
  const std::unique_ptr<base::Environment> env = base::Environment::Create();
  const std::string desktop_file = chrome::GetDesktopName(env.get());
  const auto run = [&desktop_file](const std::string& verb,
                                   std::string* output) {
    const std::vector<std::string> argv = {
        "env",          "-u", "BROWSER",             "-u", "XDG_CURRENT_DESKTOP",
        "xdg-settings", verb, "default-web-browser", desktop_file};
    int exit_code = EXIT_FAILURE;
    return base::GetAppOutputWithExitCode(argv, output, &exit_code) &&
           exit_code == EXIT_SUCCESS;
  };
  std::string output;
  if (set && !run("set", &output)) {
    LOG(WARNING) << "xdg-settings couldn't make myArc the default browser";
  }
  output.clear();
  if (!run("check", &output)) {
    return shell_integration::UNKNOWN_DEFAULT;
  }
  return output.starts_with("yes") ? shell_integration::IS_DEFAULT
                                   : shell_integration::NOT_DEFAULT;
}
#endif

#if BUILDFLAG(MYARC_TEST_HOOKS)
constexpr char kMyarcTestOnboarding[] = "myarc-test-onboarding";
constexpr char kMyarcTestOnboardingEvent[] = "myarc-test-onboarding-event";
constexpr char kMyarcTestOnboardingEventDelay[] =
    "myarc-test-onboarding-event-delay";
constexpr char kMyarcTestOnboardingShowDelay[] =
    "myarc-test-onboarding-show-delay";
constexpr char kMyarcTestReduceMotion[] = "myarc-test-reduce-motion";
constexpr char kMyarcTestOnboardingImport[] = "myarc-test-onboarding-import";
constexpr char kMyarcTestOnboardingHold[] = "myarc-test-onboarding-hold";
constexpr char kMyarcTestMuteSound[] = "myarc-test-mute-sound";
constexpr char kMyarcTestReplayIntro[] = "myarc-test-replay-intro";

// The switch's milliseconds, or `fallback`, up to 30 seconds.
base::TimeDelta SwitchDelay(const char* name, int fallback) {
  int ms = fallback;
  if (!base::StringToInt(
          base::CommandLine::ForCurrentProcess()->GetSwitchValueASCII(name),
          &ms)) {
    ms = fallback;
  }
  return base::Milliseconds(std::clamp(ms, 0, 30000));
}
#endif  // BUILDFLAG(MYARC_TEST_HOOKS)

PrefService* LocalState() {
  return g_browser_process ? g_browser_process->local_state() : nullptr;
}

foundation::OnboardingEvent Event(EventKind kind) {
  return foundation::OnboardingEvent{kind, {}, {}};
}

// The workspace adapter of `profile`'s most recently used window.
BrowserWorkspaceAdapter* AdapterFor(Profile* profile) {
  BrowserWorkspaceAdapter* adapter = nullptr;
  ForEachCurrentBrowserWindowInterfaceOrderedByActivation(
      [&](BrowserWindowInterface* browser) {
        if (browser->GetProfile() == profile) {
          adapter = BrowserWorkspaceAdapter::ForBrowser(*browser);
        }
        return !adapter;
      });
  return adapter;
}

// `space`'s theme in `profile`'s workspace; none for an unthemed Space, which
// shows the default tint.
std::optional<SpaceTheme> ThemeOf(Profile& profile, uint64_t space) {
  const auto snapshot = WorkspaceService::ForProfile(profile).ExportSnapshot();
  if (!snapshot || !space) {
    return std::nullopt;
  }
  for (const auto& record : snapshot->spaces) {
    if (record.id == space && record.theme.set) {
      return SpaceTheme{
          .color = SkColorSetA(record.theme.color, SK_AlphaOPAQUE),
          .opacity = record.theme.opacity,
          .color2 = record.theme.color_2_set
                        ? std::optional(
                              SkColorSetA(record.theme.color_2, SK_AlphaOPAQUE))
                        : std::nullopt,
          .grain = record.theme.grain,
          .angle = record.theme.angle_set
                       ? std::optional(static_cast<int>(record.theme.angle))
                       : std::nullopt};
    }
  }
  return std::nullopt;
}

// The welcome window's frame in `work`, a display's visible area: 16:10,
// as wide as three quarters of the area allows, at most 1440 pt, centred.
gfx::Rect WelcomeFrame(const gfx::Rect& work) {
  const int width =
      std::min({work.width() * 3 / 4, work.height() * 3 / 4 * 16 / 10, 1440});
  gfx::Rect frame = work;
  frame.ClampToCenteredSize(gfx::Size(width, width * 10 / 16));
  return frame;
}

// Let's go with Set up CLI & MCP checked: the same installer and switch as
// Settings > Advanced > Agent Control. The install runs in the background, so
// the reveal never waits for it.
void SetUpCliAndMcp(PrefService& local_state) {
  EnableControl(&local_state);
  base::ThreadPool::PostTaskAndReplyWithResult(
      FROM_HERE,
      {base::MayBlock(), base::TaskPriority::USER_VISIBLE,
       base::TaskShutdownBehavior::CONTINUE_ON_SHUTDOWN},
      base::BindOnce(&InstallCliSkillAndMcp),
      base::BindOnce([](AgentSetupResult result) {
        LOG_IF(ERROR, !result.error.empty())
            << "CLI install failed: " << result.error;
      }));
}

}  // namespace

// The compositor frames the window starts during the reveal, and the longest
// gap between two of them.
class RevealFrames : public ui::CompositorObserver {
 public:
  explicit RevealFrames(ui::Compositor* compositor) {
    observation_.Observe(compositor);
  }

  int frames() const { return frames_; }
  base::TimeDelta longest_gap() const { return longest_gap_; }

  // ui::CompositorObserver:
  void OnCompositingStarted(ui::Compositor* compositor,
                            base::TimeTicks start_time) override {
    if (!last_.is_null()) {
      longest_gap_ = std::max(longest_gap_, start_time - last_);
    }
    last_ = start_time;
    ++frames_;
  }
  void OnCompositingShuttingDown(ui::Compositor* compositor) override {
    observation_.Reset();
  }

 private:
  int frames_ = 0;
  base::TimeTicks last_;
  base::TimeDelta longest_gap_;
  base::ScopedObservation<ui::Compositor, ui::CompositorObserver> observation_{
      this};
};

OnboardingController::OnboardingController(Profile& profile,
                                           views::View& host,
                                           views::View& area,
                                           base::RepeatingClosure restore_focus,
                                           SettleRowsCallback settle_rows,
                                           SelectSpaceCallback select_space)
    : profile_(&profile),
      host_(&host),
      area_(&area),
      restore_focus_(std::move(restore_focus)),
      settle_rows_(std::move(settle_rows)),
      select_space_(std::move(select_space)) {
  area_observation_.Observe(&area);
#if BUILDFLAG(MYARC_TEST_HOOKS)
  if (base::CommandLine::ForCurrentProcess()->HasSwitch(
          kMyarcTestReplayIntro)) {
    base::SingleThreadTaskRunner::GetCurrentDefault()->PostDelayedTask(
        FROM_HERE,
        base::BindOnce(&OnboardingController::PlayIntro,
                       weak_factory_.GetWeakPtr()),
        SwitchDelay(kMyarcTestReplayIntro, 3000));
  }
#endif  // BUILDFLAG(MYARC_TEST_HOOKS)
}

OnboardingController::~OnboardingController() {
  weak_factory_.InvalidateWeakPtrs();
  // The import dialog closes with the window, and its Cancel changes
  // nothing, so the record goes back to the welcome.
  if (importing_) {
    if (PrefService* local_state = LocalState()) {
      FeedOnboardingEvent(*local_state, Event(EventKind::WindowClosed));
    }
  }
  CloseWelcome();
}

void OnboardingController::Refresh() {
  PrefService* local_state = LocalState();
  // PlayIntro()'s welcome isn't the record's, so a refresh leaves it be.
  if (showcase_ || importing_ || recolouring_ || report_open_ || revealing_ ||
      awaiting_go_ || !local_state) {
    return;
  }
  // The agent's window is not the user's. A welcome that is still pending
  // waits for one of their windows, so an agent never works under it.
  if (IsAgentProfileDir(profile_->GetPath().BaseName().AsUTF8Unsafe())) {
    return;
  }
  const auto tour = ReadOnboardingTour(*local_state);
  if (!tour) {
    return;
  }
  const std::string state(tour->state);
  if (state == "welcome") {
    if (!sheet_ && !g_welcome_window) {
      ShowWelcome(tour->offers_import);
    }
    return;
  }
  if (state == "reveal") {
    StartReveal();
    return;
  }
  // Another window may have ended the welcome.
  CloseWelcome();
}

bool OnboardingController::Active() const {
  if (sheet_ || intro_ || importing_ || recolouring_ || report_open_ ||
      revealing_ || g_welcome_window) {
    return true;
  }
  PrefService* local_state = LocalState();
  const auto tour =
      local_state ? ReadOnboardingTour(*local_state) : std::nullopt;
  return tour && std::string(tour->state) != "complete";
}

void OnboardingController::Replay() {
  PrefService* local_state = LocalState();
  if (!local_state || importing_ || recolouring_ || report_open_) {
    return;
  }
  // The welcome may show in another window: this one takes it over.
  if (g_welcome_window && g_welcome_window != this) {
    g_welcome_window->CloseWelcome();
  }
  CloseWelcome();
  replaying_ = true;
  Run(Feed(*local_state, Event(EventKind::Replay)));
  replaying_ = false;
}

// static
void OnboardingController::ReplayRecord() {
  if (PrefService* local_state = LocalState()) {
    // A replay never ends the welcome, so it never opens the quick start page.
    FeedOnboardingEvent(*local_state, Event(EventKind::Replay));
  }
}

void OnboardingController::OnViewBoundsChanged(views::View* observed_view) {
  // The welcome covers the whole window, sidebar and toolbar included.
  if (sheet_ && host_) {
    sheet_->SetBoundsRect(host_->GetLocalBounds());
  }
}

void OnboardingController::OnViewIsDeleting(views::View* observed_view) {
  CloseWelcome();
  area_observation_.Reset();
  area_ = nullptr;
}

void OnboardingController::ShowWelcome(bool offers_import) {
  if (sheet_) {
    sheet_->TakeFocus();
    return;
  }
  if (!host_ || !area_ || (g_welcome_window && g_welcome_window != this)) {
    return;
  }
  g_welcome_window = this;
#if BUILDFLAG(MYARC_TEST_HOOKS)
  // Holds the sheet back, so a frame capture can start before its intro.
  if (!test_show_delayed_ && base::CommandLine::ForCurrentProcess()->HasSwitch(
                                 kMyarcTestOnboardingShowDelay)) {
    test_show_delayed_ = true;
    base::SingleThreadTaskRunner::GetCurrentDefault()->PostDelayedTask(
        FROM_HERE,
        base::BindOnce(&OnboardingController::ShowWelcome,
                       weak_factory_.GetWeakPtr(), offers_import),
        SwitchDelay(kMyarcTestOnboardingShowDelay, 0));
    return;
  }
  if (base::CommandLine::ForCurrentProcess()->HasSwitch(
          kMyarcTestReduceMotion)) {
    gfx::Animation::SetPrefersReducedMotionForTesting(true);
  }
#endif  // BUILDFLAG(MYARC_TEST_HOOKS)
  sheet_ = host_->AddChildView(std::make_unique<WelcomeView>(
      base::BindRepeating(
          [](base::WeakPtr<OnboardingController> controller,
             WelcomeView::Action action) {
            // Posted: the press runs inside the button, which closing the
            // sheet deletes.
            base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
                FROM_HERE, base::BindOnce(&OnboardingController::OnAction,
                                          controller, action));
          },
          weak_factory_.GetWeakPtr()),
      base::BindRepeating(
          [](base::WeakPtr<OnboardingController> controller,
             foundation::BrowserImportKind kind, const std::u16string&) {
            base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
                FROM_HERE, base::BindOnce(&OnboardingController::ImportFrom,
                                          controller, kind));
          },
          weak_factory_.GetWeakPtr())));
  OnViewBoundsChanged(area_);
  sheet_->SetImportOffered(offers_import);
  // Checked unless the user turned Agent Control off before a replay.
  if (PrefService* local_state = LocalState()) {
    sheet_->SetCliChecked(!WasControlTurnedOff(local_state));
  }
  // New-window setup can still replace the frame in this task, especially
  // after closing the last window. Size and play once that setup finishes.
  base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, base::BindOnce(&OnboardingController::StartWelcome,
                                weak_factory_.GetWeakPtr(),
                                std::exchange(replaying_, false)));
}

void OnboardingController::StartWelcome(bool replay) {
  if (!sheet_ || !host_ || !host_->GetWidget()) {
    return;
  }
  if (!showcase_) {
    display::Screen* screen = display::Screen::Get();
    const gfx::Rect work = (replay ? screen->GetDisplayNearestView(
                                         host_->GetWidget()->GetNativeView())
                                   : screen->GetPrimaryDisplay())
                               .work_area();
    // Reduce Motion skips the blob, not the window's final size.
    host_->GetWidget()->SetBounds(WelcomeFrame(work));
  }
  OnViewBoundsChanged(area_);
  // The sound, the desktop dim and the blob start together at t = 0 of
  // welcome_timeline.h, the blob grows into the window and the welcome plays
  // on the same times. Reduce Motion plays it at once, as a fade, silently.
  base::TimeTicks start = base::TimeTicks::Now();
#if BUILDFLAG(IS_MAC)
  if (!gfx::Animation::PrefersReducedMotion() && host_->GetWidget()) {
    bool log = false;
#if BUILDFLAG(MYARC_TEST_HOOKS)
    log =
        base::CommandLine::ForCurrentProcess()->HasSwitch(kMyarcTestOnboarding);
#endif  // BUILDFLAG(MYARC_TEST_HOOKS)
    bool sound = true;
#if BUILDFLAG(MYARC_TEST_HOOKS)
    sound =
        !base::CommandLine::ForCurrentProcess()->HasSwitch(kMyarcTestMuteSound);
#endif  // BUILDFLAG(MYARC_TEST_HOOKS)
    // Loaded first, so it starts right after the dim is ordered front, in
    // the same task.
    if (sound) {
      sound_ = WelcomeSound::Load(log);
    }
    intro_ = std::make_unique<WelcomeIntro>(
        host_->GetWidget()->GetNativeWindow(), sheet_->BaseColor(), log);
    start = intro_->start();
    if (sound_) {
      sound_->Start(start);
    }
  }
#endif  // BUILDFLAG(IS_MAC)
  sheet_->Play(start);
  sheet_->TakeFocus();
#if BUILDFLAG(MYARC_TEST_HOOKS)
  if (!test_event_scheduled_ &&
      base::CommandLine::ForCurrentProcess()->HasSwitch(
          kMyarcTestOnboardingEvent)) {
    test_event_scheduled_ = true;
    base::SingleThreadTaskRunner::GetCurrentDefault()->PostDelayedTask(
        FROM_HERE,
        base::BindOnce(&OnboardingController::PressForTest,
                       weak_factory_.GetWeakPtr()),
        SwitchDelay(kMyarcTestOnboardingEventDelay, 1000));
  }
#endif  // BUILDFLAG(MYARC_TEST_HOOKS)
}

void OnboardingController::PlayIntro() {
  if (sheet_ || g_welcome_window || importing_ || recolouring_ ||
      report_open_ || revealing_ || !host_ || !area_) {
    return;
  }
  showcase_ = true;
  ShowWelcome(/*offers_import=*/true);
  if (!sheet_) {
    showcase_ = false;
    return;
  }
  sheet_->SetClosesOnClick();
#if BUILDFLAG(MYARC_TEST_HOOKS)
  if (base::CommandLine::ForCurrentProcess()->HasSwitch(kMyarcTestOnboarding)) {
    LOG(WARNING) << "Test onboarding: intro replay shown";
  }
#endif  // BUILDFLAG(MYARC_TEST_HOOKS)
}

void OnboardingController::EndShowcase() {
  intro_.reset();
#if BUILDFLAG(IS_MAC)
  sound_.reset();
#endif  // BUILDFLAG(IS_MAC)
  ReleaseFocus();
  const base::TimeDelta exit = sheet_ ? sheet_->Exit() : base::TimeDelta();
#if BUILDFLAG(MYARC_TEST_HOOKS)
  if (base::CommandLine::ForCurrentProcess()->HasSwitch(kMyarcTestOnboarding)) {
    LOG(WARNING) << "Test onboarding: intro replay closed";
  }
#endif  // BUILDFLAG(MYARC_TEST_HOOKS)
  // Posted: the press runs inside the welcome, which this removes.
  base::SingleThreadTaskRunner::GetCurrentDefault()->PostDelayedTask(
      FROM_HERE,
      base::BindOnce(&OnboardingController::CloseWelcome,
                     weak_factory_.GetWeakPtr()),
      exit);
}

void OnboardingController::CloseWelcome() {
  showcase_ = false;
  // Both fade out rather than stopping dead.
  intro_.reset();
#if BUILDFLAG(IS_MAC)
  sound_.reset();
#endif  // BUILDFLAG(IS_MAC)
  recolouring_ = false;
  awaiting_go_ = false;
  revealing_ = false;
  reveal_timer_.Stop();
  reveal_frames_.reset();
  if (g_welcome_window == this) {
    g_welcome_window = nullptr;
  }
  if (!sheet_) {
    return;
  }
  const bool had_focus = sheet_->Contains(
      sheet_->GetFocusManager() ? sheet_->GetFocusManager()->GetFocusedView()
                                : nullptr);
  // Clears the pointer before the view goes, so no raw_ptr dangles.
  WelcomeView* const sheet = std::exchange(sheet_, nullptr);
  host_->RemoveChildViewT(sheet);
  if (had_focus && restore_focus_) {
    restore_focus_.Run();
  }
}

void OnboardingController::ReleaseFocus() {
  if (sheet_ && sheet_->GetFocusManager() &&
      sheet_->Contains(sheet_->GetFocusManager()->GetFocusedView()) &&
      restore_focus_) {
    restore_focus_.Run();
  }
}

void OnboardingController::OnAction(WelcomeView::Action action) {
  PrefService* local_state = LocalState();
  if (showcase_) {
    if (sheet_) {
      EndShowcase();
    }
    return;
  }
  if (!local_state || !sheet_ || importing_ || recolouring_ || revealing_) {
    return;
  }
  // A press ends the desktop intro, showing the window, and fades the dim
  // and the sound out together.
  intro_.reset();
#if BUILDFLAG(IS_MAC)
  sound_.reset();
#endif  // BUILDFLAG(IS_MAC)
  // Read first: the reveal may close the welcome.
  const bool set_up_cli =
      action == WelcomeView::Action::kStartBrowsing && sheet_->cli_checked();
  switch (action) {
    case WelcomeView::Action::kStartBrowsing:
    case WelcomeView::Action::kSkipTour:
      // After an import the record is at the reveal already; Let's go or
      // Esc starts it.
      if (std::exchange(awaiting_go_, false)) {
        StartReveal();
        break;
      }
      Run(Feed(*local_state,
               Event(action == WelcomeView::Action::kSkipTour
                         ? EventKind::SkipTour
                         : EventKind::StartBrowsing)));
      break;
    case WelcomeView::Action::kToggleCli:
      break;
  }
  if (set_up_cli) {
    SetUpCliAndMcp(*local_state);
  }
}

void OnboardingController::OnImportDone(const ArcImportOutcome& outcome) {
  importing_ = false;
  PrefService* local_state = LocalState();
  if (!local_state) {
    return;
  }
  auto event = Event(outcome.committed ? EventKind::ImportCommitted
                                       : EventKind::ImportCancelled);
  if (outcome.committed) {
    imported_from_ = outcome.source;
    event.content_hash = outcome.content_hash;
    for (uint64_t id : outcome.space_ids) {
      event.space_ids.push_back(id);
    }
  }
  // A commit lands here inside the import dialog's press, right after the
  // workspace is saved: save the receipt now, so a kill from here on
  // relaunches past the welcome, and change the screen once the press is
  // over. Until then a workspace refresh leaves the welcome up. The reveal
  // also waits for the report the commit shows to close.
  recolouring_ = outcome.committed;
  report_open_ = outcome.committed;
  base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE,
      base::BindOnce(&OnboardingController::Run, weak_factory_.GetWeakPtr(),
                     Feed(*local_state, event)));
}

void OnboardingController::ShowImported(uint64_t space) {
  // The import adds its Spaces next to the current one: show the first, so
  // the reveal settles the imported rows. Refresh waits while recolouring_.
  if (space && select_space_) {
    select_space_.Run(space);
  }
  if (!sheet_) {
    recolouring_ = false;
    Refresh();
    return;
  }
  const ui::ColorProvider* provider = sheet_->GetColorProvider();
  const bool dark =
      provider && color_utils::IsDark(provider->GetColor(ui::kColorSysSurface));
  recolouring_ = true;
  sheet_->CrossfadeTo(
      GetSidebarTint(dark, ThemeOf(*profile_, space), /*solid=*/true),
      imported_from_,
      base::BindOnce(
          [](base::WeakPtr<OnboardingController> controller) {
            if (!controller || !controller->recolouring_) {
              return;
            }
#if BUILDFLAG(MYARC_TEST_HOOKS)
            // Holds the welcome at the reveal, so a capture can kill it there.
            if (base::CommandLine::ForCurrentProcess()->HasSwitch(
                    kMyarcTestOnboardingHold)) {
              return;
            }
#endif  // BUILDFLAG(MYARC_TEST_HOOKS)
            controller->recolouring_ = false;
            bool reveal_now = false;
#if BUILDFLAG(MYARC_TEST_HOOKS)
            // Background captures can't press Let's go.
            reveal_now = base::CommandLine::ForCurrentProcess()->HasSwitch(
                kMyarcTestOnboardingEvent);
#endif  // BUILDFLAG(MYARC_TEST_HOOKS)
            // The welcome stays on the imported theme until Let's go.
            controller->awaiting_go_ = !reveal_now;
            if (!reveal_now) {
              return;
            }
            // Posted: this runs inside the sheet's animation, and Refresh
            // may close the sheet.
            base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
                FROM_HERE,
                base::BindOnce(&OnboardingController::Refresh, controller));
          },
          weak_factory_.GetWeakPtr()));
}

void OnboardingController::OnReportClosed() {
  if (!report_open_) {
    return;
  }
  report_open_ = false;
  Refresh();
}

void OnboardingController::StartReveal() {
  if (revealing_) {
    return;
  }
  if (!sheet_) {
    // Nothing to reveal from, for example another window's welcome.
    FinishReveal();
    return;
  }
  revealing_ = true;
  reveal_start_ = base::TimeTicks::Now();
#if BUILDFLAG(MYARC_TEST_HOOKS)
  if (base::CommandLine::ForCurrentProcess()->HasSwitch(kMyarcTestOnboarding) &&
      host_->GetWidget() && host_->GetWidget()->GetCompositor()) {
    reveal_frames_ =
        std::make_unique<RevealFrames>(host_->GetWidget()->GetCompositor());
  }
#endif  // BUILDFLAG(MYARC_TEST_HOOKS)
  // The window keeps the keyboard while the sheet leaves.
  ReleaseFocus();
  const base::TimeDelta exit = sheet_->Exit();
  const base::TimeDelta rows =
      settle_rows_ ? settle_rows_.Run(kRowsDelay) : base::TimeDelta();
  reveal_timer_.Start(FROM_HERE, std::max(exit, rows),
                      base::BindOnce(&OnboardingController::FinishReveal,
                                     weak_factory_.GetWeakPtr()));
}

void OnboardingController::FinishReveal() {
#if BUILDFLAG(MYARC_TEST_HOOKS)
  if (reveal_frames_) {
    LOG(WARNING) << "Test onboarding: reveal took "
                 << (base::TimeTicks::Now() - reveal_start_).InMilliseconds()
                 << " ms, frames=" << reveal_frames_->frames()
                 << " longest_gap="
                 << reveal_frames_->longest_gap().InMilliseconds() << " ms";
  }
#endif  // BUILDFLAG(MYARC_TEST_HOOKS)
  CloseWelcome();
  if (PrefService* local_state = LocalState()) {
    Run(Feed(*local_state, Event(EventKind::RevealDone)));
  }
}

void OnboardingController::OpenImport() {
  if (!host_ || !host_->GetWidget()) {
    return;
  }
  importing_ = true;
  auto done = base::BindOnce(&OnboardingController::OnImportDone,
                             weak_factory_.GetWeakPtr());
  auto report_closed = base::BindOnce(&OnboardingController::OnReportClosed,
                                      weak_factory_.GetWeakPtr());
#if BUILDFLAG(MYARC_TEST_HOOKS)
  const base::CommandLine& command_line =
      *base::CommandLine::ForCurrentProcess();
  if (command_line.HasSwitch(kMyarcTestOnboardingImport)) {
    ImportArcFileForCapture(
        *profile_, host_->GetWidget()->GetNativeWindow(),
        command_line.GetSwitchValuePath(kMyarcTestOnboardingImport),
        base::DoNothing(), std::move(done), std::move(report_closed));
    return;
  }
#endif  // BUILDFLAG(MYARC_TEST_HOOKS)
  ImportFromBrowser(*profile_, host_->GetWidget()->GetNativeWindow(),
                    importing_kind_, std::move(done), std::move(report_closed));
}

void OnboardingController::ImportFrom(foundation::BrowserImportKind kind) {
  PrefService* local_state = LocalState();
  if (!local_state || !sheet_ || showcase_ || importing_ || recolouring_ ||
      revealing_) {
    return;
  }
  intro_.reset();
#if BUILDFLAG(IS_MAC)
  sound_.reset();
#endif  // BUILDFLAG(IS_MAC)
  importing_kind_ = kind;
  Run(Feed(*local_state, Event(EventKind::ImportStarted)));
}

foundation::OnboardingTransition OnboardingController::Feed(
    PrefService& local_state,
    const foundation::OnboardingEvent& event) {
  const std::string before = local_state.GetString(kOnboardingTourPref);
  auto transition = FeedOnboardingEvent(local_state, event);
  WorkspaceService& service = WorkspaceService::ForProfile(*profile_);
  const auto quick_start = foundation::onboarding_quick_start(
      before, std::string(transition.record), service.QuickStartPending());
  if (quick_start == foundation::OnboardingQuickStart::Keep) {
    return transition;
  }
  if (quick_start == foundation::OnboardingQuickStart::Drop) {
    const auto cleared = service.ClearQuickStart();
    LOG_IF(ERROR, !cleared.ok)
        << "Quick start flag not cleared: " << std::string(cleared.error);
    return transition;
  }
  // The welcome's window is the most recently used one of this Profile.
  BrowserWorkspaceAdapter* adapter = AdapterFor(profile_);
  uint64_t space_id = 0;
  if (adapter) {
    const auto sidebar = adapter->Sidebar();
    if (sidebar.ok) {
      space_id = sidebar.current_space.id;
    }
  }
  // Seeds myArc Basics and clears quick_start_pending together, so a kill
  // right after never seeds the folder or opens the page twice.
  const auto seeded = service.SeedQuickStartBasics(space_id);
  LOG_IF(ERROR, !seeded.ok)
      << "Quick start basics not seeded: " << std::string(seeded.error);
  if (seeded.ok) {
    const auto opened =
        adapter ? adapter->OpenInCurrentSpace(GURL(kQuickStartUrl))
                : foundation::MutationResult{false, 0, "No workspace window."};
    LOG_IF(ERROR, !opened.ok)
        << "Quick start page not opened: " << std::string(opened.error);
    // Once the welcome has gone, the page gets the default browser toast.
    offer_default_ = opened.ok;
  }
  return transition;
}

void OnboardingController::Run(
    const foundation::OnboardingTransition& transition) {
  const std::string state(transition.tour.state);
  if (transition.effect == foundation::OnboardingEffect::OpenImport) {
    OpenImport();
    return;
  }
  if (transition.effect == foundation::OnboardingEffect::Imported) {
    ShowImported(transition.tour.theme_space);
    return;
  }
  if (state == "welcome") {
    ShowWelcome(transition.tour.offers_import);
    return;
  }
  if (state == "reveal") {
    StartReveal();
    return;
  }
  CloseWelcome();
  if (std::exchange(offer_default_, false)) {
    // Only reads the default; asking to change it waits for a press.
    auto done = base::BindOnce(
        [](base::WeakPtr<OnboardingController> controller,
           shell_integration::DefaultWebClientState state) {
          if (controller) {
            controller->OnDefaultState(state ==
                                       shell_integration::IS_DEFAULT);
          }
        },
        weak_factory_.GetWeakPtr());
#if BUILDFLAG(IS_LINUX)
    base::ThreadPool::PostTaskAndReplyWithResult(
        FROM_HERE, {base::MayBlock(), base::TaskPriority::USER_VISIBLE},
        base::BindOnce(&DefaultBrowserWithoutDesktop, /*set=*/false),
        std::move(done));
#else
    base::MakeRefCounted<shell_integration::DefaultBrowserWorker>()
        ->StartCheckIsDefault(std::move(done));
#endif
  }
}

void OnboardingController::OnDefaultState(bool is_default) {
  if (is_default || !host_ || !host_->GetWidget()) {
    return;
  }
  ToastSpec spec;
  spec.id = "default_browser";
  spec.title = u"Make myArc your default browser?";
  spec.primary_label = u"Make Default";
  spec.on_primary = base::BindOnce([] {
    // Matches Settings > General on both macOS and Linux (including Omarchy).
#if BUILDFLAG(IS_LINUX)
    base::ThreadPool::PostTask(
        FROM_HERE, {base::MayBlock(), base::TaskPriority::USER_VISIBLE},
        base::BindOnce(
            [](bool set) { DefaultBrowserWithoutDesktop(set); }, true));
#else
    base::MakeRefCounted<shell_integration::DefaultBrowserWorker>()
        ->StartSetAsDefault(base::DoNothing());
#endif
  });
  spec.show_close = true;
  spec.duration = base::Seconds(15);
  ShowToast(host_->GetWidget(), std::move(spec));
}

void OnboardingController::PressForTest() {
#if BUILDFLAG(MYARC_TEST_HOOKS)
  const std::string event =
      base::CommandLine::ForCurrentProcess()->GetSwitchValueASCII(
          kMyarcTestOnboardingEvent);
  // A capture must not change this machine's CLI link, skill or MCP configs.
  if (sheet_) {
    sheet_->SetCliChecked(false);
  }
  if (event == "skip_tour") {
    OnAction(WelcomeView::Action::kSkipTour);
  } else if (event == "start_browsing") {
    OnAction(WelcomeView::Action::kStartBrowsing);
  } else if (event == "import") {
    ImportFrom(foundation::BrowserImportKind::Arc);
  }
#endif  // BUILDFLAG(MYARC_TEST_HOOKS)
}

}  // namespace myarc
