#ifndef MYARC_CONTROL_TABS_H_
#define MYARC_CONTROL_TABS_H_

#include "myarc/workspace_service.h"

namespace content {
class WebContents;
}  // namespace content

namespace myarc {

class BrowserWorkspaceAdapter;

// UI thread. Attaches (if absent) the bounded per-tab console & network
// observer used by page.console and page.network, and has the tab hold its
// JavaScript dialogs for page.dialog while control is on.
void EnsureControlPageObserver(content::WebContents& page);

// UI thread. Detaches the console & network observer from `page` (for example
// when a user revokes Share with Agent on a tab), and dismisses a dialog held
// for the agent that the user can't see.
void RemoveControlPageObserver(content::WebContents& page);

// UI thread. Runs a browser control tab command that the core has checked
// against the agent Space, with `target` as the window the request runs in.
// List, activate and close answer `reply` at once. Open, navigate, back,
// forward and reload answer once the tab's navigation commits, or with
// outcome_unknown and the latest state when it ends without committing or
// the wait runs out. Snapshot answers once the page's accessibility
// snapshot arrives, or with timeout. Act runs page.click, page.fill,
// page.select or page.press on the element the latest snapshot showed and
// answers with the snapshot after the page settles, or with the tab's state
// alone when the action is quiet or a dialog stopped the page. Dialog accepts
// or dismisses that dialog. Batch runs a page.batch's actions one at a
// time against one snapshot and answers once. Waiting never blocks the UI
// thread.
void RunTabAction(BrowserWorkspaceAdapter& target,
                  rust::Box<foundation::ControlReply> reply,
                  const foundation::ControlPlan& plan);

}  // namespace myarc

#endif  // MYARC_CONTROL_TABS_H_
