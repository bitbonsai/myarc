#include "myarc/private_canvas.h"

#include <memory>

#include "base/scoped_observation.h"
#include "ui/base/metadata/metadata_header_macros.h"
#include "ui/base/metadata/metadata_impl_macros.h"
#include "ui/base/models/image_model.h"
#include "ui/color/color_id.h"
#include "ui/compositor/layer.h"
#include "ui/gfx/vector_icon_types.h"
#include "ui/views/controls/image_view.h"
#include "ui/views/controls/label.h"
#include "ui/views/layout/box_layout.h"
#include "ui/views/view.h"
#include "ui/views/view_observer.h"
#include "ui/views/view_utils.h"

namespace myarc {
namespace {

constexpr int kIconSize = 40;

class PrivateCanvas : public views::View, public views::ViewObserver {
  METADATA_HEADER(PrivateCanvas, views::View)

 public:
  PrivateCanvas(views::View& card, const gfx::VectorIcon& icon) {
    SetPaintToLayer();
    layer()->SetFillsBoundsOpaquely(false);
    SetCanProcessEventsWithinSubtree(false);
    auto* layout = SetLayoutManager(std::make_unique<views::BoxLayout>(
        views::BoxLayout::Orientation::kVertical, gfx::Insets(), 12));
    layout->set_main_axis_alignment(
        views::BoxLayout::MainAxisAlignment::kCenter);
    layout->set_cross_axis_alignment(
        views::BoxLayout::CrossAxisAlignment::kCenter);
    AddChildView(
        std::make_unique<views::ImageView>(ui::ImageModel::FromVectorIcon(
            icon, ui::kColorSysOnSurfaceSubtle, kIconSize)));
    auto* note = AddChildView(std::make_unique<views::Label>(
        u"Private window \u2014 nothing here is saved when you close it."));
    note->SetSubpixelRenderingEnabled(false);
    note->SetEnabledColor(ui::kColorSysOnSurfaceSubtle);
    note->SetMultiLine(true);
    note->SetHorizontalAlignment(gfx::ALIGN_CENTER);
    note->SetMaximumWidth(400);
    observation_.Observe(&card);
  }

  // views::ViewObserver:
  void OnViewBoundsChanged(views::View* card) override {
    SetBoundsRect(card->GetLocalBounds());
  }

 private:
  base::ScopedObservation<views::View, views::ViewObserver> observation_{this};
};

BEGIN_METADATA(PrivateCanvas)
END_METADATA

}  // namespace

void UpdatePrivateCanvas(views::View& card,
                         bool show,
                         const gfx::VectorIcon& icon) {
  PrivateCanvas* canvas = nullptr;
  for (views::View* child : card.children()) {
    if (auto* found = views::AsViewClass<PrivateCanvas>(child)) {
      canvas = found;
    }
  }
  if (!show) {
    if (canvas) {
      card.RemoveChildViewT(canvas);
    }
    return;
  }
  if (!canvas) {
    canvas = card.AddChildView(std::make_unique<PrivateCanvas>(card, icon));
  }
  canvas->OnViewBoundsChanged(&card);
}

}  // namespace myarc
