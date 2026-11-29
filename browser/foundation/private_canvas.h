#ifndef MYARC_PRIVATE_CANVAS_H_
#define MYARC_PRIVATE_CANVAS_H_

namespace gfx {
struct VectorIcon;
}  // namespace gfx

namespace views {
class View;
}  // namespace views

namespace myarc {

// With `show`, a private window's empty page card shows an incognito glyph,
// a heading and a short note, centered over it; without, they go. They
// follow the card's bounds. The glyph is the RSS logo's glass tubes, drawn by
// the same WebGL renderer in a small transparent page; it only turns without
// Reduce Motion. The card must be a views::WebView, which supplies the
// Profile for that page. The glyph is not a vector icon, so `icon` is
// currently unused.
void UpdatePrivateCanvas(views::View& card,
                         bool show,
                         const gfx::VectorIcon& icon);

}  // namespace myarc

#endif  // MYARC_PRIVATE_CANVAS_H_
