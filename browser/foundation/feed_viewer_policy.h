#ifndef MYARC_FEED_VIEWER_POLICY_H_
#define MYARC_FEED_VIEWER_POLICY_H_

namespace myarc {

// Keep scripts and self-navigation, but isolate the command token from the
// site.
inline constexpr char kFeedViewerCsp[] =
    "sandbox allow-scripts allow-popups allow-popups-to-escape-sandbox; "
    "default-src 'none'; style-src 'unsafe-inline'; script-src "
    "'unsafe-inline'; "
    "img-src https: http: data:; base-uri 'none'; form-action 'none';";

} // namespace myarc

#endif // MYARC_FEED_VIEWER_POLICY_H_
