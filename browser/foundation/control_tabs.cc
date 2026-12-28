#include "myarc/control_tabs.h"

#include <errno.h>
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <cstdint>
#include <deque>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/callback_list.h"
#include "base/containers/span.h"
#include "base/feature_list.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/json/json_reader.h"
#include "base/json/json_writer.h"
#include "base/location.h"
#include "base/logging.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "base/no_destructor.h"
#include "base/posix/safe_strerror.h"
#include "base/process/kill.h"
#include "base/strings/strcat.h"
#include "base/strings/string_util.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/to_string.h"
#include "base/strings/utf_string_conversions.h"
#include "base/task/single_thread_task_runner.h"
#include "base/task/thread_pool.h"
#include "base/threading/scoped_blocking_call.h"
#include "base/time/time.h"
#include "base/timer/timer.h"
#include "base/values.h"
#include "build/build_config.h"
#include "chrome/browser/browser_process.h"
#include "chrome/common/actor.mojom.h"
#include "chrome/common/chrome_features.h"
#include "chrome/common/chrome_isolated_world_ids.h"
#include "chrome/common/chrome_render_frame.mojom.h"
#include "components/actor/core/task_id.h"
#include "components/actor/public/mojom/actor_types.mojom.h"
#include "components/input/native_web_keyboard_event.h"
#include "components/javascript_dialogs/tab_modal_dialog_manager.h"
#include "components/prefs/pref_service.h"
#include "components/viz/common/frame_sinks/copy_output_result.h"
#include "content/public/browser/browser_thread.h"
#include "content/public/browser/devtools_agent_host.h"
#include "content/public/browser/devtools_agent_host_client.h"
#include "content/public/browser/document_user_data.h"
#include "content/public/browser/javascript_dialog_manager.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/navigation_entry.h"
#include "content/public/browser/navigation_handle.h"
#include "content/public/browser/reload_type.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/render_widget_host.h"
#include "content/public/browser/render_widget_host_view.h"
#include "content/public/browser/web_contents.h"
#include "content/public/browser/web_contents_observer.h"
#include "content/public/browser/web_contents_user_data.h"
#include "mojo/public/cpp/bindings/associated_remote.h"
#include "mojo/public/cpp/bindings/remote.h"
#include "myarc/browser_workspace_adapter.h"
#include "myarc/control_prefs.h"
#include "myarc/screenshot.h"
#include "net/base/net_errors.h"
#include "net/base/url_util.h"
#include "net/http/http_response_headers.h"
#include "services/network/public/mojom/fetch_api.mojom-shared.h"
#include "services/service_manager/public/cpp/interface_provider.h"
#include "third_party/blink/public/common/associated_interfaces/associated_interface_provider.h"
#include "third_party/blink/public/common/input/web_input_event.h"
#include "third_party/blink/public/mojom/content_extraction/ai_page_content.mojom.h"
#include "third_party/blink/public/mojom/devtools/console_message.mojom-shared.h"
#include "third_party/blink/public/mojom/input/scroll_direction.mojom-shared.h"
#include "third_party/blink/public/mojom/loader/resource_load_info.mojom.h"
#include "third_party/skia/include/core/SkBitmap.h"
#include "ui/accessibility/ax_enum_util.h"
#include "ui/accessibility/ax_mode.h"
#include "ui/accessibility/ax_node_data.h"
#include "ui/accessibility/ax_tree_update.h"
#include "ui/base/page_transition_types.h"
#include "url/origin.h"
#include "ui/events/base_event_utils.h"
#include "ui/events/keycodes/dom/dom_code.h"
#include "ui/events/keycodes/dom/dom_key.h"
#include "ui/events/keycodes/dom/keycode_converter.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/gfx/geometry/size.h"
#include "url/gurl.h"

#if !BUILDFLAG(IS_MAC)
#include "myarc/offscreen_frames_aura.h"
#endif

namespace myarc {
namespace {

using foundation::TabActionKind;
using foundation::TabStatus;

using DialogManager = javascript_dialogs::TabModalDialogManager;

// The JavaScript dialog `page` has open, shown or waiting to show, if any.
std::optional<DialogManager::OpenDialog> OpenDialogOf(
    content::WebContents& page) {
  auto* manager = DialogManager::FromWebContents(&page);
  return manager ? manager->GetOpenDialog() : std::nullopt;
}

// Whether the page's script is stopped at a dialog, so nothing that needs the
// renderer can answer.
bool IsHeldByDialog(content::WebContents& page) {
  const auto dialog = OpenDialogOf(page);
  return dialog && dialog->blocking;
}

const char* DialogName(content::JavaScriptDialogType type) {
  switch (type) {
    case content::JAVASCRIPT_DIALOG_TYPE_ALERT:
      return "alert";
    case content::JAVASCRIPT_DIALOG_TYPE_CONFIRM:
      return "confirm";
    case content::JAVASCRIPT_DIALOG_TYPE_PROMPT:
      return "prompt";
  }
}

// Has a tab's dialog manager keep confirm() and prompt() open for the agent
// while control is on, and tells the commands running on the tab when a
// dialog stops its page. Attached with the console & network observer.
class DialogWatch final : public content::WebContentsUserData<DialogWatch>,
                          public DialogManager::AutomationClient {
 public:
  ~DialogWatch() override = default;

  void Attach() {
    if (auto* manager = DialogManager::FromWebContents(&GetWebContents())) {
      manager->SetAutomationClient(weak_factory_.GetWeakPtr());
    }
  }

  base::CallbackListSubscription Add(base::RepeatingClosure callback) {
    return callbacks_.Add(std::move(callback));
  }

  // DialogManager::AutomationClient:
  bool CanHoldDialogs() override {
    return g_browser_process &&
           IsControlEnabled(g_browser_process->local_state());
  }
  void OnDialogBlocking() override { callbacks_.Notify(); }

 private:
  friend class content::WebContentsUserData<DialogWatch>;

  explicit DialogWatch(content::WebContents* contents)
      : content::WebContentsUserData<DialogWatch>(*contents) {}

  base::RepeatingClosureList callbacks_;
  base::WeakPtrFactory<DialogWatch> weak_factory_{this};

  WEB_CONTENTS_USER_DATA_KEY_DECL();
};

WEB_CONTENTS_USER_DATA_KEY_IMPL(DialogWatch);

// Runs `callback` when a dialog stops `page`, until the subscription goes.
// It runs while the dialog opens, so it must not destroy the page.
base::CallbackListSubscription WatchDialogs(content::WebContents& page,
                                            base::RepeatingClosure callback) {
  auto* watch = DialogWatch::FromWebContents(&page);
  return watch ? watch->Add(std::move(callback))
               : base::CallbackListSubscription();
}

foundation::TabStateRecord StateOf(uint64_t item, content::WebContents& page) {
  foundation::TabStateRecord state{};
  state.item = item;
  GURL url = page.GetLastCommittedURL();
  if (url.is_empty()) {
    url = page.GetVisibleURL();
  }
  state.url = url.possibly_invalid_spec();
  state.title = base::UTF16ToUTF8(page.GetTitle());
  state.loading = page.IsLoading();
  auto& controller = page.GetController();
  state.can_go_back = controller.CanGoBack();
  state.can_go_forward = controller.CanGoForward();
  if (const auto dialog = OpenDialogOf(page)) {
    state.dialog = DialogName(dialog->type);
    state.dialog_message = base::UTF16ToUTF8(dialog->message);
    state.dialog_default = base::UTF16ToUTF8(dialog->default_prompt);
    state.dialog_blocking = dialog->blocking;
  }
  return state;
}

void Answer(foundation::ControlReply& reply,
            TabStatus status,
            std::string_view reason,
            rust::Vec<foundation::TabStateRecord> tabs = {}) {
  foundation::answer_tab_request(
      reply, status, rust::Str(reason.data(), reason.size()), std::move(tabs));
}

void AnswerWith(foundation::ControlReply& reply,
                uint64_t item,
                content::WebContents& page) {
  rust::Vec<foundation::TabStateRecord> tabs;
  tabs.push_back(StateOf(item, page));
  Answer(reply, TabStatus::Done, {}, std::move(tabs));
}

// Why the browser won't load `url`, or empty when it may. The core checked
// the text; this checks what the browser parsed from it.
std::string Refusal(const GURL& url) {
  if (!url.is_valid()) {
    return "The URL is not valid";
  }
  if (!url.SchemeIsHTTPOrHTTPS()) {
    return "Only http and https URLs are allowed";
  }
  if (url.has_username() || url.has_password()) {
    return "URLs with a user name or password are not allowed";
  }
  return {};
}

// Why control may not look at or act on |entry|, or empty when it may. The
// virtual URL counts too, so view-source: and similar wrappers stay out.
std::string EntryRefusal(const content::NavigationEntry* entry) {
  if (!entry) {
    return "The tab has no page";
  }
  if (std::string refusal = Refusal(entry->GetURL()); !refusal.empty()) {
    return refusal;
  }
  return Refusal(entry->GetVirtualURL());
}

// Why control may not look at or act on the page |page| shows now, or empty
// when it may. Every observation and action checks this before it starts
// and again before it answers, since the page can change in between.
std::string PageRefusal(content::WebContents& page) {
  std::string refusal = Refusal(page.GetLastCommittedURL());
  if (refusal.empty()) {
    refusal = EntryRefusal(page.GetController().GetLastCommittedEntry());
  }
  if (refusal.empty()) {
    return {};
  }
  return base::StrCat({"The tab shows a page control can't use (", refusal,
                       "); open an http or https page with tab.navigate"});
}

// Answers a navigating command once the tab's primary main frame commits a
// navigation, or with not-committed when that navigation ends without
// committing or the wait runs out. Owns itself and deletes itself after
// answering, which happens in a task of its own, never inside an observer
// call.
class CommitWait final : public content::WebContentsObserver {
 public:
  // With `any`, the first primary main frame navigation to finish counts,
  // for a page whose navigation started before the wait began. Otherwise
  // the first one to start from now on does.
  CommitWait(content::WebContents& page,
             uint64_t item,
             rust::Box<foundation::ControlReply> reply,
             bool any)
      : content::WebContentsObserver(&page),
        item_(item),
        any_(any),
        reply_(std::move(reply)) {}

  // Call once the navigation was started. `id` names it when known.
  void Arm(int64_t id) {
    if (id) {
      id_ = id;
    }
    if (done_) {
      return;
    }
    timer_.Start(FROM_HERE,
                 base::Milliseconds(foundation::control_navigation_wait_ms()),
                 base::BindOnce(&CommitWait::Finish, base::Unretained(this),
                                TabStatus::NotCommitted,
                                "The navigation did not commit in time; check "
                                "the tab state before retrying"));
  }

  void Finish(TabStatus status, std::string reason) {
    if (done_) {
      return;
    }
    done_ = true;
    timer_.Stop();
    base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE,
        base::BindOnce(&CommitWait::AnswerAndDelete, weak_factory_.GetWeakPtr(),
                       status, std::move(reason)));
  }

 private:
  void DidStartNavigation(content::NavigationHandle* handle) override {
    if (!any_ && !id_ && handle->IsInPrimaryMainFrame()) {
      id_ = handle->GetNavigationId();
    }
  }

  void DidFinishNavigation(content::NavigationHandle* handle) override {
    if (!handle->IsInPrimaryMainFrame() ||
        (id_ && handle->GetNavigationId() != id_) || (!id_ && !any_)) {
      return;
    }
    if (handle->HasCommitted()) {
      Finish(TabStatus::Done, {});
    } else {
      Finish(TabStatus::NotCommitted,
             "The navigation ended without committing, for example because "
             "it was cancelled, blocked or became a download");
    }
  }

  void WebContentsDestroyed() override {
    Finish(TabStatus::Stale, "The tab closed before its navigation committed");
  }

  void AnswerAndDelete(TabStatus status, std::string reason) {
    rust::Vec<foundation::TabStateRecord> tabs;
    if (auto* page = web_contents()) {
      if (std::string refusal = PageRefusal(*page); !refusal.empty()) {
        status = TabStatus::Denied;
        reason = std::move(refusal);
      } else {
        tabs.push_back(StateOf(item_, *page));
      }
    }
    Answer(*reply_, status, reason, std::move(tabs));
    delete this;
  }

  const uint64_t item_;
  const bool any_;
  rust::Box<foundation::ControlReply> reply_;
  int64_t id_ = 0;
  bool done_ = false;
  base::OneShotTimer timer_;
  base::WeakPtrFactory<CommitWait> weak_factory_{this};
};

// Numbers each main document page.snapshot looks at. A cross-document
// navigation gives the tab a new document and so a new number, which makes
// the next snapshot's revision differ and the old references unusable.
class SnapshotDocument final
    : public content::DocumentUserData<SnapshotDocument> {
 public:
  ~SnapshotDocument() override = default;

  uint64_t id() const { return id_; }

 private:
  friend content::DocumentUserData<SnapshotDocument>;

  explicit SnapshotDocument(content::RenderFrameHost* frame)
      : DocumentUserData(frame), id_(++last_id_) {}

  static inline uint64_t last_id_ = 0;
  const uint64_t id_;

  DOCUMENT_USER_DATA_KEY_DECL();
};

DOCUMENT_USER_DATA_KEY_IMPL(SnapshotDocument);

uint64_t DocumentOf(content::WebContents& page) {
  return SnapshotDocument::GetOrCreateForCurrentDocument(
             page.GetPrimaryMainFrame())
      ->id();
}

foundation::AxNodeRecord RecordOf(const ui::AXNodeData& node) {
  using ax::mojom::BoolAttribute;
  using ax::mojom::State;
  using ax::mojom::StringAttribute;
  foundation::AxNodeRecord record;
  record.id = node.id;
  record.role = rust::String::lossy(ui::ToString(node.role));
  record.name =
      rust::String::lossy(node.GetStringAttribute(StringAttribute::kName));
  record.value =
      rust::String::lossy(node.GetStringAttribute(StringAttribute::kValue));
  record.url =
      rust::String::lossy(node.GetStringAttribute(StringAttribute::kUrl));
  for (const int32_t child : node.child_ids) {
    record.children.push_back(child);
  }
  const int level =
      node.GetIntAttribute(ax::mojom::IntAttribute::kHierarchicalLevel);
  record.level = level > 0 ? static_cast<uint32_t>(level) : 0;
  record.focusable = node.HasState(State::kFocusable);
  record.clickable = node.IsClickable();
  record.invisible = node.IsInvisible();
  record.ignored = node.IsIgnored();
  switch (node.GetCheckedState()) {
    case ax::mojom::CheckedState::kTrue:
      record.checked = 1;
      break;
    case ax::mojom::CheckedState::kMixed:
      record.checked = 2;
      break;
    default:
      record.checked = 0;
  }
  record.expanded = node.HasState(State::kExpanded)    ? 1
                    : node.HasState(State::kCollapsed) ? 2
                                                       : 0;
  record.disabled =
      node.GetRestriction() == ax::mojom::Restriction::kDisabled;
  record.selected = node.GetBoolAttribute(BoolAttribute::kSelected);
  record.required = node.HasState(State::kRequired);
  record.is_protected = node.HasState(State::kProtected);
  record.editable = node.HasState(State::kEditable);
  record.read_only =
      node.GetRestriction() == ax::mojom::Restriction::kReadOnly;
  return record;
}

// What one accessibility snapshot of a tab's page collected.
struct Collected {
  TabStatus status = TabStatus::Done;
  std::string reason;
  // The main document the snapshot is of.
  uint64_t document = 0;
  int32_t root = 0;
  int32_t focus = 0;
  bool source_truncated = false;
  rust::Vec<foundation::AxNodeRecord> nodes;
};

using CollectedCallback = base::OnceCallback<void(Collected)>;

// Takes one accessibility snapshot of a tab's page through
// WebContents::RequestAXTreeSnapshot and runs `done` with it, or with
// timeout or stale. The snapshot runs in the renderer without turning on
// accessibility for the page, opening a debugging port or running page
// script. Owns itself and deletes itself after `done` ran, in a task of its
// own.
//
// Same-origin frames only: a cross-origin frame's content is another site's,
// and the agent's scope is this tab's page. Those frames share the page's
// renderer process, so the combined tree keeps their node IDs, which are
// DOMNodeIds the interaction commands can act on.
class SnapshotTaker final : public content::WebContentsObserver {
 public:
  SnapshotTaker(content::WebContents& page, CollectedCallback done)
      : content::WebContentsObserver(&page), done_callback_(std::move(done)) {
    collected_.document = DocumentOf(page);
  }

  void Start(base::TimeDelta timeout) {
    timer_.Start(FROM_HERE, timeout,
                 base::BindOnce(&SnapshotTaker::Finish, base::Unretained(this),
                                TabStatus::TimedOut,
                                "The page did not answer within the snapshot "
                                "time limit"));
    // A page stopped at a dialog can't answer; its state says so instead.
    dialogs_ = WatchDialogs(
        *web_contents(),
        base::BindRepeating(&SnapshotTaker::Finish, base::Unretained(this),
                            TabStatus::TimedOut,
                            "The page opened a dialog during the snapshot"));
    // The renderer gets most of the time limit, so a slow page still answers
    // with what it had.
    web_contents()->RequestAXTreeSnapshot(
        base::BindOnce(&SnapshotTaker::Received, weak_factory_.GetWeakPtr()),
        ui::kAXModeWebContentsOnly, foundation::control_snapshot_max_nodes(),
        timeout * 3 / 4,
        content::WebContents::AXTreeSnapshotPolicy::
            kSameOriginDirectDescendants);
  }

 private:
  void Received(ui::AXTreeUpdate& update) {
    if (done_ || !web_contents()) {
      return;
    }
    if (DocumentOf(*web_contents()) != collected_.document) {
      Finish(TabStatus::Stale,
             "The page navigated during the snapshot; run page.snapshot "
             "again");
      return;
    }
    collected_.root = update.root_id;
    collected_.focus = update.has_tree_data ? update.tree_data.focus_id : 0;
    collected_.source_truncated =
        update.nodes.size() >= foundation::control_snapshot_max_nodes();
    for (const ui::AXNodeData& node : update.nodes) {
      collected_.nodes.push_back(RecordOf(node));
    }
    Finish(TabStatus::Done, {});
  }

  void Finish(TabStatus status, std::string reason) {
    if (done_) {
      return;
    }
    done_ = true;
    timer_.Stop();
    collected_.status = status;
    collected_.reason = std::move(reason);
    base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, base::BindOnce(&SnapshotTaker::RunAndDelete,
                                  weak_factory_.GetWeakPtr()));
  }

  void WebContentsDestroyed() override {
    Finish(TabStatus::Stale, "The tab closed during the snapshot");
  }

  void RunAndDelete() {
    CollectedCallback done = std::move(done_callback_);
    Collected collected = std::move(collected_);
    delete this;
    std::move(done).Run(std::move(collected));
  }

  CollectedCallback done_callback_;
  Collected collected_;
  base::CallbackListSubscription dialogs_;
  bool done_ = false;
  base::OneShotTimer timer_;
  base::WeakPtrFactory<SnapshotTaker> weak_factory_{this};
};

void TakeSnapshot(content::WebContents& page,
                  base::TimeDelta timeout,
                  CollectedCallback done) {
  (new SnapshotTaker(page, std::move(done)))->Start(timeout);
}

// Compares two nodes at the same position of two snapshots. Leaves out
// node IDs, since nodes without a DOM node, such as list markers, get a new
// one in every snapshot; the child counts keep the tree's shape.
bool SameNode(const foundation::AxNodeRecord& a,
              const foundation::AxNodeRecord& b) {
  return a.role == b.role && a.name == b.name && a.value == b.value &&
         a.url == b.url && a.children.size() == b.children.size() &&
         a.level == b.level && a.focusable == b.focusable &&
         a.clickable == b.clickable && a.invisible == b.invisible &&
         a.ignored == b.ignored && a.checked == b.checked &&
         a.expanded == b.expanded && a.disabled == b.disabled &&
         a.selected == b.selected && a.required == b.required &&
         a.is_protected == b.is_protected && a.editable == b.editable &&
         a.read_only == b.read_only;
}

// Whether two snapshots of one document hold the same outline. Layout isn't
// recorded, so an animation alone doesn't count as a change.
bool SameContent(const Collected& a, const Collected& b) {
  return a.document == b.document && a.root == b.root && a.focus == b.focus &&
         a.source_truncated == b.source_truncated &&
         std::ranges::equal(a.nodes, b.nodes, SameNode);
}

// Answers page.snapshot with what `TakeSnapshot` collected for `page`.
void AnswerSnapshot(base::WeakPtr<content::WebContents> page,
                    uint64_t item,
                    rust::Box<foundation::ControlReply> reply,
                    Collected collected) {
  foundation::TabStateRecord tab{};
  tab.item = item;
  if (page) {
    if (std::string refusal = PageRefusal(*page); !refusal.empty()) {
      foundation::answer_snapshot_request(
          *reply, TabStatus::Denied, rust::Str(refusal.data(), refusal.size()),
          std::move(tab), 0, 0, 0, false, {});
      return;
    }
    tab = StateOf(item, *page);
    if (tab.dialog_blocking) {
      // The core answers with the dialog in place of an outline.
      foundation::answer_snapshot_request(*reply, TabStatus::Done, {},
                                          std::move(tab), 0, 0, 0, false, {});
      return;
    }
  }
  foundation::answer_snapshot_request(
      *reply, collected.status,
      rust::Str(collected.reason.data(), collected.reason.size()),
      std::move(tab), collected.document, collected.root, collected.focus,
      collected.source_truncated, std::move(collected.nodes));
}

// Answers page.text with what `TakeSnapshot` collected for `page`. The text
// itself is read from these nodes in the core, so no page script runs.
void AnswerText(base::WeakPtr<content::WebContents> page,
                uint64_t item,
                rust::Box<foundation::ControlReply> reply,
                Collected collected) {
  foundation::TabStateRecord tab{};
  tab.item = item;
  if (page) {
    if (std::string refusal = PageRefusal(*page); !refusal.empty()) {
      foundation::answer_text_request(
          *reply, TabStatus::Denied, rust::Str(refusal.data(), refusal.size()),
          std::move(tab), 0, 0, false, {});
      return;
    }
    tab = StateOf(item, *page);
    if (tab.dialog_blocking) {
      foundation::refuse_for_dialog(*reply, std::move(tab));
      return;
    }
  }
  foundation::answer_text_request(
      *reply, collected.status,
      rust::Str(collected.reason.data(), collected.reason.size()),
      std::move(tab), collected.document, collected.root,
      collected.source_truncated, std::move(collected.nodes));
}

// One key press on the page's focused element, as raw key down, an
// optional character and key up, the way a keyboard delivers it.
void PressKey(content::RenderWidgetHost& widget,
              const foundation::KeyRecord& key) {
  const ui::DomCode code =
      ui::KeycodeConverter::CodeStringToDomCode(std::string(key.code));
  const bool named = key.text == 0 || std::string(key.key) == "Enter";
  const ui::DomKey dom_key =
      named ? ui::KeycodeConverter::KeyStringToDomKey(std::string(key.key))
            : ui::DomKey::FromCharacter(key.text);
  const int modifiers = key.shift ? blink::WebInputEvent::kShiftKey : 0;
  auto event_of = [&](blink::WebInputEvent::Type type) {
    input::NativeWebKeyboardEvent event(type, modifiers,
                                        ui::EventTimeForNow());
    event.windows_key_code = key.key_code;
    event.native_key_code = ui::KeycodeConverter::DomCodeToNativeKeycode(code);
    event.dom_code = static_cast<int>(code);
    event.dom_key = static_cast<uint32_t>(dom_key);
    if (key.text) {
      event.text[0] = key.text;
      event.unmodified_text[0] = key.text;
    }
    return event;
  };
  widget.ForwardKeyboardEvent(
      event_of(blink::WebInputEvent::Type::kRawKeyDown));
  if (key.text) {
    widget.ForwardKeyboardEvent(event_of(blink::WebInputEvent::Type::kChar));
  }
  widget.ForwardKeyboardEvent(event_of(blink::WebInputEvent::Type::kKeyUp));
}

// Whether page.snapshot shows `frame`: the main frame, or a frame whose
// chain up to it stays in the main frame's site instance and origin outside
// fenced frames, the frames kSameOriginDirectDescendants collects.
bool SnapshotShows(content::RenderFrameHost& frame,
                   content::RenderFrameHost& main) {
  for (content::RenderFrameHost* current = &frame; current;
       current = current->GetParent()) {
    if (current == &main) {
      return true;
    }
    if (current->GetSiteInstance() != main.GetSiteInstance() ||
        current->IsFencedFrameRoot() ||
        !main.GetLastCommittedOrigin().IsSameOriginWith(
            current->GetLastCommittedOrigin())) {
      return false;
    }
  }
  return false;
}

// How the page's renderer ended, such as "status=killed, exit=9", for
// answers about a crashed page.
std::string CrashDetail(content::WebContents& page) {
  const char* status = "other";
  switch (page.GetCrashedStatus()) {
    case base::TERMINATION_STATUS_NORMAL_TERMINATION:
      status = "normal";
      break;
    case base::TERMINATION_STATUS_ABNORMAL_TERMINATION:
      status = "abnormal";
      break;
    case base::TERMINATION_STATUS_PROCESS_WAS_KILLED:
      status = "killed";
      break;
    case base::TERMINATION_STATUS_PROCESS_CRASHED:
      status = "crashed";
      break;
    case base::TERMINATION_STATUS_LAUNCH_FAILED:
      status = "launch_failed";
      break;
    case base::TERMINATION_STATUS_OOM:
      status = "oom";
      break;
    default:
      break;
  }
  return base::StrCat(
      {"status=", status, ", code=",
       base::NumberToString(static_cast<int>(page.GetCrashedStatus())),
       ", exit=", base::NumberToString(page.GetCrashedErrorCode())});
}

std::string Describe(const actor::mojom::ActionResult& result) {
  std::string text = base::ToString(result.code);
  if (!result.message.empty()) {
    base::StrAppend(&text, {": ", result.message});
  }
  // Page-influenced; keep it short.
  if (text.size() > 300) {
    text.resize(300);
  }
  return text;
}

// The options of the select whose DOMNodeId is `node` in `content`, or
// false when it isn't there.
bool SelectOptionsOf(const blink::mojom::AIPageContent& content,
                     int32_t node,
                     size_t max_options,
                     rust::Vec<foundation::SelectOptionRecord>& out) {
  std::vector<const blink::mojom::AIPageContentNode*> stack = {
      content.root_node.get()};
  size_t visited = 0;
  while (!stack.empty() && ++visited < 1'000'000) {
    const auto* current = stack.back();
    stack.pop_back();
    if (!current) {
      continue;
    }
    const auto& attributes = current->content_attributes;
    if (attributes && attributes->dom_node_id == node) {
      if (!attributes->form_control_data) {
        return false;
      }
      for (const auto& option :
           attributes->form_control_data->select_options) {
        if (out.size() >= max_options) {
          break;
        }
        foundation::SelectOptionRecord record;
        record.value = rust::String::lossy(option->value.value_or(""));
        record.text = rust::String::lossy(option->text.value_or(""));
        record.disabled = option->disabled;
        out.push_back(std::move(record));
      }
      return true;
    }
    for (const auto& child : current->children_nodes) {
      stack.push_back(child.get());
    }
  }
  return false;
}

// Why one of `paths` can't be uploaded, or empty when all are regular files
// myArc can read. Follows symlinks. Runs on a thread that may block.
std::string UploadRefusal(const std::vector<std::string>& paths) {
  base::ScopedBlockingCall blocking(FROM_HERE, base::BlockingType::MAY_BLOCK);
  for (const std::string& path : paths) {
    struct stat info;
    if (stat(path.c_str(), &info) != 0) {
      return base::StrCat(
          {"Can't upload ", path, ": ", base::safe_strerror(errno)});
    }
    if (!S_ISREG(info.st_mode)) {
      return base::StrCat({"Can't upload ", path, ": not a regular file"});
    }
    if (access(path.c_str(), R_OK) != 0) {
      return base::StrCat(
          {"Can't upload ", path, ": ", base::safe_strerror(errno)});
    }
  }
  return {};
}

// Puts files into a file input through DOM.setFileInputFiles, Chromium's own
// way to choose files without a picker: it lets the page's renderer read just
// these files and fires the input and change events a choice in the picker
// does. Looks at the element first, so no other element's page gets the
// files. Runs in the browser without a debugging port. Detaches when
// destroyed; `done` must not destroy it.
class FileInputSetter final : public content::DevToolsAgentHostClient {
 public:
  // `setting` runs just before the page gets the files, and returns whether
  // it still may.
  FileInputSetter(int32_t node,
                  std::vector<std::string> paths,
                  base::OnceCallback<bool()> setting,
                  base::OnceCallback<void(std::string)> done)
      : node_(node),
        paths_(std::move(paths)),
        setting_(std::move(setting)),
        done_(std::move(done)) {}

  ~FileInputSetter() override {
    if (host_) {
      host_->DetachClient(this);
    }
  }

  void Start(content::WebContents& page) {
    host_ = content::DevToolsAgentHost::GetOrCreateFor(&page);
    if (!host_ || !host_->AttachClient(this)) {
      host_.reset();
      Finish("myArc could not reach the page's file input");
      return;
    }
    Send(kDescribe, "DOM.describeNode", base::DictValue());
  }

  // Sends the page nothing more and drops the callbacks. Safe to call from
  // either callback, since it leaves this object alive.
  void Cancel() {
    done_.Reset();
    setting_.Reset();
  }

 private:
  static constexpr int kDescribe = 1;
  static constexpr int kSetFiles = 2;

  void Send(int id, std::string_view method, base::DictValue params) {
    params.Set("backendNodeId", node_);
    base::DictValue message;
    message.Set("id", id);
    message.Set("method", method);
    message.Set("params", std::move(params));
    std::string payload;
    base::JSONWriter::Write(message, &payload);
    host_->DispatchProtocolMessage(this, base::as_byte_span(payload));
  }

  void DispatchProtocolMessage(content::DevToolsAgentHost* host,
                               base::span<const uint8_t> message) override {
    const std::optional<base::DictValue> parsed = base::JSONReader::ReadDict(
        std::string_view(reinterpret_cast<const char*>(message.data()),
                         message.size()),
        base::JSON_PARSE_RFC);
    const std::optional<int> id =
        parsed ? parsed->FindInt("id") : std::nullopt;
    if (!id || done_.is_null()) {
      return;
    }
    if (parsed->FindDict("error")) {
      Finish("The page did not take the files; take a new page.snapshot");
      return;
    }
    if (*id == kSetFiles) {
      Finish({});
      return;
    }
    if (*id != kDescribe) {
      return;
    }
    const base::DictValue* node = parsed->FindDictByDottedPath("result.node");
    if (std::string refusal = NodeRefusal(node); !refusal.empty()) {
      Finish(std::move(refusal));
      return;
    }
    base::ListValue files;
    for (const std::string& path : paths_) {
      files.Append(path);
    }
    base::DictValue params;
    params.Set("files", std::move(files));
    if (!std::move(setting_).Run()) {
      return;
    }
    Send(kSetFiles, "DOM.setFileInputFiles", std::move(params));
  }

  void AgentHostClosed(content::DevToolsAgentHost* host) override {
    host_.reset();
    Finish("The tab closed during the upload");
  }

  // Why the element can't take the files, or empty when it can.
  std::string NodeRefusal(const base::DictValue* node) const {
    const std::string* name = node ? node->FindString("nodeName") : nullptr;
    // Name and value by turns.
    const base::ListValue* attributes =
        node ? node->FindList("attributes") : nullptr;
    bool file = false;
    bool multiple = false;
    bool directory = false;
    for (size_t i = 0; attributes && i + 1 < attributes->size(); i += 2) {
      const std::string* key = (*attributes)[i].GetIfString();
      const std::string* value = (*attributes)[i + 1].GetIfString();
      if (!key || !value) {
        continue;
      }
      file |= *key == "type" && base::EqualsCaseInsensitiveASCII(*value, "file");
      multiple |= *key == "multiple";
      directory |= *key == "webkitdirectory";
    }
    if (!name || !base::EqualsCaseInsensitiveASCII(*name, "input") || !file) {
      return "The element is not a file input; page.upload needs the ref of an "
             "<input type=\"file\">";
    }
    if (directory) {
      return "The file input takes a folder, which page.upload can't choose";
    }
    if (paths_.size() > 1 && !multiple) {
      return "The file input takes one file; upload a single path";
    }
    return {};
  }

  void Finish(std::string refusal) {
    if (!done_.is_null()) {
      std::move(done_).Run(std::move(refusal));
    }
  }

  const int32_t node_;
  const std::vector<std::string> paths_;
  base::OnceCallback<bool()> setting_;
  // Gets why the files weren't set, or an empty string.
  base::OnceCallback<void(std::string)> done_;
  scoped_refptr<content::DevToolsAgentHost> host_;
};

// How long a control command keeps the page's renderer awake after it. Chrome
// throttles timers, animation frames and input in a hidden window, which
// makes a burst of commands in a background tab slow; a warm count avoids
// that without keeping an idle tab awake forever.
constexpr base::TimeDelta kStayAwakeIdle = base::Seconds(15);

class StayAwake;

std::map<content::WebContents*, std::unique_ptr<StayAwake>>& StayAwakes() {
  static base::NoDestructor<
      std::map<content::WebContents*, std::unique_ptr<StayAwake>>>
      stay_awakes;
  return *stay_awakes;
}

// Counts as capturing one tab, so its renderer treats the page as visible,
// until the idle timeout after the last command or until the tab closes.
class StayAwake final : public content::WebContentsObserver {
 public:
  explicit StayAwake(content::WebContents& page)
      : content::WebContentsObserver(&page), page_(&page) {}

  ~StayAwake() override { Release(); }

  void Touch() {
    if (!web_contents()) {
      return;
    }
    if (!held_) {
      awake_ = web_contents()->IncrementCapturerCount(
          gfx::Size(), /*stay_hidden=*/false, /*stay_awake=*/true,
          /*is_activity=*/true);
      held_ = true;
    }
    timer_.Start(FROM_HERE, kStayAwakeIdle,
                 base::BindOnce(&StayAwake::Idle, base::Unretained(this)));
  }

 private:
  void Release() {
    if (held_) {
      held_ = false;
      awake_.RunAndReset();
    }
    timer_.Stop();
  }

  void Idle() {
    Release();
    base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE,
        base::BindOnce(&StayAwake::Reap, weak_factory_.GetWeakPtr()));
  }

  // Deletes this entry once the tab is asleep again; a later command makes a
  // new one. A command that touched it again keeps it.
  void Reap() {
    if (timer_.IsRunning()) {
      return;
    }
    Observe(nullptr);
    StayAwakes().erase(page_);
  }

  void WebContentsDestroyed() override {
    Release();
    base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE,
        base::BindOnce(&StayAwake::Reap, weak_factory_.GetWeakPtr()));
  }

  // The map key, kept because `web_contents()` is null once the tab closed.
  const raw_ptr<content::WebContents, DisableDanglingPtrDetection> page_;
  bool held_ = false;
  base::ScopedClosureRunner awake_;
  base::OneShotTimer timer_;
  base::WeakPtrFactory<StayAwake> weak_factory_{this};
};

// Keeps `page` warm for a while after a command, as Chrome's own actor does
// for the length of one action.
void TouchStayAwake(content::WebContents& page) {
  auto& entries = StayAwakes();
  auto it = entries.find(&page);
  if (it == entries.end()) {
    it = entries.emplace(&page, std::make_unique<StayAwake>(page)).first;
  }
  it->second->Touch();
}

// Runs page.click, page.dblclick, page.hover, page.focus,
// page.scroll_into_view, page.fill, page.select or page.press on an element
// of the latest snapshot, then waits for the page to settle and answers with
// a new snapshot. The element is the DOM node the snapshot showed, acted on
// through the renderer's actor tools (chrome/renderer/actor) on the page's
// main frame: they scroll the element into view, check it is still there,
// enabled and not covered, and send real input events. page.focus has no
// actor tool, so after that check it focuses the element through
// ChromeRenderFrame::FocusNode, and page.upload sets files with
// FileInputSetter. A dialog that stops the page ends the wait: the answer
// then carries the dialog. Owns itself and deletes itself after answering.
//
// The agent's tab is usually in the background. While the action runs it
// counts as captured, as Chrome's own actor does, so the renderer treats the
// page as visible and runs its timers on time instead of batching them.
class ActionRun final : public content::WebContentsObserver {
 public:
  ActionRun(content::WebContents& page,
            uint64_t item,
            rust::Box<foundation::ControlReply> reply,
            foundation::ActionStart start,
            bool watched)
      : ActionRun(page, item, *reply, std::move(start), watched) {
    owned_reply_ = std::move(reply);
  }

  // One step of a page.batch: it shares the batch's reply, and `done` gets
  // the outcome instead of the reply.
  ActionRun(content::WebContents& page,
            uint64_t item,
            foundation::ControlReply& reply,
            foundation::ActionStart start,
            bool watched,
            base::OnceCallback<void(foundation::ActionStatus, std::string)>
                done)
      : ActionRun(page, item, reply, std::move(start), watched) {
    step_done_ = std::move(done);
  }

  ActionRun(content::WebContents& page,
            uint64_t item,
            foundation::ControlReply& reply,
            foundation::ActionStart start,
            bool watched)
      : content::WebContentsObserver(&page),
        item_(item),
        reply_(&reply),
        start_(std::move(start)),
        watched_(watched),
        limits_(foundation::control_action_limits()),
        task_id_(actor::TaskId(++last_task_id_)) {}

  ~ActionRun() override {
    if (frame_.is_bound()) {
      frame_->CancelTool(task_id_);
    }
  }

  void Start() {
    content::RenderFrameHost* frame = web_contents()->GetPrimaryMainFrame();
    if (!frame->IsRenderFrameLive()) {
      Finish(foundation::ActionStatus::Refused,
             "The page is not running; reload it with tab.reload first");
      return;
    }
    frame->GetRemoteAssociatedInterfaces()->GetInterface(&frame_);
    frame_.set_disconnect_handler(base::BindOnce(&ActionRun::OnFrameGone,
                                                 base::Unretained(this)));
    awake_ = web_contents()->IncrementCapturerCount(
        gfx::Size(), /*stay_hidden=*/false, /*stay_awake=*/true,
        /*is_activity=*/true);
    timer_.Start(FROM_HERE, base::Milliseconds(limits_.action_wait_ms),
                 base::BindOnce(&ActionRun::OnActionTimeout,
                                base::Unretained(this)));
    dialogs_ = WatchDialogs(*web_contents(),
                            base::BindRepeating(&ActionRun::OnDialog,
                                                base::Unretained(this)));
    using Kind = foundation::PageActKind;
    switch (start_.kind) {
      case Kind::Click:
        Initialize(Click(actor::mojom::ClickCount::kSingle));
        return;
      case Kind::DoubleClick:
        Initialize(Click(actor::mojom::ClickCount::kDouble));
        return;
      case Kind::Hover:
        Initialize(actor::mojom::ToolAction::NewMouseMove(
            actor::mojom::MouseMoveAction::New()));
        return;
      case Kind::ScrollIntoView:
      case Kind::Focus:
        // Focus first checks the element and scrolls it into view, then
        // focuses it in Acted() without sending pointer events.
        Initialize(actor::mojom::ToolAction::NewScrollTo(
            actor::mojom::ScrollToAction::New()));
        return;
      case Kind::Fill: {
        if (!watched_) {
          // Nobody is watching, so the text goes in in one step, as a paste
          // does: no per-keystroke delays, and the page still sees the input
          // event a user's edit fires.
          frame_->InsertText(
              start_.node, std::string(start_.text),
              base::BindOnce(&ActionRun::OnInserted,
                             weak_factory_.GetWeakPtr()));
          return;
        }
        auto type = actor::mojom::TypeAction::New();
        type->mode = actor::mojom::TypeAction::Mode::kDeleteExisting;
        type->text = std::string(start_.text);
        type->follow_by_enter = false;
        Initialize(actor::mojom::ToolAction::NewType(std::move(type)));
        return;
      }
      case Kind::Select:
        ReadSelectOptions(*frame);
        return;
      case Kind::Upload:
        CheckFiles();
        return;
      case Kind::Press:
        if (start_.focus_first) {
          Initialize(Click(actor::mojom::ClickCount::kSingle));
        } else {
          Acted();
        }
        return;
      case Kind::Scroll: {
        auto scroll = actor::mojom::ScrollAction::New();
        const std::string_view dir(start_.text.data(), start_.text.size());
        if (dir == "up") {
          scroll->direction = blink::mojom::ScrollDirectionPhysical::kUp;
        } else if (dir == "left") {
          scroll->direction = blink::mojom::ScrollDirectionPhysical::kLeft;
        } else if (dir == "right") {
          scroll->direction = blink::mojom::ScrollDirectionPhysical::kRight;
        } else {
          scroll->direction = blink::mojom::ScrollDirectionPhysical::kDown;
        }
        scroll->amount = actor::mojom::ScrollAmount::NewDistance(480.0f);
        Initialize(actor::mojom::ToolAction::NewScroll(std::move(scroll)));
        return;
      }
      default:
        Finish(foundation::ActionStatus::Refused, "Unknown page action");
        return;
    }
  }

 private:
  enum class Phase { kActing, kSettling, kSnapshot, kQuiet };

  static actor::mojom::ToolActionPtr Click(actor::mojom::ClickCount count) {
    auto click = actor::mojom::ClickAction::New();
    click->type = actor::mojom::ClickType::kLeft;
    click->count = count;
    return actor::mojom::ToolAction::NewClick(std::move(click));
  }

  // Checks the target and scrolls it into view, then runs the action.
  void Initialize(actor::mojom::ToolActionPtr action) {
    // The renderer's actor::ToolExecutor CHECKs GlicActor, so without it the
    // page would crash instead of acting.
    if (!base::FeatureList::IsEnabled(features::kGlicActor)) {
      Finish(foundation::ActionStatus::Refused,
             "Page actions are off in this build (GlicActor is disabled); "
             "page.snapshot and page.text still work");
      return;
    }
    auto invocation = actor::mojom::ToolInvocation::New();
    invocation->task_id = task_id_;
    invocation->action = std::move(action);
    invocation->target =
        actor::mojom::ToolTarget::NewDomNodeId(start_.node);
    frame_->InitializeTool(std::move(invocation),
                           base::BindOnce(&ActionRun::OnInitialized,
                                          weak_factory_.GetWeakPtr()));
  }

  void OnInitialized(actor::mojom::InitializeToolResultPtr result) {
    if (phase_ != Phase::kActing || done_) {
      return;
    }
    if (result->is_error_result()) {
      Finish(foundation::ActionStatus::Refused,
             base::StrCat({"The page refused the action (",
                           Describe(*result->get_error_result()),
                           "); take a new page.snapshot"}));
      return;
    }
    frame_->ExecuteTool(task_id_, base::BindOnce(&ActionRun::OnExecuted,
                                                 weak_factory_.GetWeakPtr()));
  }

  void OnExecuted(actor::mojom::ActionResultPtr result) {
    if (phase_ != Phase::kActing || done_) {
      return;
    }
    if (result->code != actor::mojom::ActionResultCode::kOk) {
      Finish(foundation::ActionStatus::Unknown,
             base::StrCat({"The action stopped partway (", Describe(*result),
                           "); take page.snapshot before retrying"}));
      return;
    }
    Acted();
  }

  // The one-step fill ran, or declined (e.g. a contenteditable rich editor or
  // an element that needs scrolling first), in which case fall back to
  // TypeAction's full key synthesis.
  void OnInserted(bool ok) {
    if (phase_ != Phase::kActing || done_) {
      return;
    }
    if (!ok) {
      auto type = actor::mojom::TypeAction::New();
      type->mode = actor::mojom::TypeAction::Mode::kDeleteExisting;
      type->text = std::string(start_.text);
      type->follow_by_enter = false;
      Initialize(actor::mojom::ToolAction::NewType(std::move(type)));
      return;
    }
    Acted();
  }

  // The element action is done; press the key, if any, and settle. The key
  // goes to the focused frame, so it must be one the snapshot shows; a
  // cross-origin frame gets no keys from the agent.
  void Acted() {
    if (start_.kind == foundation::PageActKind::Focus) {
      frame_->FocusNode(start_.node, base::BindOnce(&ActionRun::OnFocused,
                                                    weak_factory_.GetWeakPtr()));
      return;
    }
    if (start_.kind == foundation::PageActKind::Press) {
      if (std::string refusal = PageRefusal(*web_contents());
          !refusal.empty()) {
        Finish(start_.focus_first ? foundation::ActionStatus::Unknown
                                  : foundation::ActionStatus::Refused,
               std::move(refusal));
        return;
      }
      content::RenderFrameHost* main = web_contents()->GetPrimaryMainFrame();
      content::RenderFrameHost* focused = web_contents()->GetFocusedFrame();
      if (focused && !SnapshotShows(*focused, *main)) {
        Finish(start_.focus_first ? foundation::ActionStatus::Unknown
                                  : foundation::ActionStatus::Refused,
               "Focus is in a frame the agent can't see; click a ref first");
        return;
      }
      content::RenderWidgetHost* widget = main->GetRenderWidgetHost();
      if (!widget) {
        Finish(foundation::ActionStatus::Unknown,
               "The page went away before the key press");
        return;
      }
      PressKey(*widget, start_.key);
    }
    Settle();
  }

  void OnFocused(bool focused) {
    if (phase_ != Phase::kActing || done_) {
      return;
    }
    if (!focused) {
      Finish(foundation::ActionStatus::Refused,
             "The element can't take focus; take a new page.snapshot");
      return;
    }
    Settle();
  }

  void CheckFiles() {
    nothing_ran_ = true;
    std::vector<std::string> paths;
    for (const rust::String& path : start_.paths) {
      paths.emplace_back(path);
    }
    base::ThreadPool::PostTaskAndReplyWithResult(
        FROM_HERE,
        {base::MayBlock(), base::TaskPriority::USER_VISIBLE,
         base::TaskShutdownBehavior::CONTINUE_ON_SHUTDOWN},
        base::BindOnce(&UploadRefusal, paths),
        base::BindOnce(&ActionRun::OnFilesChecked, weak_factory_.GetWeakPtr(),
                       paths));
  }

  void OnFilesChecked(std::vector<std::string> paths, std::string refusal) {
    if (done_) {
      return;
    }
    if (refusal.empty()) {
      refusal = PageRefusal(*web_contents());
    }
    if (!refusal.empty()) {
      Finish(foundation::ActionStatus::Refused, std::move(refusal));
      return;
    }
    file_setter_ = std::make_unique<FileInputSetter>(
        start_.node, std::move(paths),
        base::BindOnce(&ActionRun::OnSettingFiles, base::Unretained(this)),
        base::BindOnce(&ActionRun::OnFilesSet, base::Unretained(this)));
    file_setter_->Start(*web_contents());
  }

  // Whether the page may get the files: the run is still going and the tab
  // still shows a page control can use.
  bool OnSettingFiles() {
    if (done_ || !web_contents()) {
      return false;
    }
    if (std::string refusal = PageRefusal(*web_contents()); !refusal.empty()) {
      Finish(foundation::ActionStatus::Refused, std::move(refusal));
      return false;
    }
    nothing_ran_ = false;
    return true;
  }

  void OnFilesSet(std::string refusal) {
    if (phase_ != Phase::kActing || done_) {
      return;
    }
    if (!refusal.empty()) {
      Finish(nothing_ran_ ? foundation::ActionStatus::Refused
                          : foundation::ActionStatus::Unknown,
             std::move(refusal));
      return;
    }
    Acted();
  }

  // The page stopped at a dialog, most likely one the action opened, and
  // nothing more can happen until it is answered.
  void OnDialog() {
    if (nothing_ran_) {
      Finish(foundation::ActionStatus::Refused,
             "The page opened a dialog before the action ran; answer it with "
             "page.dialog first");
      return;
    }
    const bool typing = phase_ == Phase::kActing &&
                        start_.kind == foundation::PageActKind::Fill;
    Finish(foundation::ActionStatus::Dialog,
           typing ? "The dialog interrupted the typing; check the field after "
                    "answering it"
                  : "");
  }

  void ReadSelectOptions(content::RenderFrameHost& frame) {
    nothing_ran_ = true;
    frame.GetRemoteInterfaces()->GetInterface(
        agent_.BindNewPipeAndPassReceiver());
    agent_.set_disconnect_handler(
        base::BindOnce(&ActionRun::Finish, base::Unretained(this),
                       foundation::ActionStatus::Refused,
                       "The page did not report the select's options; take "
                       "a new page.snapshot"));
    auto options = blink::mojom::AIPageContentOptions::New();
    options->mode = blink::mojom::AIPageContentMode::kDefault;
    options->on_critical_path = true;
    agent_->GetAIPageContent(std::move(options),
                             base::BindOnce(&ActionRun::OnPageContent,
                                            weak_factory_.GetWeakPtr()));
  }

  void OnPageContent(blink::mojom::AIPageContentPtr content) {
    agent_.reset();
    nothing_ran_ = false;
    if (done_) {
      return;
    }
    rust::Vec<foundation::SelectOptionRecord> options;
    if (!content || !SelectOptionsOf(*content, start_.node,
                                     limits_.max_select_options, options)) {
      Finish(foundation::ActionStatus::Refused,
             "The select is no longer on the page; take a new page.snapshot");
      return;
    }
    const foundation::ChoiceResult choice =
        foundation::choose_select_option(*reply_, std::move(options));
    if (!choice.ok) {
      // The core answered already; finish through the owner for batch steps.
      Finish(foundation::ActionStatus::Refused, {});
      return;
    }
    auto select = actor::mojom::SelectAction::New();
    select->match_text = std::string(choice.value);
    select->match_mode = actor::mojom::SelectAction::OptionMatchMode::kValue;
    Initialize(actor::mojom::ToolAction::NewSelect(std::move(select)));
  }

  void OnActionTimeout() {
    if (nothing_ran_) {
      // Nothing ran yet, so the snapshot's references stay usable.
      Finish(foundation::ActionStatus::TimedOut, {});
      return;
    }
    if (frame_.is_bound()) {
      frame_->CancelTool(task_id_);
    }
    Finish(foundation::ActionStatus::Unknown,
           "The page did not finish the action in time; take page.snapshot "
           "before retrying");
  }

  void OnFrameGone() {
    frame_.reset();
    if (phase_ != Phase::kActing) {
      return;
    }
    // A link the click followed replaces the frame.
    if (navigating_ || navigated_) {
      Settle();
      return;
    }
    Finish(foundation::ActionStatus::Unknown,
           "The page went away during the action; take page.snapshot");
  }

  // Waits for the page to settle: for a started navigation to finish and
  // the new page to load, or else for the page to go quiet. Quiet means two
  // snapshots `kQuietWindow` apart hold the same outline while the tab
  // isn't navigating or loading; the first is taken right after the action.
  // The window is longer than the short timers pages use to show a result.
  // Gives up after the cap and snapshots what is there.
  void Settle() {
    if (phase_ != Phase::kActing || done_) {
      return;
    }
    if (!step_done_.is_null()) {
      // A batch step hands back at once: the batch snapshots once at its end.
      Finish(foundation::ActionStatus::Done, {});
      return;
    }
    phase_ = Phase::kSettling;
    if (start_.quiet) {
      // Asked for no outline: wait only for a navigation the action started,
      // which would make the revision unusable, and answer without one.
      phase_ = Phase::kQuiet;
      QuietSettle();
      return;
    }
    timer_.Start(FROM_HERE, base::Milliseconds(limits_.settle_cap_ms),
                 base::BindOnce(&ActionRun::OnSettleTimeout,
                                base::Unretained(this)));
    if (start_.kind == foundation::PageActKind::Fill && !watched_) {
      // The one-step fill above changes the value at once, so one snapshot
      // says what it did; there is no quiet window to wait for.
      Snapshot();
      return;
    }
    MaybeSnapshot();
  }

  // Answers a quiet run once nothing is loading, or at the settle cap.
  void QuietSettle() {
    if (done_ || phase_ != Phase::kQuiet) {
      return;
    }
    timer_.Stop();
    if (navigating_ || web_contents()->IsLoading()) {
      timer_.Start(FROM_HERE, base::Milliseconds(limits_.settle_cap_ms),
                   base::BindOnce(&ActionRun::AnswerQuiet,
                                  base::Unretained(this)));
      return;
    }
    AnswerQuiet();
  }

  void AnswerQuiet() {
    if (done_) {
      return;
    }
    done_ = true;
    timer_.Stop();
    base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, base::BindOnce(&ActionRun::AnswerQuietAndDelete,
                                  weak_factory_.GetWeakPtr()));
  }

  void AnswerQuietAndDelete() {
    foundation::TabStateRecord tab{};
    tab.item = item_;
    foundation::ActionStatus status = foundation::ActionStatus::Done;
    std::string reason;
    if (auto* page = web_contents()) {
      if (std::string refusal = PageRefusal(*page); !refusal.empty()) {
        status = foundation::ActionStatus::Unknown;
        reason = std::move(refusal);
      } else {
        tab = StateOf(item_, *page);
      }
    } else {
      status = foundation::ActionStatus::Unknown;
      reason = "The tab closed during the action";
    }
    foundation::answer_quiet_action(*reply_, status,
                                    rust::Str(reason.data(), reason.size()),
                                    std::move(tab), navigated_);
    delete this;
  }

  static constexpr base::TimeDelta kQuietWindow = base::Milliseconds(250);
  // The same wait in a window nobody is watching: a script's next command
  // follows at once, so a page that already settled answers sooner.
  static constexpr base::TimeDelta kBackgroundQuietWindow =
      base::Milliseconds(30);

  void Probe() {
    if (phase_ != Phase::kSettling || done_ || navigating_ || new_document_ ||
        probing_) {
      return;
    }
    probing_ = true;
    TakeSnapshot(*web_contents(),
                 base::Milliseconds(limits_.snapshot_timeout_ms),
                 base::BindOnce(&ActionRun::OnProbe,
                                weak_factory_.GetWeakPtr()));
  }

  void OnProbe(Collected collected) {
    probing_ = false;
    if (phase_ != Phase::kSettling || done_ || navigating_ || new_document_) {
      // A navigation took over; it settles through MaybeSnapshot.
      MaybeSnapshot();
      return;
    }
    if (collected.status == TabStatus::Done && probe_ &&
        SameContent(*probe_, collected) && !web_contents()->IsLoading()) {
      phase_ = Phase::kSnapshot;
      timer_.Stop();
      OnSnapshot(std::move(collected));
      return;
    }
    if (collected.status == TabStatus::Done) {
      probe_ = std::move(collected);
    }
    quiet_timer_.Start(FROM_HERE,
                       watched_ ? kQuietWindow : kBackgroundQuietWindow,
                       base::BindOnce(&ActionRun::Probe,
                                      base::Unretained(this)));
  }

  void OnSettleTimeout() {
    settled_ = false;
    Snapshot();
  }

  void MaybeSnapshot() {
    if (phase_ != Phase::kSettling || done_ || navigating_) {
      return;
    }
    if (new_document_) {
      if (loaded_) {
        Snapshot();
      }
    } else if (!quiet_timer_.IsRunning()) {
      Probe();
    }
  }

  void Snapshot() {
    if (phase_ != Phase::kSettling || done_) {
      return;
    }
    phase_ = Phase::kSnapshot;
    timer_.Stop();
    quiet_timer_.Stop();
    if (web_contents()->IsCrashed()) {
      Finish(foundation::ActionStatus::Unknown,
             base::StrCat({"The page crashed after the action (",
                           CrashDetail(*web_contents()),
                           "); reload it and take page.snapshot"}));
      return;
    }
    TakeSnapshot(*web_contents(),
                 base::Milliseconds(limits_.snapshot_timeout_ms),
                 base::BindOnce(&ActionRun::OnSnapshot,
                                weak_factory_.GetWeakPtr()));
  }

  void OnSnapshot(Collected collected) {
    if (done_) {
      return;
    }
    if (collected.status != TabStatus::Done || !web_contents()) {
      Finish(foundation::ActionStatus::Unknown,
             base::StrCat({"The action ran, but the snapshot after it failed (",
                           collected.reason, "); take page.snapshot"}));
      return;
    }
    if (std::string refusal = PageRefusal(*web_contents()); !refusal.empty()) {
      Finish(foundation::ActionStatus::Unknown,
             base::StrCat({"The action ran, but ", refusal}));
      return;
    }
    done_ = true;
    foundation::answer_action_request(
        *reply_, foundation::ActionStatus::Done, {},
        StateOf(item_, *web_contents()), navigated_, settled_,
        collected.document, collected.root, collected.focus,
        collected.source_truncated, std::move(collected.nodes));
    delete this;
  }

  void DidStartNavigation(content::NavigationHandle* handle) override {
    if (handle->IsInPrimaryMainFrame() && !handle->IsSameDocument()) {
      navigating_ = true;
    }
  }

  void DidFinishNavigation(content::NavigationHandle* handle) override {
    if (!handle->IsInPrimaryMainFrame()) {
      return;
    }
    if (handle->HasCommitted()) {
      navigated_ = true;
      if (!handle->IsSameDocument()) {
        new_document_ = true;
        loaded_ = !web_contents()->IsLoading();
        if (nothing_ran_ && start_.kind == foundation::PageActKind::Upload) {
          Finish(foundation::ActionStatus::Stale,
                 "The page navigated before the upload; run page.snapshot "
                 "again");
          return;
        }
      }
    }
    if (!handle->IsSameDocument()) {
      navigating_ = false;
    }
    if (phase_ == Phase::kQuiet) {
      QuietSettle();
      return;
    }
    MaybeSnapshot();
  }

  void DidStopLoading() override {
    loaded_ = true;
    if (phase_ == Phase::kQuiet) {
      QuietSettle();
      return;
    }
    MaybeSnapshot();
  }

  void PrimaryMainFrameRenderProcessGone(
      base::TerminationStatus status) override {
    const std::string detail = CrashDetail(*web_contents());
    LOG(WARNING) << "Control action page crashed: " << detail;
    Finish(foundation::ActionStatus::Unknown,
           base::StrCat({"The page crashed during the action (", detail,
                         "); reload it and take page.snapshot"}));
  }

  void WebContentsDestroyed() override {
    Finish(foundation::ActionStatus::Unknown,
           "The tab closed during the action");
  }

  void Finish(foundation::ActionStatus status, std::string reason) {
    if (done_) {
      return;
    }
    done_ = true;
    timer_.Stop();
    if (file_setter_) {
      // The answer goes out in a later task; the page must not get the files
      // before then.
      file_setter_->Cancel();
    }
    base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE,
        base::BindOnce(&ActionRun::AnswerAndDelete, weak_factory_.GetWeakPtr(),
                       status, std::move(reason)));
  }

  void AnswerAndDelete(foundation::ActionStatus status, std::string reason) {
    if (!step_done_.is_null()) {
      base::OnceCallback<void(foundation::ActionStatus, std::string)> done =
          std::move(step_done_);
      // The batch owns this step and destroys it in OnStep.
      std::move(done).Run(status, std::move(reason));
      return;
    }
    foundation::TabStateRecord tab{};
    tab.item = item_;
    if (auto* page = web_contents(); page && PageRefusal(*page).empty()) {
      tab = StateOf(item_, *page);
    }
    foundation::answer_action_request(
        *reply_, status, rust::Str(reason.data(), reason.size()),
        std::move(tab), navigated_, settled_, 0, 0, 0, false, {});
    delete this;
  }

  static inline int32_t last_task_id_ = 0;

  const uint64_t item_;
  // A standalone run owns the reply; a batch step uses the batch's.
  std::optional<rust::Box<foundation::ControlReply>> owned_reply_;
  raw_ptr<foundation::ControlReply, DisableDanglingPtrDetection> reply_;
  // Set for a batch step, which reports here instead of answering.
  base::OnceCallback<void(foundation::ActionStatus, std::string)> step_done_;
  const foundation::ActionStart start_;
  // Whether the user is watching the window; see BrowserWorkspaceAdapter.
  const bool watched_;
  const foundation::ActionLimits limits_;
  const actor::TaskId task_id_;
  mojo::AssociatedRemote<chrome::mojom::ChromeRenderFrame> frame_;
  // Keeps the page treated as visible until the answer.
  base::ScopedClosureRunner awake_;
  mojo::Remote<blink::mojom::AIPageContentAgent> agent_;
  Phase phase_ = Phase::kActing;
  bool navigating_ = false;
  bool navigated_ = false;
  bool new_document_ = false;
  bool loaded_ = false;
  bool settled_ = true;
  bool done_ = false;
  bool probing_ = false;
  // page.select is reading the select's options, or page.upload is checking
  // the files and the element; the page hasn't changed yet.
  bool nothing_ran_ = false;
  std::unique_ptr<FileInputSetter> file_setter_;
  base::CallbackListSubscription dialogs_;
  // The latest quiet-window snapshot.
  std::optional<Collected> probe_;
  base::OneShotTimer timer_;
  base::OneShotTimer quiet_timer_;
  base::WeakPtrFactory<ActionRun> weak_factory_{this};
};

// Runs page.batch: up to 16 actions of one snapshot on one tab, one after
// another through the same actor tools, and answers once, with a snapshot
// after the last action or with the tab's state alone when the batch is
// quiet. Stops at the first action that refuses, fails or navigates, since
// the rest of the batch acts on the page the snapshot showed. Owns itself and
// deletes itself after answering.
class BatchRun final : public content::WebContentsObserver {
 public:
  BatchRun(content::WebContents& page,
           uint64_t item,
           rust::Box<foundation::ControlReply> reply,
           bool quiet,
           bool watched)
      : content::WebContentsObserver(&page),
        item_(item),
        reply_(std::move(reply)),
        quiet_(quiet),
        watched_(watched),
        limits_(foundation::control_action_limits()) {}

  void Start() {
    content::WebContents* page = web_contents();
    if (!page) {
      Finish(foundation::ActionStatus::Unknown,
             "The tab closed before the batch");
      return;
    }
    if (page->IsCrashed()) {
      Finish(foundation::ActionStatus::Unknown,
             base::StrCat({"The page crashed before the batch (",
                           CrashDetail(*page), "); reload it and take "
                           "page.snapshot"}));
      return;
    }
    document_ = DocumentOf(*page);
    dialogs_ = WatchDialogs(
        *page,
        base::BindRepeating(&BatchRun::OnDialog, base::Unretained(this)));
    timer_.Start(FROM_HERE, base::Milliseconds(limits_.settle_cap_ms),
                 base::BindOnce(&BatchRun::OnTimeout, base::Unretained(this)));
    Next();
  }

 private:
  // Starts the next action; the core answered already when it can't begin.
  void Next() {
    if (done_) {
      return;
    }
    content::WebContents* page = web_contents();
    if (!page) {
      Finish(foundation::ActionStatus::Unknown,
             "The tab closed during the batch");
      return;
    }
    const foundation::ActionStart start =
        foundation::begin_batch_action(*reply_, DocumentOf(*page));
    if (!start.ok) {
      // The core answered: the reference or the parameters don't fit.
      done_ = true;
      timer_.Stop();
      delete this;
      return;
    }
    last_ = start.last;
    ++step_;
    child_ = std::make_unique<ActionRun>(
        *page, item_, *reply_, start, watched_,
        base::BindOnce(&BatchRun::OnStep, weak_factory_.GetWeakPtr()));
    child_->Start();
  }

  void OnStep(foundation::ActionStatus status, std::string reason) {
    child_.reset();
    if (done_) {
      return;
    }
    if (status == foundation::ActionStatus::Dialog) {
      FinishAtDialog(std::move(reason));
      return;
    }
    if (status != foundation::ActionStatus::Done) {
      Finish(status,
             base::StrCat({"Action ", base::NumberToString(step_), ": ",
                           reason}));
      return;
    }
    content::WebContents* page = web_contents();
    if (!page) {
      Finish(foundation::ActionStatus::Unknown,
             "The tab closed during the batch");
      return;
    }
    if (DocumentOf(*page) != document_ || page->IsLoading()) {
      // The action navigated, so the rest of the batch refers to the page it
      // left. Answer once the new page loaded.
      navigated_ = true;
      waiting_ = true;
      if (page->IsLoading()) {
        return;
      }
      Answer();
      return;
    }
    if (last_) {
      Answer();
      return;
    }
    Next();
  }

  // A running action reports the dialog itself, through OnStep.
  void OnDialog() {
    if (!child_) {
      FinishAtDialog({});
    }
  }

  // `reason` is what the interrupted action says about itself, if anything.
  void FinishAtDialog(std::string reason) {
    if (!last_) {
      reason = base::StrCat({"The dialog opened at action ",
                             base::NumberToString(step_),
                             "; the actions after it did not run",
                             reason.empty() ? "" : ". ", reason});
    }
    Finish(foundation::ActionStatus::Dialog, std::move(reason));
  }

  // Answers with a snapshot after the last action, or with the state alone
  // when the batch is quiet.
  void Answer() {
    if (done_ || answering_) {
      return;
    }
    answering_ = true;
    if (quiet_) {
      base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
          FROM_HERE, base::BindOnce(&BatchRun::AnswerQuietAndDelete,
                                    weak_factory_.GetWeakPtr()));
      return;
    }
    TakeSnapshot(*web_contents(),
                 base::Milliseconds(limits_.snapshot_timeout_ms),
                 base::BindOnce(&BatchRun::OnSnapshot,
                                weak_factory_.GetWeakPtr()));
  }

  void OnSnapshot(Collected collected) {
    if (done_) {
      return;
    }
    if (collected.status != TabStatus::Done || !web_contents()) {
      Finish(foundation::ActionStatus::Unknown,
             base::StrCat({"The batch ran, but the snapshot after it failed (",
                           collected.reason, "); take page.snapshot"}));
      return;
    }
    if (std::string refusal = PageRefusal(*web_contents()); !refusal.empty()) {
      Finish(foundation::ActionStatus::Unknown,
             base::StrCat({"The batch ran, but ", refusal}));
      return;
    }
    done_ = true;
    timer_.Stop();
    foundation::answer_action_request(
        *reply_, foundation::ActionStatus::Done, {},
        StateOf(item_, *web_contents()), navigated_, settled_,
        collected.document, collected.root, collected.focus,
        collected.source_truncated, std::move(collected.nodes));
    delete this;
  }

  void AnswerQuietAndDelete() {
    foundation::TabStateRecord tab{};
    tab.item = item_;
    foundation::ActionStatus status = foundation::ActionStatus::Done;
    std::string reason;
    if (auto* page = web_contents()) {
      if (std::string refusal = PageRefusal(*page); !refusal.empty()) {
        status = foundation::ActionStatus::Unknown;
        reason = std::move(refusal);
      } else {
        tab = StateOf(item_, *page);
      }
    } else {
      status = foundation::ActionStatus::Unknown;
      reason = "The tab closed during the batch";
    }
    done_ = true;
    timer_.Stop();
    foundation::answer_quiet_action(*reply_, status,
                                    rust::Str(reason.data(), reason.size()),
                                    std::move(tab), navigated_);
    delete this;
  }

  void OnTimeout() {
    Finish(foundation::ActionStatus::Unknown,
           base::StrCat({"The batch did not finish within the time limit after "
                         "action ",
                         base::NumberToString(step_),
                         "; take page.snapshot before retrying"}));
  }

  void DidStopLoading() override {
    if (waiting_ && !done_) {
      waiting_ = false;
      Answer();
    }
  }

  void WebContentsDestroyed() override {
    Finish(foundation::ActionStatus::Unknown,
           "The tab closed during the batch");
  }

  void Finish(foundation::ActionStatus status, std::string reason) {
    if (done_) {
      return;
    }
    done_ = true;
    timer_.Stop();
    child_.reset();
    base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE,
        base::BindOnce(&BatchRun::AnswerAndDelete, weak_factory_.GetWeakPtr(),
                       status, std::move(reason)));
  }

  void AnswerAndDelete(foundation::ActionStatus status, std::string reason) {
    foundation::TabStateRecord tab{};
    tab.item = item_;
    if (auto* page = web_contents()) {
      if (PageRefusal(*page).empty()) {
        tab = StateOf(item_, *page);
      }
    }
    foundation::answer_action_request(
        *reply_, status, rust::Str(reason.data(), reason.size()),
        std::move(tab), navigated_, settled_, 0, 0, 0, false, {});
    delete this;
  }

  const uint64_t item_;
  rust::Box<foundation::ControlReply> reply_;
  // Destroy the step (invalidating its callbacks) before freeing its reply.
  std::unique_ptr<ActionRun> child_;
  const bool quiet_;
  const bool watched_;
  const foundation::ActionLimits limits_;
  uint64_t document_ = 0;
  size_t step_ = 0;
  bool last_ = false;
  bool navigated_ = false;
  bool settled_ = true;
  bool waiting_ = false;
  bool answering_ = false;
  bool done_ = false;
  base::CallbackListSubscription dialogs_;
  base::OneShotTimer timer_;
  base::WeakPtrFactory<BatchRun> weak_factory_{this};
};

class ScreenshotTaker final : public content::WebContentsObserver {
 public:
  ScreenshotTaker(content::WebContents& page,
                  uint64_t item,
                  rust::Box<foundation::ControlReply> reply)
      : content::WebContentsObserver(&page),
        item_(item),
        reply_(std::move(reply)) {}

  void Start(base::TimeDelta timeout) {
    awake_ = web_contents()->IncrementCapturerCount(
        gfx::Size(), /*stay_hidden=*/false, /*stay_awake=*/true,
        /*is_activity=*/true);
    content::RenderWidgetHostView* view =
        web_contents()->GetRenderWidgetHostView();
    if (!view) {
      FinishError(TabStatus::Invalid,
                  "The tab has no rendered view yet; retry once it loads");
      return;
    }
#if !BUILDFLAG(IS_MAC)
    // An agent's tab is usually in no window, or in a hidden one.
    if (OffscreenFrames::IsNeededFor(*view)) {
      offscreen_ = OffscreenFrames::Start(*view);
      if (!offscreen_) {
        FinishError(TabStatus::Invalid,
                    "The tab is not being drawn, because no myArc window is on "
                    "screen; show one and retry");
        return;
      }
    }
#endif
    const gfx::Size target = ScaleScreenshotSize(view->GetViewBounds().size());
    timer_.Start(FROM_HERE, timeout,
                 base::BindOnce(&ScreenshotTaker::FinishError,
                                base::Unretained(this), TabStatus::TimedOut,
                                "Timed out waiting for the tab screenshot"));
    view->CopyFromSurface(
        gfx::Rect(), target, timeout,
        base::BindOnce(&ScreenshotTaker::OnCaptured,
                       weak_factory_.GetWeakPtr()));
  }

  void WebContentsDestroyed() override {
    FinishError(TabStatus::Stale,
                "The tab closed before the screenshot finished");
  }

 private:
  void OnCaptured(const content::CopyFromSurfaceResult& result) {
    if (finished_) {
      return;
    }
    if (!result.has_value() || result->bitmap.drawsNothing()) {
      FinishError(TabStatus::NotCommitted,
                  "The tab did not produce a screenshot frame");
      return;
    }
    if (std::string refusal = PageRefusal(*web_contents()); !refusal.empty()) {
      FinishError(TabStatus::Denied, std::move(refusal));
      return;
    }
    url_ = web_contents()->GetLastCommittedURL().spec();
    title_ = base::UTF16ToUTF8(web_contents()->GetTitle());
    base::ThreadPool::PostTaskAndReplyWithResult(
        FROM_HERE, {base::MayBlock(), base::TaskPriority::USER_VISIBLE},
        base::BindOnce(&EncodeScreenshotBitmap, result->bitmap),
        base::BindOnce(&ScreenshotTaker::OnEncoded,
                       weak_factory_.GetWeakPtr()));
  }

  void OnEncoded(EncodedScreenshot encoded) {
    if (finished_) {
      return;
    }
    if (encoded.data_base64.empty()) {
      FinishError(TabStatus::Invalid,
                  "Could not encode screenshot within the size limit");
      return;
    }
    finished_ = true;
    StopCapturing();
    foundation::ScreenshotRecord record;
    record.item = item_;
    record.url = url_;
    record.title = title_;
    record.mime_type = std::move(encoded.mime_type);
    record.width = encoded.width;
    record.height = encoded.height;
    record.data_base64 = std::move(encoded.data_base64);
    foundation::answer_screenshot_request(*reply_, TabStatus::Done, "",
                                          std::move(record));
    base::SingleThreadTaskRunner::GetCurrentDefault()->DeleteSoon(FROM_HERE,
                                                                  this);
  }

  void FinishError(TabStatus status, std::string reason) {
    if (finished_) {
      return;
    }
    finished_ = true;
    StopCapturing();
    foundation::ScreenshotRecord empty;
    empty.item = item_;
    foundation::answer_screenshot_request(*reply_, status, reason,
                                          std::move(empty));
    base::SingleThreadTaskRunner::GetCurrentDefault()->DeleteSoon(FROM_HERE,
                                                                  this);
  }

  void StopCapturing() {
    timer_.Stop();
    Observe(nullptr);
#if !BUILDFLAG(IS_MAC)
    offscreen_.reset();
#endif
    awake_.RunAndReset();
  }

  const uint64_t item_;
  rust::Box<foundation::ControlReply> reply_;
  base::ScopedClosureRunner awake_;
#if !BUILDFLAG(IS_MAC)
  std::unique_ptr<OffscreenFrames> offscreen_;
#endif
  base::OneShotTimer timer_;
  std::string url_;
  std::string title_;
  bool finished_ = false;
  base::WeakPtrFactory<ScreenshotTaker> weak_factory_{this};
};

class LoadWait final : public content::WebContentsObserver {
 public:
  LoadWait(content::WebContents& page,
           uint64_t item,
           rust::Box<foundation::ControlReply> reply)
      : content::WebContentsObserver(&page),
        item_(item),
        reply_(std::move(reply)) {}

  void Start(base::TimeDelta timeout) {
    // A page stopped at a dialog won't load further; its state says why.
    if (!web_contents()->IsLoading() || IsHeldByDialog(*web_contents())) {
      FinishLoaded();
      return;
    }
    dialogs_ = WatchDialogs(*web_contents(),
                            base::BindRepeating(&LoadWait::OnDialog,
                                                weak_factory_.GetWeakPtr()));
    if (timeout.is_zero()) {
      FinishError(TabStatus::TimedOut, "The tab is still loading");
      return;
    }
    timer_.Start(FROM_HERE, timeout,
                 base::BindOnce(&LoadWait::FinishError, base::Unretained(this),
                                TabStatus::TimedOut,
                                "Timed out waiting for the tab to finish loading"));
  }

  void DidStopLoading() override { FinishLoaded(); }

  void WebContentsDestroyed() override {
    FinishError(TabStatus::Stale, "The tab closed while waiting");
  }

 private:
  // The dialog is still opening, so answer once it is.
  void OnDialog() {
    base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE,
        base::BindOnce(&LoadWait::FinishLoaded, weak_factory_.GetWeakPtr()));
  }

  void FinishLoaded() {
    if (finished_) {
      return;
    }
    finished_ = true;
    timer_.Stop();
    content::WebContents* page = web_contents();
    Observe(nullptr);
    if (std::string refusal = PageRefusal(*page); !refusal.empty()) {
      Answer(*reply_, TabStatus::Denied, refusal);
    } else {
      AnswerWith(*reply_, item_, *page);
    }
    base::SingleThreadTaskRunner::GetCurrentDefault()->DeleteSoon(FROM_HERE,
                                                                  this);
  }

  void FinishError(TabStatus status, std::string reason) {
    if (finished_) {
      return;
    }
    finished_ = true;
    timer_.Stop();
    Observe(nullptr);
    Answer(*reply_, status, reason);
    base::SingleThreadTaskRunner::GetCurrentDefault()->DeleteSoon(FROM_HERE,
                                                                  this);
  }

  const uint64_t item_;
  rust::Box<foundation::ControlReply> reply_;
  base::OneShotTimer timer_;
  base::CallbackListSubscription dialogs_;
  bool finished_ = false;
  base::WeakPtrFactory<LoadWait> weak_factory_{this};
};

constexpr char kEvalDisabledReason[] =
    "JavaScript evaluation is disabled. Enable it in Settings > Advanced > "
    "Agent Control, or launch myArc with --myarc-allow-control-eval.";

// Wraps an expression or statement body in an IIFE that catches exceptions and
// returns a bounded JSON-safe {ok, value_json} or {ok: false, error} object.
// Compiles directly inside ExecuteJavaScriptInIsolatedWorld without runtime
// eval(), so strict page CSP (no 'unsafe-eval') does not block it.
std::string WrapEvalScript(std::string_view script,
                           size_t max_bytes,
                           bool as_statements) {
  const std::string limit = base::NumberToString(max_bytes);
  const std::string body =
      as_statements ? base::StrCat({"(() => {\n", script, "\n})()"})
                    : base::StrCat({"(\n", script, "\n)"});
  return base::StrCat({
      "(() => {\n"
      "  try {\n"
      "    const __v = ",
      body,
      ";\n"
      "    let __j;\n"
      "    if (__v === undefined) {\n"
      "      __j = 'null';\n"
      "    } else {\n"
      "      __j = JSON.stringify(__v);\n"
      "      if (__j === undefined) {\n"
      "        __j = 'null';\n"
      "      }\n"
      "    }\n"
      "    if (__j.length > ",
      limit,
      ") {\n"
      "      return {ok: false, too_large: true};\n"
      "    }\n"
      "    return {ok: true, value_json: __j};\n"
      "  } catch (__e) {\n"
      "    let __m = 'Script threw an error';\n"
      "    try {\n"
      "      __m = __e && typeof __e === 'object' && 'message' in __e\n"
      "        ? String(__e.name || 'Error') + ': ' + String(__e.message)\n"
      "        : String(__e);\n"
      "    } catch (_) {}\n"
      "    return {ok: false, error: __m.slice(0, 4096)};\n"
      "  }\n"
      "})()",
  });
}

// Evaluates JavaScript in the primary main frame's isolated world, bounded by
// timeout and return payload size. Owns itself and deletes itself after
// answering.
class EvalRunner final : public content::WebContentsObserver {
 public:
  EvalRunner(content::WebContents& page,
             uint64_t item,
             std::string script,
             rust::Box<foundation::ControlReply> reply)
      : content::WebContentsObserver(&page),
        item_(item),
        script_(std::move(script)),
        max_result_bytes_(foundation::control_eval_max_result_bytes()),
        reply_(std::move(reply)) {}

  void Start(base::TimeDelta timeout) {
    awake_ = web_contents()->IncrementCapturerCount(
        gfx::Size(), /*stay_hidden=*/false, /*stay_awake=*/true,
        /*is_activity=*/true);
    timer_.Start(FROM_HERE, timeout,
                 base::BindOnce(&EvalRunner::FinishError,
                                base::Unretained(this), TabStatus::TimedOut,
                                "JavaScript evaluation timed out"));
    dialogs_ = WatchDialogs(
        *web_contents(),
        base::BindRepeating(&EvalRunner::FinishError, base::Unretained(this),
                            TabStatus::NotCommitted,
                            "A dialog stopped the script, so its result is "
                            "lost; answer it with page.dialog first"));
    RunAttempt(/*as_statements=*/false);
  }

  void PrimaryMainFrameRenderProcessGone(
      base::TerminationStatus status) override {
    (void)status;
    FinishError(TabStatus::Invalid, "The page crashed during evaluation");
  }

  void WebContentsDestroyed() override {
    FinishError(TabStatus::Stale, "The tab closed during evaluation");
  }

 private:
  void RunAttempt(bool as_statements) {
    if (finished_) {
      return;
    }
    content::WebContents* page = web_contents();
    if (!page) {
      FinishError(TabStatus::Stale, "The tab closed during evaluation");
      return;
    }
    if (std::string refusal = PageRefusal(*page); !refusal.empty()) {
      FinishError(TabStatus::Denied, std::move(refusal));
      return;
    }
    content::RenderFrameHost* frame = page->GetPrimaryMainFrame();
    if (!frame || !frame->IsRenderFrameLive() || !frame->IsActive()) {
      FinishError(TabStatus::Invalid,
                  "The tab's main frame is not ready; retry once it loads");
      return;
    }
    if (std::string refusal = Refusal(frame->GetLastCommittedURL());
        !refusal.empty()) {
      FinishError(TabStatus::Denied, std::move(refusal));
      return;
    }
    const std::string wrapped =
        WrapEvalScript(script_, max_result_bytes_, as_statements);
    frame->ExecuteJavaScriptInIsolatedWorld(
        base::UTF8ToUTF16(wrapped),
        base::BindOnce(&EvalRunner::OnResult, weak_factory_.GetWeakPtr(),
                       as_statements),
        ISOLATED_WORLD_ID_CHROME_INTERNAL);
  }

  void OnResult(bool as_statements, base::Value result) {
    if (finished_) {
      return;
    }
    content::WebContents* page = web_contents();
    if (!page) {
      FinishError(TabStatus::Stale, "The tab closed during evaluation");
      return;
    }
    if (std::string refusal = PageRefusal(*page); !refusal.empty()) {
      FinishError(TabStatus::Denied, std::move(refusal));
      return;
    }
    if (!result.is_dict()) {
      if (!as_statements) {
        RunAttempt(/*as_statements=*/true);
        return;
      }
      FinishDone(/*ok=*/false, {}, "SyntaxError: script could not be parsed");
      return;
    }
    const base::DictValue& dict = result.GetDict();
    const bool ok = dict.FindBool("ok").value_or(false);
    if (!ok) {
      if (dict.FindBool("too_large").value_or(false)) {
        FinishError(TabStatus::Invalid,
                    base::StrCat({"Evaluation result exceeds ",
                                  base::NumberToString(max_result_bytes_),
                                  " bytes"}));
        return;
      }
      const std::string* err = dict.FindString("error");
      FinishDone(/*ok=*/false, {}, err ? *err : "Script threw an error");
      return;
    }
    const std::string* value_json = dict.FindString("value_json");
    std::string encoded = value_json ? *value_json : "null";
    if (encoded.size() > max_result_bytes_) {
      FinishError(TabStatus::Invalid,
                  base::StrCat({"Evaluation result exceeds ",
                                base::NumberToString(max_result_bytes_),
                                " bytes"}));
      return;
    }
    FinishDone(/*ok=*/true, std::move(encoded), {});
  }

  void FinishDone(bool ok, std::string value_json, std::string error) {
    if (finished_) {
      return;
    }
    finished_ = true;
    timer_.Stop();
    content::WebContents* page = web_contents();
    std::string url;
    std::string title;
    if (page) {
      GURL committed = page->GetLastCommittedURL();
      if (committed.is_empty()) {
        committed = page->GetVisibleURL();
      }
      url = committed.possibly_invalid_spec();
      title = base::UTF16ToUTF8(page->GetTitle());
    }
    Observe(nullptr);
    awake_.RunAndReset();
    foundation::EvalRecord record;
    record.item = item_;
    record.url = std::move(url);
    record.title = std::move(title);
    record.ok = ok;
    record.value_json = std::move(value_json);
    record.error = std::move(error);
    foundation::answer_eval_request(*reply_, TabStatus::Done, "",
                                    std::move(record));
    base::SingleThreadTaskRunner::GetCurrentDefault()->DeleteSoon(FROM_HERE,
                                                                  this);
  }

  void FinishError(TabStatus status, std::string reason) {
    if (finished_) {
      return;
    }
    finished_ = true;
    timer_.Stop();
    Observe(nullptr);
    awake_.RunAndReset();
    foundation::EvalRecord empty;
    empty.item = item_;
    foundation::answer_eval_request(*reply_, status, reason, std::move(empty));
    base::SingleThreadTaskRunner::GetCurrentDefault()->DeleteSoon(FROM_HERE,
                                                                  this);
  }

  const uint64_t item_;
  const std::string script_;
  const size_t max_result_bytes_;
  rust::Box<foundation::ControlReply> reply_;
  base::ScopedClosureRunner awake_;
  base::OneShotTimer timer_;
  base::CallbackListSubscription dialogs_;
  bool finished_ = false;
  base::WeakPtrFactory<EvalRunner> weak_factory_{this};
};

constexpr size_t kMaxDiagnosticEntries = 200;
constexpr size_t kMaxConsoleTextBytes = 2048;
// A full buffer of plain text at these limits stays under the 1 MiB control
// frame. Text that JSON escapes can still exceed it; the answer checks that.
constexpr size_t kMaxDiagnosticUrlBytes = 2048;
constexpr size_t kMaxNetworkMethodBytes = 16;

GURL PageUrl(content::WebContents& page) {
  GURL url = page.GetLastCommittedURL();
  return url.is_empty() ? page.GetVisibleURL() : url;
}

std::string TruncateUtf8(std::string text, size_t max_bytes) {
  if (text.size() <= max_bytes) {
    return text;
  }
  size_t end = max_bytes;
  while (end > 0 && (static_cast<unsigned char>(text[end]) & 0xC0) == 0x80) {
    --end;
  }
  // A copy, because resize() would keep the original's allocation alive in the
  // buffers that hold the result.
  return std::string(text, 0, end);
}

// Converts only as much of `text` as can survive the cut, since a page can log
// a message of any size.
std::string BoundedUtf8(std::u16string_view text, size_t max_bytes) {
  return TruncateUtf8(base::UTF16ToUTF8(text.substr(0, max_bytes)), max_bytes);
}

std::string SanitizeNetworkUrl(const GURL& url) {
  if (!url.is_valid()) {
    return {};
  }
  GURL::Replacements replacements;
  replacements.ClearUsername();
  replacements.ClearPassword();
  replacements.ClearRef();
  if (!net::IsLocalhost(url)) {
    replacements.ClearQuery();
  }
  return url.ReplaceComponents(replacements).spec();
}

std::string ConsoleLevelName(blink::mojom::ConsoleMessageLevel level) {
  switch (level) {
    case blink::mojom::ConsoleMessageLevel::kError:
      return "error";
    case blink::mojom::ConsoleMessageLevel::kWarning:
      return "warn";
    case blink::mojom::ConsoleMessageLevel::kInfo:
      return "info";
    case blink::mojom::ConsoleMessageLevel::kVerbose:
      return "debug";
  }
  return "info";
}

bool MatchesConsoleLevel(std::string_view entry_level,
                         std::string_view filter) {
  if (filter == "error") {
    return entry_level == "error";
  }
  if (filter == "warn") {
    return entry_level == "error" || entry_level == "warn";
  }
  return true;
}

std::string ResourceTypeName(network::mojom::RequestDestination destination) {
  using Dest = network::mojom::RequestDestination;
  switch (destination) {
    case Dest::kDocument:
    case Dest::kIframe:
    case Dest::kFrame:
    case Dest::kFencedframe:
      return "document";
    case Dest::kScript:
    case Dest::kWorker:
    case Dest::kSharedWorker:
    case Dest::kServiceWorker:
      return "script";
    case Dest::kStyle:
      return "stylesheet";
    case Dest::kImage:
      return "image";
    case Dest::kFont:
      return "font";
    case Dest::kAudio:
    case Dest::kVideo:
    case Dest::kTrack:
      return "media";
    case Dest::kEmpty:
      return "fetch";
    default:
      return "other";
  }
}

uint64_t NowEpochMs() {
  const int64_t ms =
      base::Time::Now().InMillisecondsSinceUnixEpoch();
  return ms > 0 ? static_cast<uint64_t>(ms) : 0;
}

// Bounded per-tab ring buffers for page.console and page.network. Attached to
// Agent Profile tabs and user-shared tabs only; never records headers or bodies.
class ControlPageObserver final
    : public content::WebContentsObserver,
      public content::WebContentsUserData<ControlPageObserver>,
      public content::DevToolsAgentHostClient {
 public:
  struct ConsoleItem {
    uint64_t origin_epoch = 0;
    std::string level;
    std::string text;
    std::string source;
    uint32_t line = 0;
    uint64_t timestamp_ms = 0;
  };

  struct NetworkItem {
    std::string method;
    std::string url;
    int32_t status = 0;
    int32_t net_error = 0;
    std::string error_text;
    std::string resource_type;
    uint64_t duration_ms = 0;
    uint64_t timestamp_ms = 0;
  };

  ~ControlPageObserver() override {
    CancelPendingViewport("The tab closed before viewport emulation finished");
    DetachDevTools();
  }

  void ApplyViewport(uint64_t item_id,
                     bool reset,
                     uint32_t width,
                     uint32_t height,
                     double scale,
                     bool mobile,
                     rust::Box<foundation::ControlReply> reply) {
    CancelPendingViewport("Superseded by a newer page.viewport request");
    content::WebContents* page = web_contents();
    if (!page) {
      foundation::ViewportRecord empty{};
      empty.item = item_id;
      foundation::answer_viewport_request(
          *reply, TabStatus::Stale, "The tab closed", std::move(empty));
      return;
    }

    foundation::ViewportRecord record{};
    record.item = item_id;
    record.url = PageUrl(*page).spec();
    record.title = base::UTF16ToUTF8(page->GetTitle());
    record.reset = reset;
    record.width = reset ? 0 : width;
    record.height = reset ? 0 : height;
    record.scale = reset ? 0.0 : scale;
    record.mobile = reset ? false : mobile;

    if (reset && !agent_host_) {
      foundation::answer_viewport_request(*reply, TabStatus::Done, "",
                                          std::move(record));
      return;
    }

    if (!agent_host_) {
      agent_host_ = content::DevToolsAgentHost::GetOrCreateFor(page);
      if (!agent_host_ || !agent_host_->AttachClient(this)) {
        agent_host_.reset();
        foundation::answer_viewport_request(
            *reply, TabStatus::Invalid,
            "Could not attach viewport emulator to this tab",
            std::move(record));
        return;
      }
    }

    const int request_id = ++next_devtools_id_;
    base::DictValue msg;
    msg.Set("id", request_id);
    if (reset) {
      msg.Set("method", "Emulation.clearDeviceMetricsOverride");
      msg.Set("params", base::DictValue());
    } else {
      msg.Set("method", "Emulation.setDeviceMetricsOverride");
      base::DictValue params;
      params.Set("width", static_cast<int>(width));
      params.Set("height", static_cast<int>(height));
      params.Set("deviceScaleFactor", scale);
      params.Set("mobile", mobile);
      msg.Set("params", std::move(params));
    }
    std::string payload;
    base::JSONWriter::Write(msg, &payload);

    pending_viewport_id_ = request_id;
    pending_viewport_reset_ = reset;
    pending_viewport_record_ = std::move(record);
    pending_viewport_reply_ = std::move(reply);
    viewport_timer_.Start(
        FROM_HERE, base::Seconds(5),
        base::BindOnce(&ControlPageObserver::OnViewportTimeout,
                       base::Unretained(this)));
    agent_host_->DispatchProtocolMessage(
        this, base::as_byte_span(payload));
  }

  void DispatchProtocolMessage(content::DevToolsAgentHost* agent_host,
                               base::span<const uint8_t> message) override {
    if (!pending_viewport_reply_.has_value()) {
      return;
    }
    std::string_view text(reinterpret_cast<const char*>(message.data()),
                          message.size());
    std::optional<base::DictValue> parsed =
        base::JSONReader::ReadDict(text, base::JSON_PARSE_RFC);
    if (!parsed) {
      return;
    }
    std::optional<int> id = parsed->FindInt("id");
    if (!id || *id != pending_viewport_id_) {
      return;
    }
    viewport_timer_.Stop();
    auto reply = std::move(*pending_viewport_reply_);
    pending_viewport_reply_.reset();
    pending_viewport_id_ = 0;
    auto record = std::move(pending_viewport_record_);
    const bool detach_after = pending_viewport_reset_;
    pending_viewport_reset_ = false;
    if (detach_after) {
      DetachDevTools();
    }
    if (const base::DictValue* err = parsed->FindDict("error")) {
      const std::string* msg = err->FindString("message");
      foundation::answer_viewport_request(
          *reply, TabStatus::Invalid,
          msg ? *msg : "Viewport emulation failed", std::move(record));
      return;
    }
    foundation::answer_viewport_request(*reply, TabStatus::Done, "",
                                        std::move(record));
  }

  void AgentHostClosed(content::DevToolsAgentHost* agent_host) override {
    agent_host_.reset();
    CancelPendingViewport("The tab closed during viewport emulation");
  }

  void OnDidAddMessageToConsole(
      content::RenderFrameHost* source_frame,
      blink::mojom::ConsoleMessageLevel log_level,
      const std::u16string& message,
      int32_t line_no,
      const std::u16string& source_id,
      const std::optional<std::u16string>& untrusted_stack_trace) override {
    if (console_.size() >= kMaxDiagnosticEntries) {
      console_.pop_front();
      ++console_dropped_;
    }
    ConsoleItem item;
    item.origin_epoch = origin_epoch_;
    item.level = ConsoleLevelName(log_level);
    item.text = BoundedUtf8(message, kMaxConsoleTextBytes);
    item.source = BoundedUtf8(source_id, kMaxDiagnosticUrlBytes);
    item.line = line_no > 0 ? static_cast<uint32_t>(line_no) : 0;
    item.timestamp_ms = NowEpochMs();
    console_.push_back(std::move(item));
  }

  void ResourceLoadComplete(
      content::RenderFrameHost* render_frame_host,
      const content::GlobalRequestID& request_id,
      const GURL& original_url,
      const blink::mojom::ResourceLoadInfo& info) override {
    const GURL& target_url =
        info.final_url.is_valid() ? info.final_url : original_url;
    if (!target_url.SchemeIsHTTPOrHTTPS()) {
      return;
    }
    NetworkItem item;
    item.method = info.method.empty()
                      ? "GET"
                      : info.method.substr(0, kMaxNetworkMethodBytes);
    item.url =
        TruncateUtf8(SanitizeNetworkUrl(target_url), kMaxDiagnosticUrlBytes);
    item.status = info.http_status_code;
    item.net_error = info.net_error;
    item.error_text =
        info.net_error != net::OK ? net::ErrorToShortString(info.net_error) : "";
    item.resource_type = ResourceTypeName(info.request_destination);
    if (!info.load_timing_info.request_start.is_null() &&
        !info.load_timing_info.receive_headers_end.is_null() &&
        info.load_timing_info.receive_headers_end >=
            info.load_timing_info.request_start) {
      item.duration_ms = static_cast<uint64_t>(
          (info.load_timing_info.receive_headers_end -
           info.load_timing_info.request_start)
              .InMilliseconds());
    }
    item.timestamp_ms = NowEpochMs();
    PushNetwork(std::move(item));
  }

  void DidFinishNavigation(
      content::NavigationHandle* navigation_handle) override {
    if (!navigation_handle || !navigation_handle->IsInPrimaryMainFrame() ||
        navigation_handle->IsSameDocument()) {
      return;
    }
    const GURL& url = navigation_handle->GetURL();
    if (navigation_handle->HasCommitted() && url.is_valid()) {
      const url::Origin next_origin = url::Origin::Create(url);
      if (has_origin_ && !last_origin_.IsSameOriginWith(next_origin)) {
        ++origin_epoch_;
      }
      last_origin_ = next_origin;
      has_origin_ = true;
    }
    if (!url.SchemeIsHTTPOrHTTPS()) {
      return;
    }
    const net::Error err = navigation_handle->GetNetErrorCode();
    if (!navigation_handle->HasCommitted() && err == net::OK) {
      return;
    }
    NetworkItem item;
    item.method = navigation_handle->IsPost() ? "POST" : "GET";
    item.url = TruncateUtf8(SanitizeNetworkUrl(url), kMaxDiagnosticUrlBytes);
    item.status = navigation_handle->GetResponseHeaders()
                      ? navigation_handle->GetResponseHeaders()->response_code()
                      : 0;
    item.net_error = err;
    item.error_text = err != net::OK ? net::ErrorToShortString(err) : "";
    item.resource_type = "document";
    const base::TimeDelta elapsed =
        base::TimeTicks::Now() - navigation_handle->NavigationStart();
    if (elapsed.is_positive()) {
      item.duration_ms = static_cast<uint64_t>(elapsed.InMilliseconds());
    }
    item.timestamp_ms = NowEpochMs();
    PushNetwork(std::move(item));
  }

  // Reading leaves the buffer as it is, even when `clear` was asked for: call
  // ClearConsole or ClearNetwork once the answer is known to fit its frame.
  foundation::ConsoleRecord ReadConsole(uint64_t item_id,
                                        content::WebContents& page,
                                        std::string_view level_filter,
                                        size_t limit,
                                        bool clear,
                                        bool keep) {
    foundation::ConsoleRecord record;
    record.item = item_id;
    record.url = PageUrl(page).spec();
    record.title = base::UTF16ToUTF8(page.GetTitle());
    record.dropped = console_dropped_;
    record.cleared = clear;

    std::vector<const ConsoleItem*> matched;
    matched.reserve(console_.size());
    for (const auto& entry : console_) {
      if (!keep && entry.origin_epoch != origin_epoch_) {
        continue;
      }
      if (!MatchesConsoleLevel(entry.level, level_filter)) {
        continue;
      }
      matched.push_back(&entry);
    }
    const size_t start =
        limit > 0 && matched.size() > limit ? matched.size() - limit : 0;
    for (size_t i = start; i < matched.size(); ++i) {
      const ConsoleItem* entry = matched[i];
      foundation::ConsoleEntryRecord out;
      out.level = entry->level;
      out.text = entry->text;
      out.source = entry->source;
      out.line = entry->line;
      out.timestamp_ms = entry->timestamp_ms;
      record.entries.push_back(std::move(out));
    }
    return record;
  }

  void ClearConsole() {
    console_.clear();
    console_dropped_ = 0;
  }

  foundation::NetworkRecord ReadNetwork(uint64_t item_id,
                                        content::WebContents& page,
                                        bool errors_only,
                                        size_t limit,
                                        bool clear) {
    foundation::NetworkRecord record;
    record.item = item_id;
    record.url = PageUrl(page).spec();
    record.title = base::UTF16ToUTF8(page.GetTitle());
    record.dropped = network_dropped_;
    record.cleared = clear;

    std::vector<const NetworkItem*> matched;
    matched.reserve(network_.size());
    for (const auto& entry : network_) {
      if (errors_only && entry.status < 400 && entry.net_error == net::OK) {
        continue;
      }
      matched.push_back(&entry);
    }
    const size_t start =
        limit > 0 && matched.size() > limit ? matched.size() - limit : 0;
    for (size_t i = start; i < matched.size(); ++i) {
      const NetworkItem* entry = matched[i];
      foundation::NetworkEntryRecord out;
      out.method = entry->method;
      out.url = entry->url;
      out.status = entry->status;
      out.net_error = entry->net_error;
      out.error_text = entry->error_text;
      out.resource_type = entry->resource_type;
      out.duration_ms = entry->duration_ms;
      out.timestamp_ms = entry->timestamp_ms;
      record.entries.push_back(std::move(out));
    }
    return record;
  }

  void ClearNetwork() {
    network_.clear();
    network_dropped_ = 0;
  }

 private:
  friend class content::WebContentsUserData<ControlPageObserver>;

  explicit ControlPageObserver(content::WebContents* contents)
      : content::WebContentsObserver(contents),
        content::WebContentsUserData<ControlPageObserver>(*contents) {
    const GURL url = PageUrl(*contents);
    if (url.is_valid()) {
      last_origin_ = url::Origin::Create(url);
      has_origin_ = true;
    }
  }

  void PushNetwork(NetworkItem item) {
    if (network_.size() >= kMaxDiagnosticEntries) {
      network_.pop_front();
      ++network_dropped_;
    }
    network_.push_back(std::move(item));
  }

  void DetachDevTools() {
    if (agent_host_) {
      agent_host_->DetachClient(this);
      agent_host_.reset();
    }
  }

  void CancelPendingViewport(std::string_view reason) {
    viewport_timer_.Stop();
    if (pending_viewport_reply_.has_value()) {
      auto reply = std::move(*pending_viewport_reply_);
      pending_viewport_reply_.reset();
      pending_viewport_id_ = 0;
      pending_viewport_reset_ = false;
      foundation::answer_viewport_request(
          *reply, TabStatus::Invalid,
          rust::Str(reason.data(), reason.size()),
          std::move(pending_viewport_record_));
    }
  }

  void OnViewportTimeout() {
    CancelPendingViewport("Timed out applying viewport override");
  }

  std::deque<ConsoleItem> console_;
  uint64_t console_dropped_ = 0;
  std::deque<NetworkItem> network_;
  uint64_t network_dropped_ = 0;
  url::Origin last_origin_;
  bool has_origin_ = false;
  uint64_t origin_epoch_ = 0;
  scoped_refptr<content::DevToolsAgentHost> agent_host_;
  int next_devtools_id_ = 0;
  int pending_viewport_id_ = 0;
  bool pending_viewport_reset_ = false;
  foundation::ViewportRecord pending_viewport_record_{};
  std::optional<rust::Box<foundation::ControlReply>> pending_viewport_reply_;
  base::OneShotTimer viewport_timer_;

  WEB_CONTENTS_USER_DATA_KEY_DECL();
};

WEB_CONTENTS_USER_DATA_KEY_IMPL(ControlPageObserver);

}  // namespace

void EnsureControlPageObserver(content::WebContents& page) {
  DCHECK_CURRENTLY_ON(content::BrowserThread::UI);
  ControlPageObserver::CreateForWebContents(&page);
  DialogWatch::CreateForWebContents(&page);
  DialogWatch::FromWebContents(&page)->Attach();
}

void RemoveControlPageObserver(content::WebContents& page) {
  DCHECK_CURRENTLY_ON(content::BrowserThread::UI);
  page.RemoveUserData(ControlPageObserver::UserDataKey());
  if (auto* manager = DialogManager::FromWebContents(&page)) {
    manager->SetAutomationClient(nullptr);
  }
  page.RemoveUserData(DialogWatch::UserDataKey());
}

void RunTabAction(BrowserWorkspaceAdapter& target,
                  rust::Box<foundation::ControlReply> reply,
                  const foundation::ControlPlan& plan) {
  DCHECK_CURRENTLY_ON(content::BrowserThread::UI);
  if (plan.shared) {
    switch (plan.action) {
      case TabActionKind::Snapshot:
      case TabActionKind::Text:
      case TabActionKind::Screenshot:
      case TabActionKind::Wait:
      case TabActionKind::Act:
      case TabActionKind::Batch:
      case TabActionKind::Eval:
      case TabActionKind::Console:
      case TabActionKind::Network:
      case TabActionKind::Viewport:
      case TabActionKind::Dialog:
      // Only after the page crashed; checked below once the page is found.
      case TabActionKind::Reload:
        break;
      default:
        foundation::refuse_control_request(
            *reply, "Shared tabs cannot be closed or modified by agents");
        return;
    }
  }
  if (plan.action == TabActionKind::Eval) {
    PrefService* local_state =
        g_browser_process ? g_browser_process->local_state() : nullptr;
    if (!IsControlEvalEnabled(local_state)) {
      foundation::EvalRecord empty;
      empty.item = plan.item;
      foundation::answer_eval_request(*reply, TabStatus::Denied,
                                      kEvalDisabledReason, std::move(empty));
      return;
    }
  }
  if (plan.action == TabActionKind::List) {
    rust::Vec<foundation::TabStateRecord> tabs;
    for (const uint64_t item : plan.items) {
      BrowserWorkspaceAdapter* owner = nullptr;
      if (auto* page = target.FindPage(item, &owner)) {
        tabs.push_back(StateOf(item, *page));
      }
    }
    for (const auto& shared : plan.shared_items) {
      BrowserWorkspaceAdapter* owner = nullptr;
      const std::string dir(shared.profile_dir);
      if (auto* page = BrowserWorkspaceAdapter::FindSharedPage(
              dir, shared.item, &owner)) {
        GURL url = page->GetLastCommittedURL();
        if (url.is_empty()) {
          url = page->GetVisibleURL();
        }
        if (!Refusal(url).empty()) {
          continue;
        }
        auto record = StateOf(shared.item, *page);
        record.shared = true;
        record.space = shared.space;
        record.profile_dir = shared.profile_dir;
        tabs.push_back(std::move(record));
      }
    }
    Answer(*reply, TabStatus::Done, {}, std::move(tabs));
    return;
  }
  if (plan.action == TabActionKind::Open) {
    const GURL url{std::string(plan.url)};
    if (const std::string refusal = Refusal(url); !refusal.empty()) {
      Answer(*reply, TabStatus::Denied, refusal);
      return;
    }
    const auto result = target.OpenWithoutSwitching(url, plan.space);
    BrowserWorkspaceAdapter* owner = nullptr;
    auto* page = result.ok ? target.FindPage(result.id, &owner) : nullptr;
    if (!page) {
      Answer(*reply, TabStatus::Denied,
             result.ok ? std::string("The tab closed as it opened")
                       : std::string(result.error));
      return;
    }
    // Navigate started the page's first navigation already.
    EnsureControlPageObserver(*page);
    (new CommitWait(*page, result.id, std::move(reply), /*any=*/true))->Arm(0);
    return;
  }

  BrowserWorkspaceAdapter* owner = nullptr;
  auto* page =
      plan.shared ? BrowserWorkspaceAdapter::FindSharedPage(
                        std::string(plan.profile_dir), plan.item, &owner)
                  : target.FindPage(plan.item, &owner);
  if (!page) {
    Answer(*reply, TabStatus::Stale,
           plan.shared
               ? "The shared tab is closed or no longer shared; run tabs.list "
                 "for current handles"
               : "The tab has no open page; open it again with tab.open");
    return;
  }
  auto& controller = page->GetController();
  switch (plan.action) {
    case TabActionKind::Back:
    case TabActionKind::Forward:
    case TabActionKind::Reload:
    case TabActionKind::Snapshot:
    case TabActionKind::Text:
    case TabActionKind::Screenshot:
    case TabActionKind::Wait:
    case TabActionKind::Act:
    case TabActionKind::Batch:
    case TabActionKind::Eval:
    case TabActionKind::Console:
    case TabActionKind::Network:
    case TabActionKind::Viewport:
    case TabActionKind::Dialog:
      if (const std::string refusal = PageRefusal(*page); !refusal.empty()) {
        foundation::refuse_control_request(
            *reply, rust::Str(refusal.data(), refusal.size()));
        return;
      }
      break;
    default:
      break;
  }
  // Keeps a background page's renderer awake for a while, so a burst of
  // commands doesn't hit throttled timers. `watched` says whether the user
  // has the window in front: a watched action types at human speed, an
  // unattended one fills and settles at once.
  TouchStayAwake(*page);
  EnsureControlPageObserver(*page);
  if (IsHeldByDialog(*page)) {
    // The renderer can't answer these until the dialog closes.
    switch (plan.action) {
      case TabActionKind::Snapshot:
        AnswerSnapshot(page->GetWeakPtr(), plan.item, std::move(reply), {});
        return;
      case TabActionKind::Text:
      case TabActionKind::Screenshot:
      case TabActionKind::Act:
      case TabActionKind::Batch:
      case TabActionKind::Eval:
      case TabActionKind::Viewport:
        foundation::refuse_for_dialog(*reply, StateOf(plan.item, *page));
        return;
      default:
        break;
    }
  }
  const bool watched =
      (plan.shared ? (owner && owner->WindowActive()) : target.WindowActive()) &&
      page->GetVisibility() == content::Visibility::VISIBLE;
  switch (plan.action) {
    case TabActionKind::Activate:
    case TabActionKind::Close: {
      if (!owner) {
        Answer(*reply, TabStatus::Invalid,
               "The tab is moving between windows; retry shortly");
        return;
      }
      if (plan.action == TabActionKind::Activate) {
        const auto result = owner->ActivateInItsSpace(plan.item);
        if (!result.ok) {
          Answer(*reply, TabStatus::Invalid, std::string(result.error));
          return;
        }
        AnswerWith(*reply, plan.item, *page);
        return;
      }
      // Report the tab as it was; closing may destroy it at once.
      rust::Vec<foundation::TabStateRecord> tabs;
      tabs.push_back(StateOf(plan.item, *page));
      const auto result = owner->CloseItem(plan.item);
      if (!result.ok) {
        Answer(*reply, TabStatus::Invalid, std::string(result.error));
        return;
      }
      Answer(*reply, TabStatus::Done, {}, std::move(tabs));
      return;
    }
    case TabActionKind::Back:
    case TabActionKind::Forward: {
      const bool back = plan.action == TabActionKind::Back;
      if (back ? !controller.CanGoBack() : !controller.CanGoForward()) {
        Answer(*reply, TabStatus::Invalid,
               back ? "The tab has no earlier page; check can_go_back"
                    : "The tab has no later page; check can_go_forward");
        return;
      }
      // The commit is checked again when it answers, in case the history
      // skips entries or changes before then.
      if (const std::string refusal =
              EntryRefusal(controller.GetEntryAtOffset(back ? -1 : 1));
          !refusal.empty()) {
        Answer(
            *reply, TabStatus::Denied,
            base::StrCat({"The ", back ? "earlier" : "later",
                          " page is one control can't use (", refusal, ")"}));
        return;
      }
      auto* wait = new CommitWait(*page, plan.item, std::move(reply), false);
      if (back) {
        controller.GoBack();
      } else {
        controller.GoForward();
      }
      wait->Arm(0);
      return;
    }
    case TabActionKind::Reload: {
      // A shared tab is the user's: an agent may only bring back a page that
      // crashed under it.
      if (plan.shared && !page->IsCrashed()) {
        Answer(*reply, TabStatus::Denied,
               "A shared tab can be reloaded only after its page crashed");
        return;
      }
      auto* wait = new CommitWait(*page, plan.item, std::move(reply), false);
      controller.Reload(content::ReloadType::NORMAL,
                        /*check_for_repost=*/true);
      wait->Arm(0);
      return;
    }
    case TabActionKind::Snapshot:
      if (page->IsCrashed()) {
        Answer(*reply, TabStatus::Invalid,
               base::StrCat({"The page crashed (", CrashDetail(*page),
                             "); reload it with tab.reload first"}));
        return;
      }
      TakeSnapshot(
          *page,
          base::Milliseconds(foundation::control_snapshot_timeout_ms()),
          base::BindOnce(&AnswerSnapshot, page->GetWeakPtr(), plan.item,
                         std::move(reply)));
      return;
    case TabActionKind::Text:
      if (page->IsCrashed()) {
        Answer(*reply, TabStatus::Invalid,
               base::StrCat({"The page crashed (", CrashDetail(*page),
                             "); reload it with tab.reload first"}));
        return;
      }
      TakeSnapshot(
          *page,
          base::Milliseconds(foundation::control_snapshot_timeout_ms()),
          base::BindOnce(&AnswerText, page->GetWeakPtr(), plan.item,
                         std::move(reply)));
      return;
    case TabActionKind::Screenshot:
      if (page->IsCrashed()) {
        Answer(*reply, TabStatus::Invalid,
               base::StrCat({"The page crashed (", CrashDetail(*page),
                             "); reload it with tab.reload first"}));
        return;
      }
      (new ScreenshotTaker(*page, plan.item, std::move(reply)))
          ->Start(
              base::Milliseconds(foundation::control_snapshot_timeout_ms()));
      return;
    case TabActionKind::Wait: {
      const uint64_t cap_ms =
          std::min(plan.timeout_ms, foundation::control_navigation_wait_ms());
      (new LoadWait(*page, plan.item, std::move(reply)))
          ->Start(base::Milliseconds(cap_ms));
      return;
    }
    case TabActionKind::Act: {
      foundation::ActionStart start =
          foundation::begin_page_action(*reply, DocumentOf(*page));
      if (!start.ok) {
        return;
      }
      (new ActionRun(*page, plan.item, std::move(reply), std::move(start),
                     watched))
          ->Start();
      return;
    }
    case TabActionKind::Batch: {
      (new BatchRun(*page, plan.item, std::move(reply), plan.quiet, watched))
          ->Start();
      return;
    }
    case TabActionKind::Eval: {
      if (page->IsCrashed()) {
        foundation::EvalRecord empty;
        empty.item = plan.item;
        foundation::answer_eval_request(
            *reply, TabStatus::Invalid,
            base::StrCat({"The page crashed (", CrashDetail(*page),
                          "); reload it with tab.reload first"}),
            std::move(empty));
        return;
      }
      (new EvalRunner(*page, plan.item, std::string(plan.script),
                      std::move(reply)))
          ->Start(base::Milliseconds(foundation::control_eval_timeout_ms()));
      return;
    }
    case TabActionKind::Console: {
      auto* observer = ControlPageObserver::FromWebContents(page);
      foundation::ConsoleRecord record =
          observer
              ? observer->ReadConsole(
                    plan.item, *page,
                    std::string_view(plan.console_level.data(),
                                     plan.console_level.size()),
                    plan.diagnostic_limit, plan.diagnostic_clear,
                    plan.console_keep)
              : foundation::ConsoleRecord{};
      if (!observer) {
        record.item = plan.item;
        record.url = PageUrl(*page).spec();
        record.title = base::UTF16ToUTF8(page->GetTitle());
        record.cleared = plan.diagnostic_clear;
      }
      const bool sent = foundation::answer_console_request(
          *reply, TabStatus::Done, "", std::move(record));
      if (sent && observer && plan.diagnostic_clear) {
        observer->ClearConsole();
      }
      return;
    }
    case TabActionKind::Network: {
      auto* observer = ControlPageObserver::FromWebContents(page);
      foundation::NetworkRecord record =
          observer ? observer->ReadNetwork(
                         plan.item, *page, plan.network_errors_only,
                         plan.diagnostic_limit, plan.diagnostic_clear)
                   : foundation::NetworkRecord{};
      if (!observer) {
        record.item = plan.item;
        record.url = PageUrl(*page).spec();
        record.title = base::UTF16ToUTF8(page->GetTitle());
        record.cleared = plan.diagnostic_clear;
      }
      const bool sent = foundation::answer_network_request(
          *reply, TabStatus::Done, "", std::move(record));
      if (sent && observer && plan.diagnostic_clear) {
        observer->ClearNetwork();
      }
      return;
    }
    case TabActionKind::Dialog: {
      const auto dialog = OpenDialogOf(*page);
      if (!dialog) {
        Answer(*reply, TabStatus::Invalid,
               "The page has no open dialog; take page.snapshot");
        return;
      }
      if (plan.dialog_has_text &&
          dialog->type != content::JAVASCRIPT_DIALOG_TYPE_PROMPT) {
        Answer(*reply, TabStatus::Invalid,
               base::StrCat({"Only a prompt takes text, and the open dialog is "
                             "of type ",
                             DialogName(dialog->type)}));
        return;
      }
      // Report the dialog that was answered; the page may open another.
      rust::Vec<foundation::TabStateRecord> tabs;
      tabs.push_back(StateOf(plan.item, *page));
      const std::u16string text =
          base::UTF8ToUTF16(std::string(plan.dialog_text));
      DialogManager::FromWebContents(page)->HandleJavaScriptDialog(
          page, plan.dialog_accept, plan.dialog_has_text ? &text : nullptr);
      Answer(*reply, TabStatus::Done, {}, std::move(tabs));
      return;
    }
    case TabActionKind::Viewport: {
      auto* observer = ControlPageObserver::FromWebContents(page);
      if (!observer) {
        foundation::ViewportRecord empty{};
        empty.item = plan.item;
        foundation::answer_viewport_request(
            *reply, TabStatus::Invalid,
            "Could not attach viewport observer to this tab",
            std::move(empty));
        return;
      }
      observer->ApplyViewport(plan.item, plan.viewport_reset,
                              plan.viewport_width, plan.viewport_height,
                              plan.viewport_scale, plan.viewport_mobile,
                              std::move(reply));
      return;
    }
    case TabActionKind::Navigate: {
      const GURL url{std::string(plan.url)};
      if (const std::string refusal = Refusal(url); !refusal.empty()) {
        Answer(*reply, TabStatus::Denied, refusal);
        return;
      }
      auto* wait = new CommitWait(*page, plan.item, std::move(reply), false);
      content::NavigationController::LoadURLParams params(url);
      params.transition_type = ui::PAGE_TRANSITION_TYPED;
      const auto handle = controller.LoadURLWithParams(params);
      if (!handle) {
        wait->Finish(TabStatus::NotCommitted,
                     "The navigation did not start; check the tab state");
        return;
      }
      wait->Arm(handle->GetNavigationId());
      return;
    }
    default:
      Answer(*reply, TabStatus::Invalid, "Unknown tab action");
      return;
  }
}

}  // namespace myarc
