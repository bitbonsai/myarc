#ifndef MYARC_FEED_POPOVER_H_
#define MYARC_FEED_POPOVER_H_

#include "base/callback_list.h"
#include "base/functional/callback_forward.h"
#include "ui/base/models/image_model.h"

class Profile;

namespace content {
class WebContents;
}  // namespace content

namespace views {
class View;
}  // namespace views

namespace myarc {

// Opens (or closes if already open) the RSS feeds popover anchored to `anchor`
// for the feeds discovered on `web_contents`.
void ShowFeedPopover(views::View* anchor, content::WebContents* web_contents);

// The location bar's RSS button on a page whose feed is a subscription: the
// accent blue RSS glyph at `size`, with a dot on its top right corner while
// that subscription has unread items.
ui::ImageModel SubscribedFeedIcon(int size, bool unread);

// Runs `callback` whenever an unread count of `profile`'s subscriptions
// changes.
base::CallbackListSubscription ObserveFeedUnread(
    Profile& profile,
    base::RepeatingClosure callback);

}  // namespace myarc

#endif  // MYARC_FEED_POPOVER_H_
