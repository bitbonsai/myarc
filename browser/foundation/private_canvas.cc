#include "myarc/private_canvas.h"

#include <memory>
#include <string>

#include "base/base64.h"
#include "base/containers/span.h"
#include "base/scoped_observation.h"
#include "myarc/private_glyph_page.h"
#include "third_party/skia/include/core/SkColor.h"
#include "ui/accessibility/ax_enums.mojom.h"
#include "ui/base/metadata/metadata_header_macros.h"
#include "ui/base/metadata/metadata_impl_macros.h"
#include "ui/color/color_id.h"
#include "ui/compositor/layer.h"
#include "ui/gfx/font.h"
#include "ui/gfx/vector_icon_types.h"
#include "ui/views/accessibility/view_accessibility.h"
#include "ui/views/controls/label.h"
#include "ui/views/controls/webview/web_contents_set_background_color.h"
#include "ui/views/controls/webview/webview.h"
#include "ui/views/layout/box_layout.h"
#include "ui/views/view.h"
#include "ui/views/view_class_properties.h"
#include "ui/views/view_observer.h"
#include "ui/views/view_utils.h"
#include "url/gurl.h"

namespace myarc {
namespace {

// The icon's box, with room around the glyph for its tilt.
constexpr int kIconBox = 136;

// The incognito hat and glasses, drawn by the RSS viewer's own WebGL glass
// renderer. A small transparent page (resources/private_glyph.html) holds the
// same shader and tube builder as the RSS logo and turns the glyph slowly; it
// holds it still under Reduce Motion, which the page reads from the same media
// query as the RSS logo. It takes no focus and stays out of the accessibility
// tree.
class PrivateIcon final : public views::WebView {
  METADATA_HEADER(PrivateIcon, views::WebView)

 public:
  explicit PrivateIcon(content::BrowserContext* context)
      : views::WebView(context) {
    SetPreferredSize(gfx::Size(kIconBox, kIconBox));
    SetFocusBehavior(views::View::FocusBehavior::NEVER);
    GetViewAccessibility().SetIsIgnored(true);
    views::WebContentsSetBackgroundColor::CreateForWebContentsWithColor(
        GetWebContents(), SK_ColorTRANSPARENT);
    LoadInitialURL(
        GURL(std::string("data:text/html;base64,") +
             base::Base64Encode(base::span(kPrivateGlyphHtml))),
        views::WebView::HttpsUpgradePolicy::kNoUpgrade);
  }
};

BEGIN_METADATA(PrivateIcon)
END_METADATA

class PrivateCanvas final : public views::View, public views::ViewObserver {
  METADATA_HEADER(PrivateCanvas, views::View)

 public:
  PrivateCanvas(views::View& card, content::BrowserContext* context) {
    SetPaintToLayer();
    layer()->SetFillsBoundsOpaquely(false);
    SetCanProcessEventsWithinSubtree(false);
    auto* layout = SetLayoutManager(std::make_unique<views::BoxLayout>(
        views::BoxLayout::Orientation::kVertical, gfx::Insets(), 0));
    layout->set_main_axis_alignment(
        views::BoxLayout::MainAxisAlignment::kCenter);
    layout->set_cross_axis_alignment(
        views::BoxLayout::CrossAxisAlignment::kCenter);
    AddChildView(std::make_unique<PrivateIcon>(context));
    auto* heading =
        AddChildView(std::make_unique<views::Label>(u"Browsing privately"));
    heading->SetSubpixelRenderingEnabled(false);
    heading->SetFontList(
        heading->font_list().DeriveWithSizeDelta(13).DeriveWithWeight(
            gfx::Font::Weight::SEMIBOLD));
    heading->SetEnabledColor(ui::kColorSysOnSurface);
    heading->SetProperty(views::kMarginsKey, gfx::Insets::TLBR(10, 0, 12, 0));
    heading->GetViewAccessibility().SetRole(ax::mojom::Role::kHeading);
    auto* note = AddChildView(std::make_unique<views::Label>(
        u"Nothing you visit here is saved to your history, cookies, or Spaces "
        u"once you close this window."));
    note->SetSubpixelRenderingEnabled(false);
    note->SetEnabledColor(ui::kColorSysOnSurfaceSubtle);
    note->SetMultiLine(true);
    note->SetHorizontalAlignment(gfx::ALIGN_CENTER);
    note->SetFontList(note->font_list().DeriveWithSizeDelta(4));
    note->SetMaximumWidth(520);
    note->SetLineHeight(24);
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
    // The card is the page's WebView, which knows the window's Profile.
    auto* page = views::AsViewClass<views::WebView>(&card);
    if (!page || !page->GetBrowserContext()) {
      return;
    }
    canvas = card.AddChildView(
        std::make_unique<PrivateCanvas>(card, page->GetBrowserContext()));
  }
  canvas->OnViewBoundsChanged(&card);
}

}  // namespace myarc
