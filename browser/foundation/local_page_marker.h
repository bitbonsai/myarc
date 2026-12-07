#ifndef MYARC_LOCAL_PAGE_MARKER_H_
#define MYARC_LOCAL_PAGE_MARKER_H_

#include <string>

#include "base/callback_list.h"
#include "base/memory/raw_ptr.h"
#include "third_party/skia/include/core/SkColor.h"
#include "ui/base/metadata/metadata_header_macros.h"
#include "ui/views/layout/box_layout_view.h"

class GURL;

namespace views {
class Label;
class View;
}  // namespace views

namespace myarc {

// Amber for local development pages, far from the #0B86FE active split ring,
// the control accent and the default Dusk sidebar.
inline constexpr SkColor kLocalAccent = SkColorSetRGB(0xFF, 0x9F, 0x0A);

// A local development page: http or https on localhost, *.localhost,
// *.local, 127.0.0.0/8, [::1] or 0.0.0.0. The Rust core decides the host.
bool IsLocalPage(const GURL& url);

// Background tint for the sidebar location pill while showing a local page.
SkColor LocalPagePillBackground(bool dark, bool hovered);

// Formats a local page URL for the resting sidebar location pill: displays
// `localhost` for `localhost` and `127.0.0.1`, omits the port (shown in the
// trailing chip), and keeps any non-root path, query or ref.
std::u16string FormatLocalPageDisplayURL(const GURL& url);

// While `url` is local, `card` shows a 1 px half-opacity amber ring just
// inside its edge that follows its rounded corners. `card` paints to a layer;
// the ring sits above its children, so it draws over the page. The ring hides
// while kLocalPageRingPref is false.
void UpdateLocalPageBorder(views::View& card, const GURL& url);

// Compact port tag for a local page, used at the trailing edge of the location
// pill and on vertical sidebar tab rows. In the location pill a click turns the
// ring around local pages off or on: a filled chip means the ring shows, an
// outlined chip means it is hidden.
class LocalPageChip : public views::BoxLayoutView {
  METADATA_HEADER(LocalPageChip, views::BoxLayoutView)

 public:
  enum class Style {
    kLocationBar,
    kSidebarTab,
  };

  static constexpr int kHeight = 18;
  static constexpr int kTabHeight = 16;

  explicit LocalPageChip(Style style = Style::kLocationBar);
  LocalPageChip(const LocalPageChip&) = delete;
  LocalPageChip& operator=(const LocalPageChip&) = delete;
  ~LocalPageChip() override;

  // Shows `url`'s port when `url` is local and has an explicit port. Returns
  // whether the chip has a port to show.
  bool Update(const GURL& url);

  // Whether the chip currently holds a port label (safe to query from layout
  // managers without reading view visibility).
  bool HasPort() const { return has_port_; }

  // views::View:
  void OnThemeChanged() override;
  bool OnMousePressed(const ui::MouseEvent& event) override;
  void OnMouseReleased(const ui::MouseEvent& event) override;
  ui::Cursor GetCursor(const ui::MouseEvent& event) override;
  bool HandleAccessibleAction(const ui::AXActionData& action_data) override;

 private:
  void ApplyStyleColors();
  void UpdateAccessibleName();

  const Style style_;
  bool has_port_ = false;
  raw_ptr<views::Label> port_ = nullptr;
  base::CallbackListSubscription ring_subscription_;
};

}  // namespace myarc

#endif  // MYARC_LOCAL_PAGE_MARKER_H_
