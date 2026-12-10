#ifndef MYARC_OPEN_IN_SAFARI_MAC_H_
#define MYARC_OPEN_IN_SAFARI_MAC_H_

class GURL;

namespace myarc {

// Returns true iff `url` is valid and uses the http or https scheme.
bool IsAllowedSafariFallbackUrl(const GURL& url);

// Opens `url` in Safari (com.apple.Safari) via NSWorkspace after validating
// that both the GURL and NSURL schemes are http or https. Returns false if the
// URL is rejected or Safari cannot be located.
bool OpenUrlInSafari(const GURL& url);

}  // namespace myarc

#endif  // MYARC_OPEN_IN_SAFARI_MAC_H_
