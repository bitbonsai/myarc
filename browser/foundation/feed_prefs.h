#ifndef MYARC_FEED_PREFS_H_
#define MYARC_FEED_PREFS_H_

namespace user_prefs {
class PrefRegistrySyncable;
}  // namespace user_prefs

namespace myarc {

// Per-Profile pref behind the feed page's More menu item "Refuse cookie
// banners". On by default. On, a post opened from a feed clicks Reject on the
// consent manager's banner. Normal tabs never get the helper.
inline constexpr char kRefuseCookieBannersPref[] =
    "myarc.feeds.refuse_cookie_banners";

void RegisterFeedProfilePrefs(user_prefs::PrefRegistrySyncable& registry);

}  // namespace myarc

#endif  // MYARC_FEED_PREFS_H_
