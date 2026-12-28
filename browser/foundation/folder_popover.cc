#include "myarc/folder_popover.h"

#include <algorithm>
#include <utility>

#include "base/functional/bind.h"
#include "base/memory/weak_ptr.h"
#include "base/strings/utf_string_conversions.h"
#include "base/task/single_thread_task_runner.h"
#include "myarc/folder_popover_logic.h"
#include "myarc/glass_mac.h"
#include "myarc/icons.h"
#include "ui/accessibility/ax_enums.mojom.h"
#include "ui/base/metadata/metadata_header_macros.h"
#include "ui/base/metadata/metadata_impl_macros.h"
#include "ui/events/event.h"
#include "ui/events/keycodes/keyboard_codes.h"
#include "ui/gfx/canvas.h"
#include "ui/gfx/font_list.h"
#include "ui/gfx/geometry/rect_f.h"
#include "ui/gfx/geometry/size.h"
#include "ui/gfx/text_constants.h"
#include "ui/views/accessibility/view_accessibility.h"
#include "ui/views/background.h"
#include "ui/views/border.h"
#include "ui/views/controls/image_view.h"
#include "ui/views/controls/label.h"
#include "ui/views/controls/scroll_view.h"
#include "ui/views/controls/textfield/textfield.h"
#include "ui/views/controls/textfield/textfield_controller.h"
#include "ui/views/layout/box_layout.h"
#include "ui/views/layout/box_layout_view.h"
#include "ui/views/view.h"
#include "ui/views/widget/widget.h"

namespace myarc {

FolderPopoverLink::FolderPopoverLink() = default;
FolderPopoverLink::FolderPopoverLink(FolderPopoverLink&&) = default;
FolderPopoverLink& FolderPopoverLink::operator=(FolderPopoverLink&&) = default;
FolderPopoverLink::~FolderPopoverLink() = default;

FolderPopoverContent::FolderPopoverContent() = default;
FolderPopoverContent::FolderPopoverContent(FolderPopoverContent&&) = default;
FolderPopoverContent& FolderPopoverContent::operator=(
    FolderPopoverContent&&) = default;
FolderPopoverContent::~FolderPopoverContent() = default;

namespace {

// Measured on Arc's folder panel at 1440x900 DIP: 220 DIP wide with a 44 DIP
// search field, then 41 DIP rows inset 3 DIP. It sits 5 DIP right
// of the sidebar and centers on the folder's row.
constexpr int kWidth = 220;
constexpr int kHeaderHeight = 44;
constexpr int kRowHeight = 41;
constexpr int kListInset = 6;
float PopoverRadius() {
  return radii::PopoverCornerRadius();
}
float RowRadius() {
  return radii::Concentric(PopoverRadius(), kListInset);
}
constexpr int kGap = 5;
// The panel keeps this far from the window's top and bottom, and scrolls past
// eight rows.
constexpr int kWindowEdge = 8;
constexpr int kMaxListHeight = 8 * kRowHeight + 2 * kListInset;
constexpr int kIconSize = 16;

gfx::FontList Font(int size_delta, gfx::Font::Weight weight) {
  return gfx::FontList().Derive(size_delta, gfx::Font::NORMAL, weight);
}

std::u16string HostOf(const GURL& url) {
  return base::UTF8ToUTF16(url.GetHost());
}

}  // namespace

// A link's row: favicon, title and a muted line.
class FolderLinkRow final : public views::View {
  METADATA_HEADER(FolderLinkRow, views::View)

 public:
  FolderLinkRow(const FolderPopoverLink& link,
                const FolderPopoverStyle& style,
                base::RepeatingClosure on_enter,
                base::RepeatingClosure on_click)
      : style_(style),
        title_(link.title),
        on_enter_(std::move(on_enter)),
        on_click_(std::move(on_click)) {
    SetPreferredSize(gfx::Size(0, kRowHeight));
    SetNotifyEnterExitOnChild(true);
    auto* layout = SetLayoutManager(std::make_unique<views::BoxLayout>(
        views::BoxLayout::Orientation::kHorizontal, gfx::Insets::VH(0, 10),
        10));
    layout->set_cross_axis_alignment(
        views::BoxLayout::CrossAxisAlignment::kCenter);

    auto icon = std::make_unique<views::ImageView>(link.icon);
    icon->SetImageSize(gfx::Size(kIconSize, kIconSize));
    AddChildView(std::move(icon));

    auto* text = AddChildView(std::make_unique<views::BoxLayoutView>());
    text->SetOrientation(views::BoxLayout::Orientation::kVertical);
    text->SetMainAxisAlignment(views::BoxLayout::MainAxisAlignment::kCenter);
    layout->SetFlexForView(text, 1);
    auto* title = text->AddChildView(std::make_unique<views::Label>(link.title));
    title->SetHorizontalAlignment(gfx::ALIGN_LEFT);
    title->SetElideBehavior(gfx::ELIDE_TAIL);
    title->SetFontList(Font(1, gfx::Font::Weight::NORMAL));
    title->SetEnabledColor(style.title);
    subtitle_ = text->AddChildView(std::make_unique<views::Label>());
    subtitle_->SetHorizontalAlignment(gfx::ALIGN_LEFT);
    subtitle_->SetElideBehavior(gfx::ELIDE_TAIL);
    subtitle_->SetFontList(Font(-1, gfx::Font::Weight::NORMAL));
    subtitle_->SetEnabledColor(style.muted);

    GetViewAccessibility().SetRole(ax::mojom::Role::kListItem);
  }

  void SetSubtitle(const std::u16string& text) {
    subtitle_->SetText(text);
    // VoiceOver reads the title with its last-visit line.
    GetViewAccessibility().SetName(text.empty() ? title_
                                                : title_ + u", " + text);
  }

  void SetHighlighted(bool highlighted) {
    SetBackground(highlighted ? views::CreateRoundedRectBackground(
                                    style_.row_fill, RowRadius())
                              : nullptr);
    SchedulePaint();
  }

  void OnMouseEntered(const ui::MouseEvent& event) override { on_enter_.Run(); }

  bool OnMousePressed(const ui::MouseEvent& event) override {
    return event.IsOnlyLeftMouseButton();
  }

  void OnMouseReleased(const ui::MouseEvent& event) override {
    if (event.IsOnlyLeftMouseButton() && HitTestPoint(event.location())) {
      on_click_.Run();
    }
  }

 private:
  const FolderPopoverStyle style_;
  const std::u16string title_;
  raw_ptr<views::Label> subtitle_ = nullptr;
  base::RepeatingClosure on_enter_;
  base::RepeatingClosure on_click_;
};

BEGIN_METADATA(FolderLinkRow)
END_METADATA

// The panel's contents: the search field and the link list.
class FolderPopoverPanel final : public views::View,
                                 public views::TextfieldController {
  METADATA_HEADER(FolderPopoverPanel, views::View)

 public:
  struct Callbacks {
    base::RepeatingClosure pointer_entered;
    base::RepeatingClosure pointer_left;
    // The visible row count changed, so the panel's height did.
    base::RepeatingClosure size_changed;
    base::RepeatingCallback<void(uint64_t)> open_link;
    // Escape: close and put focus back on the folder row. Tab does the same.
    base::RepeatingClosure escape;
  };

  FolderPopoverPanel(FolderPopoverContent content,
                     const FolderPopoverStyle& style,
                     Callbacks callbacks)
      : style_(style), callbacks_(std::move(callbacks)) {
    SetNotifyEnterExitOnChild(true);
    SetLayoutManager(std::make_unique<views::BoxLayout>(
        views::BoxLayout::Orientation::kVertical));
    GetViewAccessibility().SetRole(ax::mojom::Role::kGroup);

    const std::u16string folder =
        content.folder_title.empty() ? u"folder" : content.folder_title;
    const std::u16string search_name = u"Search " + folder;

    auto* header = AddChildView(std::make_unique<views::BoxLayoutView>());
    header->SetOrientation(views::BoxLayout::Orientation::kHorizontal);
    header->SetCrossAxisAlignment(views::BoxLayout::CrossAxisAlignment::kCenter);
    // The list below starts 3 DIP in, so the same inset above centers the
    // search between the panel's top edge and the first row.
    header->SetInsideBorderInsets(gfx::Insets::TLBR(kListInset, 18, 0, 18));
    header->SetBetweenChildSpacing(10);
    header->SetPreferredSize(gfx::Size(kWidth, kHeaderHeight));
    header->AddChildView(std::make_unique<views::ImageView>(
        ui::ImageModel::FromVectorIcon(kSearchIcon, style.muted, 16)));
    auto search = std::make_unique<views::Textfield>();
    search->SetBackgroundEnabled(false);
    search->SetBackground(nullptr);
    search->SetBorder(views::CreateEmptyBorder(gfx::Insets()));
    search->RemoveHoverEffect();
    search->SetFontList(Font(1, gfx::Font::Weight::NORMAL));
    search->SetPlaceholderText(search_name + u"…");
    search->GetViewAccessibility().SetName(search_name);
    search->set_controller(this);
    search_ = header->AddChildView(std::move(search));
    header->SetFlexForView(search_, 1);

    auto list = std::make_unique<views::BoxLayoutView>();
    list->SetOrientation(views::BoxLayout::Orientation::kVertical);
    list->SetInsideBorderInsets(gfx::Insets(kListInset));
    list->GetViewAccessibility().SetRole(ax::mojom::Role::kList);
    list->GetViewAccessibility().SetName(folder);
    links_ = std::move(content.links);
    const base::Time now = base::Time::Now();
    for (size_t i = 0; i < links_.size(); ++i) {
      const FolderPopoverLink& link = links_[i];
      auto row = std::make_unique<FolderLinkRow>(
          link, style,
          base::BindRepeating(&FolderPopoverPanel::SetHighlight,
                              base::Unretained(this), i),
          base::BindRepeating(&FolderPopoverPanel::OpenRow,
                              base::Unretained(this), i));
      // Until history answers, a row shows its host, so it keeps one shape.
      row->SetSubtitle(folder_popover::LastVisitText(std::nullopt, link.live,
                                                     now, HostOf(link.url)));
      row->GetViewAccessibility().SetPosInSet(static_cast<int>(i) + 1);
      row->GetViewAccessibility().SetSetSize(static_cast<int>(links_.size()));
      rows_.push_back(list->AddChildView(std::move(row)));
    }
    empty_ = list->AddChildView(std::make_unique<views::Label>(u"No results"));
    empty_->SetPreferredSize(gfx::Size(0, kRowHeight));
    empty_->SetFontList(Font(1, gfx::Font::Weight::NORMAL));
    empty_->SetEnabledColor(style.muted);
    empty_->SetVisible(false);

    scroll_ = AddChildView(std::make_unique<views::ScrollView>(
        views::ScrollView::ScrollWithLayers::kDisabled));
    scroll_->SetBackgroundColor(std::nullopt);
    scroll_->SetDrawOverflowIndicator(false);
    scroll_->SetVerticalScrollBarMode(
        views::ScrollView::ScrollBarMode::kHiddenButEnabled);
    scroll_->ClipHeightTo(0, kMaxListHeight);
    scroll_->SetContents(std::move(list));
    static_cast<views::BoxLayout*>(GetLayoutManager())
        ->SetFlexForView(scroll_, 1);

    highlight_ = rows_.empty() ? kNone : 0;
    UpdateHighlight(/*scroll=*/false);
  }

  int Height() const {
    const size_t shown = std::max<size_t>(VisibleCount(), 1);
    const int list = static_cast<int>(shown) * kRowHeight + 2 * kListInset;
    return kHeaderHeight + std::min(list, kMaxListHeight);
  }

  size_t VisibleCount() const {
    return std::ranges::count_if(
        rows_, [](const FolderLinkRow* row) { return row->GetVisible(); });
  }

  void FocusSearch() {
    search_->RequestFocus();
    Announce();
  }

  void Announce() {
    GetViewAccessibility().AnnounceText(
        folder_popover::CountText(VisibleCount()));
  }

  std::vector<GURL> Urls() const {
    std::vector<GURL> urls;
    for (const FolderPopoverLink& link : links_) {
      urls.push_back(link.url);
    }
    return urls;
  }

  void SetLastVisits(const FolderPopover::LastVisits& visits) {
    const base::Time now = base::Time::Now();
    for (size_t i = 0; i < rows_.size() && i < visits.size(); ++i) {
      rows_[i]->SetSubtitle(folder_popover::LastVisitText(
          visits[i], links_[i].live, now, HostOf(links_[i].url)));
    }
  }

  // The panel keeps the pointer's hover state, so the grace timer only runs
  // while the pointer is on neither the row nor the panel.
  void OnMouseEntered(const ui::MouseEvent& event) override {
    callbacks_.pointer_entered.Run();
  }
  void OnMouseExited(const ui::MouseEvent& event) override {
    callbacks_.pointer_left.Run();
  }

  void OnPaint(gfx::Canvas* canvas) override {
    PaintGlassSurface(canvas, gfx::RectF(GetLocalBounds()), PopoverRadius(),
                      {.dark = style_.dark, .ambient_glow = false, .rim = true});
  }

  // views::TextfieldController:
  void ContentsChanged(views::Textfield* sender,
                       const std::u16string& new_contents) override {
    for (size_t i = 0; i < rows_.size(); ++i) {
      const FolderPopoverLink& link = links_[i];
      rows_[i]->SetVisible(folder_popover::MatchesLink(
          link.name, link.title,
          folder_popover::HostAndPath(link.url.GetHost(), link.url.GetPath()),
          new_contents));
    }
    empty_->SetVisible(VisibleCount() == 0);
    highlight_ = kNone;
    Step(1);
    Announce();
    callbacks_.size_changed.Run();
  }

  bool HandleKeyEvent(views::Textfield* sender,
                      const ui::KeyEvent& key_event) override {
    if (key_event.type() != ui::EventType::kKeyPressed) {
      return false;
    }
    switch (key_event.key_code()) {
      case ui::VKEY_DOWN:
        Step(1);
        return true;
      case ui::VKEY_UP:
        Step(-1);
        return true;
      case ui::VKEY_RETURN:
        OpenRow(highlight_);
        return true;
      case ui::VKEY_ESCAPE:
      case ui::VKEY_TAB:
        callbacks_.escape.Run();
        return true;
      default:
        return false;
    }
  }

 private:
  static constexpr size_t kNone = static_cast<size_t>(-1);

  void OpenRow(size_t index) {
    if (index < links_.size()) {
      callbacks_.open_link.Run(links_[index].item_id);
    }
  }

  void SetHighlight(size_t index) {
    if (index != highlight_) {
      highlight_ = index;
      UpdateHighlight(/*scroll=*/false);
    }
  }

  // Moves the highlight to the next visible row in `direction`, stopping at
  // the ends.
  void Step(int direction) {
    size_t next = highlight_;
    for (size_t i = highlight_ == kNone ? (direction > 0 ? 0 : rows_.size() - 1)
                                        : highlight_ + direction;
         i < rows_.size(); i += direction) {
      if (rows_[i]->GetVisible()) {
        next = i;
        break;
      }
    }
    highlight_ = next;
    UpdateHighlight(/*scroll=*/true);
  }

  void UpdateHighlight(bool scroll) {
    for (size_t i = 0; i < rows_.size(); ++i) {
      rows_[i]->SetHighlighted(i == highlight_);
    }
    if (highlight_ < rows_.size()) {
      search_->GetViewAccessibility().SetActiveDescendant(*rows_[highlight_]);
      if (scroll) {
        rows_[highlight_]->ScrollViewToVisible();
      }
    } else {
      search_->GetViewAccessibility().ClearActiveDescendant();
    }
  }

  const FolderPopoverStyle style_;
  const Callbacks callbacks_;
  std::vector<FolderPopoverLink> links_;
  std::vector<raw_ptr<FolderLinkRow>> rows_;
  raw_ptr<views::Textfield> search_ = nullptr;
  raw_ptr<views::ScrollView> scroll_ = nullptr;
  raw_ptr<views::Label> empty_ = nullptr;
  size_t highlight_ = kNone;
};

BEGIN_METADATA(FolderPopoverPanel)
END_METADATA

FolderPopover::FolderPopover(views::View* sidebar, Delegate* delegate)
    : sidebar_(sidebar), delegate_(delegate) {}

FolderPopover::~FolderPopover() {
  Release();
}

void FolderPopover::RowHovered(uint64_t folder_id,
                               views::View* row,
                               bool inside) {
  if (!inside) {
    if (open_timer_.IsRunning() && pending_folder_ == folder_id) {
      open_timer_.Stop();
    }
    if (IsOpen() && folder_id_ == folder_id) {
      ScheduleClose();
    }
    return;
  }
  const gfx::Rect bounds = row->GetBoundsInScreen();
  if (IsOpen()) {
    close_timer_.Stop();
    if (folder_id_ == folder_id) {
      anchor_ = bounds;
      return;
    }
    // Moving to another closed folder swaps the panel at once.
    Open(folder_id, row, /*focus_search=*/false);
    return;
  }
  pending_folder_ = folder_id;
  pending_anchor_ = bounds;
  open_timer_.Start(FROM_HERE, folder_popover::kOpenDelay,
                    base::BindOnce(&FolderPopover::OpenPending,
                                   base::Unretained(this)));
}

void FolderPopover::OpenPending() {
  // The row may have been rebuilt since the pointer entered; its bounds are all
  // the panel keeps.
  anchor_ = pending_anchor_;
  Open(pending_folder_, nullptr, /*focus_search=*/false);
}

void FolderPopover::Open(uint64_t folder_id,
                         views::View* row,
                         bool focus_search) {
  open_timer_.Stop();
  close_timer_.Stop();
  views::Widget* parent = sidebar_->GetWidget();
  std::optional<FolderPopoverContent> content = delegate_->PanelContent(folder_id);
  if (!parent || !content || content->links.empty()) {
    Release();
    return;
  }
  const gfx::Rect anchor = row ? row->GetBoundsInScreen() : anchor_;
  Release();
  folder_id_ = folder_id;
  anchor_ = anchor;

  const FolderPopoverStyle style = delegate_->PanelStyle();
  const base::WeakPtr<FolderPopover> weak = weak_factory_.GetWeakPtr();
  FolderPopoverPanel::Callbacks callbacks;
  callbacks.pointer_entered = base::BindRepeating(
      [](base::WeakPtr<FolderPopover> self) {
        if (self) {
          self->pointer_in_panel_ = true;
          self->close_timer_.Stop();
        }
      },
      weak);
  callbacks.pointer_left = base::BindRepeating(
      [](base::WeakPtr<FolderPopover> self) {
        if (self) {
          self->pointer_in_panel_ = false;
          self->ScheduleClose();
        }
      },
      weak);
  callbacks.size_changed = base::BindRepeating(
      [](base::WeakPtr<FolderPopover> self) {
        if (self) {
          self->PlacePanel();
        }
      },
      weak);
  callbacks.open_link = base::BindRepeating(
      [](base::WeakPtr<FolderPopover> self, uint64_t item_id) {
        if (self) {
          Delegate* delegate = self->delegate_;
          self->Release();
          delegate->OpenLink(item_id);
        }
      },
      weak);
  callbacks.escape = base::BindRepeating(
      [](base::WeakPtr<FolderPopover> self) {
        if (self) {
          const uint64_t folder = self->folder_id_;
          Delegate* delegate = self->delegate_;
          self->Release();
          delegate->RestoreFocus(folder);
        }
      },
      weak);

  views::Widget::InitParams params(views::Widget::InitParams::CLIENT_OWNS_WIDGET,
                                   views::Widget::InitParams::TYPE_POPUP);
  params.SetParent(parent);
  params.opacity = views::Widget::InitParams::WindowOpacity::kTranslucent;
  // Hover must not steal focus, but a click in the search field must be able
  // to take it, so the widget is activatable and shown inactive.
  params.activatable = views::Widget::InitParams::Activatable::kYes;
  params.shadow_type = views::Widget::InitParams::ShadowType::kDrop;
  params.name = "MyarcFolderPopover";
#if BUILDFLAG(IS_LINUX)
  // Drawn inside the browser window, so its glass can blur the page.
  params.use_accelerated_widget_override = false;
#endif
  auto widget = std::make_unique<views::Widget>(std::move(params));
  auto panel = std::make_unique<FolderPopoverPanel>(
      std::move(*content), style, std::move(callbacks));
  panel_ = widget->SetContentsView(std::move(panel));
  widget_ = std::move(widget);
  widget_->SetBounds(PanelBounds(panel_->Height()));
  ApplyWidgetGlass(*widget_, GlassMaterial::kPopover, PopoverRadius(),
                   style.dark);
  widget_observation_.Observe(widget_.get());
  parent_observation_.Observe(parent);
  widget_->ShowInactive();
  panel_->Announce();
  if (focus_search) {
    widget_->Activate();
    panel_->FocusSearch();
  }

  RequestLastVisits();
}

void FolderPopover::Close() {
  open_timer_.Stop();
  Release();
}

void FolderPopover::RefreshLastVisits() {
  if (!panel_) {
    return;
  }
  panel_->SetLastVisits(LastVisits(panel_->Urls().size()));
  RequestLastVisits();
}

void FolderPopover::RequestLastVisits() {
  delegate_->LookUpLastVisits(
      panel_->Urls(),
      base::BindOnce(&FolderPopover::ApplyLastVisits, weak_factory_.GetWeakPtr(),
                     ++generation_));
}

void FolderPopover::ApplyLastVisits(uint64_t generation, LastVisits visits) {
  // A swap, a close, a reopening or a newer lookup since this one started makes
  // it stale.
  if (panel_ && generation == generation_) {
    panel_->SetLastVisits(visits);
  }
}

void FolderPopover::ScheduleClose() {
  if (IsOpen() && !pointer_in_panel_) {
    close_timer_.Start(FROM_HERE, folder_popover::kCloseGrace,
                       base::BindOnce(&FolderPopover::Release,
                                      base::Unretained(this)));
  }
}

void FolderPopover::Release() {
  close_timer_.Stop();
  widget_observation_.Reset();
  parent_observation_.Reset();
  panel_ = nullptr;
  folder_id_ = 0;
  panel_activated_ = false;
  pointer_in_panel_ = false;
  ++generation_;
  if (widget_) {
    // Release can run inside the panel's own event handler, so hide the widget
    // now and delete it after the handler returns.
    widget_->Hide();
    base::SingleThreadTaskRunner::GetCurrentDefault()->DeleteSoon(
        FROM_HERE, std::move(widget_));
  }
}

void FolderPopover::OnWidgetActivationChanged(views::Widget* widget,
                                              bool active) {
  if (active) {
    panel_activated_ = panel_activated_ || widget == widget_.get();
    return;
  }
  // The panel or the window lost activation. A click into the search field
  // deactivates the window as the panel takes it, so look once that settles.
  base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, base::BindOnce(&FolderPopover::CloseIfInactive,
                                weak_factory_.GetWeakPtr()));
}

void FolderPopover::CloseIfInactive() {
  if (!widget_ || widget_->IsActive()) {
    return;
  }
  views::Widget* parent = sidebar_->GetWidget();
  // Close once the pointer-opened panel's window deactivates, or once focus has
  // moved on from a panel the user had been typing in.
  if (panel_activated_ || !parent || !parent->IsActive()) {
    Release();
  }
}

void FolderPopover::OnWidgetDestroying(views::Widget* widget) {
  Release();
}

gfx::Rect FolderPopover::PanelBounds(int height) const {
  const gfx::Rect side = sidebar_->GetBoundsInScreen();
  const gfx::Rect window = sidebar_->GetWidget()->GetWindowBoundsInScreen();
  const int x = std::min(side.right() + kGap, window.right() - kWidth);
  const int top = window.y() + kWindowEdge;
  const int bottom = window.bottom() - kWindowEdge;
  const int y = std::clamp(anchor_.CenterPoint().y() - height / 2, top,
                           std::max(top, bottom - height));
  return gfx::Rect(x, y, kWidth, std::min(height, bottom - top));
}

void FolderPopover::PlacePanel() {
  if (widget_ && panel_) {
    widget_->SetBounds(PanelBounds(panel_->Height()));
  }
}

}  // namespace myarc
