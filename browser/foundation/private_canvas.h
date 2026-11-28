#ifndef MYARC_PRIVATE_CANVAS_H_
#define MYARC_PRIVATE_CANVAS_H_

namespace gfx {
struct VectorIcon;
}  // namespace gfx

namespace views {
class View;
}  // namespace views

namespace myarc {

// With `show`, a private window's empty page card shows `icon` and a short
// note centered over it; without, the note goes. The note follows the card's
// bounds and takes no events.
void UpdatePrivateCanvas(views::View& card,
                         bool show,
                         const gfx::VectorIcon& icon);

}  // namespace myarc

#endif  // MYARC_PRIVATE_CANVAS_H_
