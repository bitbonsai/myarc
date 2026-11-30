#ifndef MYARC_FEED_COOKIE_REFUSER_H_
#define MYARC_FEED_COOKIE_REFUSER_H_

namespace content {
class WebContents;
}  // namespace content

namespace myarc {

// Makes `web_contents`, the pane a post from a feed opens in, click Reject on
// the cookie banner of each page it loads, while the Profile's "Refuse cookie
// banners" pref is on. Does nothing if already attached. Normal tabs never
// get it.
void AttachFeedCookieRefuser(content::WebContents* web_contents);

}  // namespace myarc

#endif  // MYARC_FEED_COOKIE_REFUSER_H_
