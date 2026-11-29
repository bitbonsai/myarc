#ifndef MYARC_PRIVATE_CANVAS_H_
#define MYARC_PRIVATE_CANVAS_H_

namespace gfx {
struct VectorIcon;
}  // namespace gfx

namespace views {
class View;
}  // namespace views

namespace myarc {

// With `show`, a private window's empty page card shows an incognito glyph
// drawn as clear glass tubes, a heading and a short note, centered over it;
// without, they go. They follow the card's bounds and take no events. The
// glyph's ambient light only moves without Reduce Motion. The glyph is
// drawn here, so `icon` is currently unused.
void UpdatePrivateCanvas(views::View& card,
                         bool show,
                         const gfx::VectorIcon& icon);

}  // namespace myarc

#endif  // MYARC_PRIVATE_CANVAS_H_
