#include "myarc/open_in_safari_mac.h"

#import <AppKit/AppKit.h>
#import <Foundation/Foundation.h>

#include "base/strings/sys_string_conversions.h"
#include "url/gurl.h"

namespace myarc {

bool IsAllowedSafariFallbackUrl(const GURL& url) {
  return url.is_valid() && url.SchemeIsHTTPOrHTTPS();
}

bool OpenUrlInSafari(const GURL& url) {
  if (!IsAllowedSafariFallbackUrl(url)) {
    return false;
  }
  NSString* spec = base::SysUTF8ToNSString(url.spec());
  if (!spec.length) {
    return false;
  }
  NSURL* ns_url = [NSURL URLWithString:spec];
  if (!ns_url) {
    return false;
  }
  NSString* scheme = ns_url.scheme.lowercaseString;
  if (![scheme isEqualToString:@"http"] &&
      ![scheme isEqualToString:@"https"]) {
    return false;
  }
  NSWorkspace* workspace = [NSWorkspace sharedWorkspace];
  NSURL* safari_url =
      [workspace URLForApplicationWithBundleIdentifier:@"com.apple.Safari"];
  if (!safari_url) {
    return false;
  }
  NSWorkspaceOpenConfiguration* config =
      [NSWorkspaceOpenConfiguration configuration];
  config.activates = YES;
  [workspace openURLs:@[ ns_url ]
      withApplicationAtURL:safari_url
             configuration:config
         completionHandler:nil];
  return true;
}

}  // namespace myarc
