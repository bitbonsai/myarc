#ifndef MYARC_MINI_PLAYER_VIEW_H_
#define MYARC_MINI_PLAYER_VIEW_H_

#include "base/memory/raw_ptr.h"
#include "base/scoped_observation.h"
#include "myarc/mini_player.h"
#include "ui/base/metadata/metadata_header_macros.h"
#include "ui/views/focus/focus_manager.h"
#include "ui/views/view.h"

namespace views {
class MdTextButton;
}

namespace myarc {

class MiniPlayerView final : public views::View,
                             public views::FocusChangeListener {
  METADATA_HEADER(MiniPlayerView, views::View)

 public:
  MiniPlayerView();
  ~MiniPlayerView() override;
  void Update(const MiniPlayerState& state);

 private:
  views::MdTextButton* AddButton(PlayerAction action);
  void Perform(PlayerAction action);
  void Expand(bool expanded);
  void Layout(PassKey) override;
  void OnPaint(gfx::Canvas* canvas) override;
  void OnMouseEntered(const ui::MouseEvent&) override;
  void OnMouseExited(const ui::MouseEvent&) override;
  void OnDidChangeFocus(views::View*, views::View* focused) override;
  void AddedToWidget() override;
  void RemovedFromWidget() override;
  void WillClearFocusManager() override;

  base::RepeatingCallback<void(PlayerAction)> perform_;
  raw_ptr<views::MdTextButton> favicon_;
  raw_ptr<views::MdTextButton> previous_;
  raw_ptr<views::MdTextButton> toggle_;
  raw_ptr<views::MdTextButton> next_;
  raw_ptr<views::MdTextButton> mute_;
  raw_ptr<views::MdTextButton> title_;
  raw_ptr<views::MdTextButton> pip_;
  raw_ptr<views::MdTextButton> close_;
  base::ScopedObservation<views::FocusManager, views::FocusChangeListener>
      focus_observation_{this};
};

}  // namespace myarc

#endif  // MYARC_MINI_PLAYER_VIEW_H_
