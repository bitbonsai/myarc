#ifndef MYARC_PRIVATE_CANVAS_H_
#define MYARC_PRIVATE_CANVAS_H_

namespace gfx {
struct VectorIcon;
}  // namespace gfx

namespace views {
class View;
}  // namespace views

namespace myarc {

// With `show`, a private window's empty page card shows `icon` on a lit
// frosted tile, with a heading and a short note, centered over it; without,
// they go. They follow the card's bounds and take no events. The tile's
// ambient light only moves without Reduce Motion.
void UpdatePrivateCanvas(views::View& card,
                         bool show,
                         const gfx::VectorIcon& icon);

}  // namespace myarc

#endif  // MYARC_PRIVATE_CANVAS_H_
