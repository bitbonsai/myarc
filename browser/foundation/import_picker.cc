#include "myarc/import_picker.h"

#include <algorithm>
#include <memory>
#include <utility>

#include "base/containers/span.h"
#include "base/functional/bind.h"
#include "base/strings/strcat.h"
#include "base/task/single_thread_task_runner.h"
#include "base/time/time.h"
#include "cc/paint/paint_flags.h"
#include "chrome/browser/profiles/profile.h"
#include "myarc/control_views.h"
#include "myarc/glass_mac.h"
#include "myarc/import_browser_icons.h"
#include "third_party/skia/include/core/SkBitmap.h"
#include "third_party/skia/include/core/SkColor.h"
#include "ui/accessibility/ax_enums.mojom.h"
#include "ui/base/accelerators/accelerator.h"
#include "ui/base/metadata/metadata_impl_macros.h"
#include "ui/base/models/dialog_model.h"
#include "ui/compositor/layer.h"
#include "ui/events/event.h"
#include "ui/events/keycodes/keyboard_codes.h"
#include "ui/gfx/animation/animation.h"
#include "ui/gfx/animation/tween.h"
#include "ui/gfx/canvas.h"
#include "ui/gfx/codec/png_codec.h"
#include "ui/gfx/font_list.h"
#include "ui/gfx/geometry/cubic_bezier.h"
#include "ui/gfx/geometry/insets.h"
#include "ui/gfx/geometry/rect_f.h"
#include "ui/gfx/image/image_skia.h"
#include "ui/gfx/image/image_skia_rep.h"
#include "ui/gfx/text_constants.h"
#include "ui/gfx/text_utils.h"
#include "ui/views/accessibility/view_accessibility.h"
#include "ui/views/background.h"
#include "ui/views/border.h"
#include "ui/views/bubble/bubble_dialog_model_host.h"
#include "ui/views/controls/button/button.h"
#include "ui/views/controls/button/label_button.h"
#include "ui/views/controls/focus_ring.h"
#include "ui/views/controls/highlight_path_generator.h"
#include "ui/views/controls/label.h"
#include "ui/views/view_utils.h"
#include "ui/views/widget/widget.h"
#include "ui/views/window/dialog_delegate.h"
#if defined(USE_AURA)
#include "ui/aura/window.h"
#endif

namespace myarc {

namespace {

constexpr int kWidth = 480;
constexpr int kSidePadding = 22;
constexpr int kModalSidePadding = 8;
constexpr int kBodyPadding = 14;
constexpr int kModalBodyPadding = 0;
constexpr int kHeaderTop = 20;
constexpr int kModalHeaderTop = 2;
constexpr int kHeaderBottom = 16;
constexpr int kBottomPadding = 28;
constexpr int kRowHeight = 58;
constexpr int kRowGap = 6;
constexpr int kDividerHeight = 13;
constexpr int kPreviewTop = 10;
constexpr int kCheckRowHeight = 42;
constexpr int kCtaHeight = 36;
constexpr base::TimeDelta kFold = base::Milliseconds(280);

constexpr SkColor kInk = SkColorSetRGB(0xF5, 0xF2, 0xEC);
constexpr SkColor kInkDim = SkColorSetARGB(0xB8, 0xF5, 0xF2, 0xEC);
constexpr SkColor kInkMuted = SkColorSetARGB(0x75, 0xF5, 0xF2, 0xEC);
constexpr SkColor kLink = SkColorSetRGB(0x82, 0xB4, 0xFF);
constexpr SkColor kGreen = SkColorSetRGB(0x34, 0xD3, 0x99);

// myarc.dev's ease, cubic-bezier(.2, .7, .2, 1).
double SiteEase(double t) {
  static const gfx::CubicBezier ease(0.2, 0.7, 0.2, 1);
  return ease.Solve(std::clamp(t, 0.0, 1.0));
}

gfx::FontList Font(int delta, gfx::Font::Weight weight) {
  return gfx::FontList().Derive(delta, gfx::Font::NORMAL, weight);
}

std::unique_ptr<views::Label> MakeLabel(const std::u16string& text,
                                        int delta,
                                        gfx::Font::Weight weight,
                                        SkColor color) {
  auto label = std::make_unique<views::Label>(text);
  label->SetFontList(Font(delta, weight));
  label->SetAutoColorReadabilityEnabled(false);
  label->SetBackgroundColor(SK_ColorTRANSPARENT);
  label->SetSubpixelRenderingEnabled(false);
  label->SetEnabledColor(color);
  label->SetHorizontalAlignment(gfx::ALIGN_LEFT);
  return label;
}

// LabelButton hides its label, so set the font on its Label child.
void SetButtonFont(views::LabelButton& button, const gfx::FontList& font) {
  for (views::View* child : button.children()) {
    if (auto* label = views::AsViewClass<views::Label>(child)) {
      label->SetFontList(font);
      label->SetSubpixelRenderingEnabled(false);
    }
  }
}

std::unique_ptr<views::LabelButton> MakeButton(
    views::Button::PressedCallback callback,
    const std::u16string& text,
    controls::Kind kind,
    controls::ButtonSize size) {
  auto button =
      std::make_unique<views::LabelButton>(std::move(callback), text);
  button->SetFocusBehavior(views::View::FocusBehavior::ALWAYS);
  button->SetHorizontalAlignment(gfx::ALIGN_CENTER);
  button->SetAppearDisabledInInactiveWidget(false);
  button->SetBackground(
      controls::CreateButtonBackground(kind, size, /*dark=*/true));
  button->SetEnabledTextColors(SK_ColorWHITE);
  button->SetBorder(views::CreateEmptyBorder(gfx::Insets::VH(0, 14)));
  button->SetMinSize(gfx::Size(0, size.height));
  button->SetMaxSize(gfx::Size(0, size.height));
  views::InstallRoundRectHighlightPathGenerator(button.get(), gfx::Insets(),
                                                size.radius);
  SetButtonFont(*button, Font(0, gfx::Font::Weight::SEMIBOLD));
  return button;
}

const gfx::ImageSkia& BrowserIconFor(foundation::BrowserImportKind kind) {
  auto decode = [](base::span<const uint8_t> bytes) {
    SkBitmap bmp = gfx::PNGCodec::Decode(bytes);
    gfx::ImageSkia img;
    if (!bmp.isNull()) {
      img.AddRepresentation(gfx::ImageSkiaRep(bmp, 2.0f));
    }
    return new gfx::ImageSkia(std::move(img));
  };
  switch (kind) {
    case foundation::BrowserImportKind::Arc: {
      static const gfx::ImageSkia* icon = decode(import_icons::kArcIconPng);
      return *icon;
    }
    case foundation::BrowserImportKind::Chrome: {
      static const gfx::ImageSkia* icon = decode(import_icons::kChromeIconPng);
      return *icon;
    }
    case foundation::BrowserImportKind::Safari: {
      static const gfx::ImageSkia* icon = decode(import_icons::kSafariIconPng);
      return *icon;
    }
    case foundation::BrowserImportKind::Firefox: {
      static const gfx::ImageSkia* icon = decode(import_icons::kFirefoxIconPng);
      return *icon;
    }
    case foundation::BrowserImportKind::Brave: {
      static const gfx::ImageSkia* icon = decode(import_icons::kBraveIconPng);
      return *icon;
    }
    case foundation::BrowserImportKind::Zen: {
      static const gfx::ImageSkia* icon = decode(import_icons::kZenIconPng);
      return *icon;
    }
    case foundation::BrowserImportKind::Dia: {
      static const gfx::ImageSkia* icon = decode(import_icons::kDiaIconPng);
      return *icon;
    }
    default: {
      static const gfx::ImageSkia* icon =
          decode(import_icons::kHtmlBookmarksIconPng);
      return *icon;
    }
  }
}

bool IsHtml(const ImportBrowser& browser) {
  return browser.kind == foundation::BrowserImportKind::HtmlBookmarks;
}

ImportBrowser HtmlBookmarks() {
  return {foundation::BrowserImportKind::HtmlBookmarks,
          u"HTML Bookmarks\u2026",
          u"Ardia, Vivaldi, Edge, Orion, or any browser",
          {{u"Import bookmarks.html", u"Folder hierarchy preserved"},
           {u"Non-destructive", u"Adds only what's new"}}};
}

}  // namespace

// Holds one child at `fraction` of its height, faded to match, so a row or
// the preview can fold away. Folded shut, it hides, which keeps it out of
// focus and accessibility.
class ImportPicker::Fold : public views::View {
  METADATA_HEADER(Fold, views::View)

 public:
  Fold(std::unique_ptr<views::View> child, int gap_above)
      : gap_above_(gap_above) {
    SetPaintToLayer();
    layer()->SetFillsBoundsOpaquely(false);
    layer()->SetMasksToBounds(true);
    child_ = AddChildView(std::move(child));
  }

  void SetFraction(double fraction) {
    fraction_ = std::clamp(fraction, 0.0, 1.0);
    layer()->SetOpacity(static_cast<float>(fraction_));
    SetVisible(fraction_ > 0);
  }

  // The space this takes in the column, its gap above included.
  int Height(int width) const {
    return static_cast<int>(
        (gap_above_ + child_->GetHeightForWidth(width)) * fraction_ + 0.5);
  }
  int Gap() const { return static_cast<int>(gap_above_ * fraction_ + 0.5); }
  int FullHeight(int width) const {
    return gap_above_ + child_->GetHeightForWidth(width);
  }
  views::View* child() { return child_; }

  void Layout(PassKey) override {
    child_->SetBounds(0, 0, width(), child_->GetHeightForWidth(width()));
  }

 private:
  const int gap_above_;
  double fraction_ = 1;
  raw_ptr<views::View> child_ = nullptr;
};

BEGIN_METADATA(ImportPicker, Fold)
END_METADATA

// One browser: its badge, name and summary, with a chevron, or Change ▾ once
// it's the chosen one.
class ImportPicker::Row : public views::Button {
  METADATA_HEADER(Row, views::Button)

 public:
  Row(PressedCallback callback, const ImportBrowser& browser)
      : views::Button(std::move(callback)),
        kind_(browser.kind),
        name_(browser.name),
        summary_(browser.summary) {
    SetFocusBehavior(FocusBehavior::ALWAYS);
    views::InstallRoundRectHighlightPathGenerator(this, gfx::Insets(), 13);
    GetViewAccessibility().SetName(base::StrCat({name_, u", ", summary_}));
    UpdateExpanded();
  }

  void SetChosen(bool chosen) {
    chosen_ = chosen;
    UpdateExpanded();
    SchedulePaint();
  }

  gfx::Size CalculatePreferredSize(
      const views::SizeBounds& available_size) const override {
    return gfx::Size(kWidth - 2 * kBodyPadding, kRowHeight);
  }

  void PaintButtonContents(gfx::Canvas* canvas) override {
    cc::PaintFlags flags;
    flags.setAntiAlias(true);
    const bool hot = GetState() == STATE_HOVERED || GetState() == STATE_PRESSED;
    if (hot || chosen_) {
      gfx::RectF box(GetLocalBounds());
      flags.setColor(SkColorSetA(SK_ColorWHITE, 0x14));
      canvas->DrawRoundRect(box, 13, flags);
      box.Inset(0.5f);
      flags.setStyle(cc::PaintFlags::kStroke_Style);
      flags.setStrokeWidth(1);
      flags.setColor(SkColorSetA(SK_ColorWHITE, chosen_ ? 0x29 : 0x1C));
      canvas->DrawRoundRect(box, 12.5f, flags);
      flags.setStyle(cc::PaintFlags::kFill_Style);
    }
    const gfx::Rect badge(12, (height() - 34) / 2, 34, 34);
    const gfx::ImageSkia& icon = BrowserIconFor(kind_);
    if (!icon.isNull()) {
      canvas->DrawImageInt(icon, badge.x(), badge.y());
    }
    // The right side: Change ▾ on the chosen row, a chevron otherwise.
    int right = width() - 12;
    if (chosen_) {
      const std::u16string change = u"Change \u25BE";
      const gfx::FontList font = Font(-1, gfx::Font::Weight::SEMIBOLD);
      const int text = gfx::GetStringWidth(change, font);
      const gfx::Rect pill(right - text - 20, (height() - 26) / 2, text + 20,
                           26);
      flags.setColor(SkColorSetA(kLink, hot ? 0x33 : 0x1F));
      canvas->DrawRoundRect(gfx::RectF(pill), 7, flags);
      flags.setStyle(cc::PaintFlags::kStroke_Style);
      flags.setStrokeWidth(1);
      flags.setColor(SkColorSetA(kLink, 0x3D));
      gfx::RectF rim(pill);
      rim.Inset(0.5f);
      canvas->DrawRoundRect(rim, 6.5f, flags);
      flags.setStyle(cc::PaintFlags::kFill_Style);
      canvas->DrawStringRectWithFlags(change, font, kLink, pill,
                                      gfx::Canvas::TEXT_ALIGN_CENTER);
      right = pill.x() - 10;
    } else {
      const gfx::Rect chevron(right - 12, 0, 12, height());
      canvas->DrawStringRectWithFlags(u"\u203A", Font(3, gfx::Font::Weight::NORMAL),
                                      kInkMuted, chevron,
                                      gfx::Canvas::TEXT_ALIGN_CENTER);
      right = chevron.x() - 10;
    }
    const int left = badge.right() + 12;
    const int text_width = std::max(0, right - left);
    canvas->DrawStringRectWithFlags(
        name_, Font(1, gfx::Font::Weight::SEMIBOLD), SK_ColorWHITE,
        gfx::Rect(left, height() / 2 - 19, text_width, 20),
        gfx::Canvas::NO_SUBPIXEL_RENDERING);
    canvas->DrawStringRectWithFlags(
        summary_, Font(-1, gfx::Font::Weight::NORMAL), kInkDim,
        gfx::Rect(left, height() / 2 + 1, text_width, 18),
        gfx::Canvas::NO_SUBPIXEL_RENDERING);
  }

 private:
  void UpdateExpanded() {
    // The chosen row stands for the collapsed list.
    if (chosen_) {
      GetViewAccessibility().SetIsCollapsed();
    } else {
      GetViewAccessibility().SetIsExpanded();
    }
  }

  const foundation::BrowserImportKind kind_;
  const std::u16string name_;
  const std::u16string summary_;
  bool chosen_ = false;
};

BEGIN_METADATA(ImportPicker, Row)
END_METADATA

// The chosen browser's step: what imports, then Import from <Browser>.
class ImportPicker::Preview : public views::View {
  METADATA_HEADER(Preview, views::View)

 public:
  explicit Preview(base::RepeatingClosure import) {
    label_ = AddChildView(MakeLabel(u"READY TO IMPORT", -2,
                                    gfx::Font::Weight::MEDIUM, kInkMuted));
    note_ = AddChildView(MakeLabel(u"Non-destructive \u00B7 Adds only what's new",
                                   -1, gfx::Font::Weight::NORMAL, kInkMuted));
    cta_ = AddChildView(MakeButton(std::move(import), u"Import",
                                   controls::Kind::kPrimary,
                                   controls::kLarge));
  }

  void SetBrowser(const ImportBrowser& browser) {
    items_ = browser.items;
    const std::u16string text =
        IsHtml(browser) ? std::u16string(u"Choose HTML file\u2026")
                        : base::StrCat({u"Import from ", browser.name});
    cta_->SetText(text);
    cta_->GetViewAccessibility().SetName(text);
    std::u16string description;
    for (const auto& [what, count] : items_) {
      base::StrAppend(&description, {what, u": ", count, u". "});
    }
    GetViewAccessibility().SetDescription(description);
    PreferredSizeChanged();
    SchedulePaint();
  }

  views::LabelButton* cta() { return cta_; }

  gfx::Size CalculatePreferredSize(
      const views::SizeBounds& available_size) const override {
    return gfx::Size(kWidth - 2 * kBodyPadding,
                     ListTop() + ListHeight() + 16 + 1 + 14 + kCtaHeight);
  }

  void Layout(PassKey) override {
    label_->SetBounds(8, 0, width() - 16, 16);
    const int foot = ListTop() + ListHeight() + 16 + 1 + 14;
    const int cta_width = cta_->GetPreferredSize().width();
    cta_->SetBounds(width() - 6 - cta_width, foot, cta_width, kCtaHeight);
    note_->SetBounds(6, foot, std::max(0, cta_->x() - 18), kCtaHeight);
  }

  void OnPaint(gfx::Canvas* canvas) override {
    cc::PaintFlags flags;
    flags.setAntiAlias(true);
    const gfx::RectF list(6, ListTop(), width() - 12, ListHeight());
    flags.setColor(SkColorSetA(SK_ColorWHITE, 0x0B));
    canvas->DrawRoundRect(list, 13, flags);
    flags.setStyle(cc::PaintFlags::kStroke_Style);
    flags.setStrokeWidth(1);
    flags.setColor(SkColorSetA(SK_ColorWHITE, 0x17));
    gfx::RectF rim(list);
    rim.Inset(0.5f);
    canvas->DrawRoundRect(rim, 12.5f, flags);
    flags.setStyle(cc::PaintFlags::kFill_Style);
    const gfx::FontList text = Font(0, gfx::Font::Weight::NORMAL);
    const gfx::FontList check = Font(0, gfx::Font::Weight::BOLD);
    const gfx::FontList count = Font(-1, gfx::Font::Weight::NORMAL);
    for (size_t i = 0; i < items_.size(); ++i) {
      const int y = ListTop() + static_cast<int>(i) * kCheckRowHeight;
      if (i) {
        canvas->FillRect(gfx::Rect(7, y, width() - 14, 1),
                         SkColorSetA(SK_ColorWHITE, 0x12));
      }
      const int left = 6 + 14;
      canvas->DrawStringRectWithFlags(
          u"\u2713", check, kGreen, gfx::Rect(left, y, 14, kCheckRowHeight),
          gfx::Canvas::TEXT_ALIGN_LEFT);
      const std::u16string& amount = items_[i].second;
      const int amount_width =
          std::min(gfx::GetStringWidth(amount, count), (width() - 40) / 2);
      const int right = width() - 6 - 14;
      canvas->DrawStringRectWithFlags(
          amount, count, kInkMuted,
          gfx::Rect(right - amount_width, y, amount_width, kCheckRowHeight),
          gfx::Canvas::TEXT_ALIGN_RIGHT | gfx::Canvas::NO_SUBPIXEL_RENDERING);
      canvas->DrawStringRectWithFlags(
          items_[i].first, text, kInk,
          gfx::Rect(left + 25, y, std::max(0, right - amount_width - 12 -
                                                  (left + 25)),
                    kCheckRowHeight),
          gfx::Canvas::NO_SUBPIXEL_RENDERING);
    }
    // The footer's rule.
    canvas->FillRect(gfx::Rect(6, ListTop() + ListHeight() + 16, width() - 12,
                               1),
                     SkColorSetA(SK_ColorWHITE, 0x17));
  }

 private:
  int ListTop() const { return 16 + 8; }
  int ListHeight() const {
    return static_cast<int>(items_.size()) * kCheckRowHeight;
  }

  std::vector<std::pair<std::u16string, std::u16string>> items_;
  raw_ptr<views::Label> label_ = nullptr;
  raw_ptr<views::Label> note_ = nullptr;
  raw_ptr<views::LabelButton> cta_ = nullptr;
};

BEGIN_METADATA(ImportPicker, Preview)
END_METADATA

ImportPicker::ImportPicker(ImportCallback import,
                           base::RepeatingClosure back,
                           bool fixed_height,
                           base::RepeatingClosure resized)
    : import_(std::move(import)),
      back_(std::move(back)),
      fixed_height_(fixed_height),
      resized_(std::move(resized)) {
  GetViewAccessibility().SetRole(ax::mojom::Role::kDialog);
  GetViewAccessibility().SetName(u"Import from another browser");
  title_ = AddChildView(MakeLabel(u"Import from another browser", 6,
                                  gfx::Font::Weight::BOLD, SK_ColorWHITE));
  title_->GetViewAccessibility().SetRole(ax::mojom::Role::kHeading);
  subtitle_ = AddChildView(MakeLabel(u"", -1, gfx::Font::Weight::NORMAL,
                                     kInkDim));
  back_button_ = AddChildView(MakeButton(
      base::BindRepeating(&ImportPicker::HandleEscape, base::Unretained(this)),
      u"\u2190 Back", controls::Kind::kSecondary, controls::kRegular));
  if (fixed_height_) {
    back_button_->SetVisible(false);
  }
  searching_ = AddChildView(MakeLabel(u"Looking for browsers on this computer\u2026",
                                      -1, gfx::Font::Weight::NORMAL,
                                      kInkMuted));
  slide_.SetSlideDuration(kFold);
  slide_.SetTweenType(gfx::Tween::LINEAR);
  AddAccelerator(ui::Accelerator(ui::VKEY_ESCAPE, ui::EF_NONE));
  OnDetected({});
  // A dialog opens on the user's request; the welcome's picker waits for
  // Import.
  if (fixed_height_) {
    Detect();
  }
}

void ImportPicker::Detect() {
  if (std::exchange(detecting_, true)) {
    return;
  }
  searching_->SetVisible(true);
  PreferredSizeChanged();
  DetectImportBrowsers(base::BindOnce(&ImportPicker::OnDetected,
                                      weak_factory_.GetWeakPtr()));
}

ImportPicker::~ImportPicker() = default;

void ImportPicker::OnDetected(std::vector<ImportBrowser> browsers) {
  slide_.Reset(0);
  chosen_.reset();
  browsers_ = std::move(browsers);
  browsers_.push_back(HtmlBookmarks());
  searching_->SetVisible(false);
  rows_.clear();
  for (Fold* fold : folds_) {
    RemoveChildViewT(fold);
  }
  folds_.clear();
  if (divider_) {
    RemoveChildViewT(divider_.get());
    divider_ = nullptr;
  }
  if (preview_fold_) {
    RemoveChildViewT(preview_fold_.get());
    preview_fold_ = nullptr;
    preview_ = nullptr;
  }
  for (size_t i = 0; i < browsers_.size(); ++i) {
    if (i + 1 == browsers_.size()) {
      auto rule = std::make_unique<views::View>();
      rule->SetPreferredSize(gfx::Size(kWidth - 2 * kBodyPadding, 1));
      rule->SetBackground(
          views::CreateSolidBackground(SkColorSetA(SK_ColorWHITE, 0x14)));
      auto holder = std::make_unique<views::View>();
      holder->SetPreferredSize(
          gfx::Size(kWidth - 2 * kBodyPadding, kDividerHeight - 2 * kRowGap));
      auto* line = holder->AddChildView(std::move(rule));
      line->SetBounds(10, (kDividerHeight - 2 * kRowGap) / 2,
                      kWidth - 2 * kBodyPadding - 20, 1);
      divider_ = AddChildView(std::make_unique<Fold>(std::move(holder),
                                                     i ? kRowGap : 0));
    }
    auto row = std::make_unique<Row>(
        base::BindRepeating(&ImportPicker::Choose, base::Unretained(this), i),
        browsers_[i]);
    rows_.push_back(row.get());
    folds_.push_back(AddChildView(
        std::make_unique<Fold>(std::move(row), i ? kRowGap : 0)));
  }
  auto preview = std::make_unique<Preview>(base::BindRepeating(
      [](ImportPicker* picker) {
        if (!picker->chosen_) {
          return;
        }
        const ImportBrowser& browser = picker->browsers_[*picker->chosen_];
        // A copy: the callback may delete the picker.
        auto run = picker->import_;
        run.Run(browser.kind,
                IsHtml(browser) ? std::u16string(u"HTML Bookmarks")
                                : browser.name);
      },
      base::Unretained(this)));
  preview_ = preview.get();
  preview_fold_ =
      AddChildView(std::make_unique<Fold>(std::move(preview), kPreviewTop));
  ApplyProgress(0);
  if (fixed_height_ && resized_) {
    resized_.Run();
  }
}

void ImportPicker::Choose(size_t index) {
  if (chosen_) {
    if (*chosen_ == index && slide_.IsShowing()) {
      Unchoose();
    }
    return;
  }
  if (index >= rows_.size()) {
    return;
  }
  chosen_ = index;
  rows_[index]->SetChosen(true);
  preview_->SetBrowser(browsers_[index]);
  subtitle_->SetText(u"Your old browser is never modified.");
  if (gfx::Animation::PrefersReducedMotion()) {
    slide_.Reset(1);
    ApplyProgress(1);
  } else {
    slide_.Show();
  }
  preview_->cta()->RequestFocus();
}

void ImportPicker::Unchoose() {
  if (!chosen_) {
    return;
  }
  const size_t index = *chosen_;
  rows_[index]->SetChosen(false);
  subtitle_->SetText(u"Choose a browser to preview what will be imported.");
  if (gfx::Animation::PrefersReducedMotion()) {
    slide_.Reset(0);
    AnimationEnded(&slide_);
  } else {
    slide_.Hide();
  }
  rows_[index]->RequestFocus();
}

void ImportPicker::HandleEscape() {
  if (chosen_ && slide_.IsShowing()) {
    Unchoose();
    return;
  }
  if (back_) {
    // A copy: `back` may delete the picker.
    auto run = back_;
    run.Run();
  }
}

void ImportPicker::Reset() {
  Detect();
  if (chosen_ && *chosen_ < rows_.size()) {
    rows_[*chosen_]->SetChosen(false);
  }
  chosen_.reset();
  slide_.Reset(0);
  ApplyProgress(0);
}

void ImportPicker::FocusFirst() {
  if (chosen_) {
    preview_->cta()->RequestFocus();
  } else if (!rows_.empty()) {
    rows_.front()->RequestFocus();
  }
}

void ImportPicker::AnimationProgressed(const gfx::Animation* animation) {
  ApplyProgress(SiteEase(slide_.GetCurrentValue()));
}

void ImportPicker::AnimationEnded(const gfx::Animation* animation) {
  ApplyProgress(SiteEase(slide_.GetCurrentValue()));
  if (slide_.GetCurrentValue() == 0) {
    chosen_.reset();
    ApplyProgress(0);
  }
}

void ImportPicker::ApplyProgress(double value) {
  if (!chosen_) {
    subtitle_->SetText(u"Choose a browser to preview what will be imported.");
  }
  for (size_t i = 0; i < folds_.size(); ++i) {
    folds_[i]->SetFraction(chosen_ && *chosen_ != i ? 1 - value : 1);
  }
  if (divider_) {
    divider_->SetFraction(chosen_ ? 1 - value : 1);
  }
  if (preview_fold_) {
    preview_fold_->SetFraction(chosen_ ? value : 0);
  }
  PreferredSizeChanged();
}

int ImportPicker::ContentHeight(double value) const {
  const int body_pad = fixed_height_ ? kModalBodyPadding : kBodyPadding;
  const int width = kWidth - 2 * body_pad;
  const int header_top = fixed_height_ ? kModalHeaderTop : kHeaderTop;
  int height = header_top + title_->GetPreferredSize().height() + 4 +
               subtitle_->GetPreferredSize().height() + kHeaderBottom;
  if (searching_->GetVisible()) {
    height += searching_->GetPreferredSize().height();
  }
  if (value < 0) {
    // The current step, mid-fold included.
    for (const views::View* child : children()) {
      if (const auto* fold = views::AsViewClass<Fold>(child);
          fold && fold->GetVisible()) {
        height += fold->Height(width);
      }
    }
    return height + kBottomPadding;
  }
  // A step at rest: `value` 0 lists every browser; 1 shows the tallest
  // chosen row with its preview.
  if (value == 0) {
    for (const views::View* child : children()) {
      if (const auto* fold = views::AsViewClass<Fold>(child);
          fold && fold != preview_fold_) {
        height += fold->FullHeight(width);
      }
    }
  } else {
    size_t items = 0;
    for (const ImportBrowser& browser : browsers_) {
      items = std::max(items, browser.items.size());
    }
    height += kRowHeight + kPreviewTop + 16 + 8 +
              static_cast<int>(items) * kCheckRowHeight + 16 + 1 + 14 +
              kCtaHeight;
  }
  return height + kBottomPadding;
}

gfx::Size ImportPicker::CalculatePreferredSize(
    const views::SizeBounds& available_size) const {
  if (!fixed_height_) {
    return gfx::Size(kWidth, ContentHeight(-1));
  }
  return gfx::Size(kWidth, std::max(ContentHeight(0), ContentHeight(1)));
}

void ImportPicker::Layout(PassKey) {
  const int side_pad = fixed_height_ ? kModalSidePadding : kSidePadding;
  const int body_pad = fixed_height_ ? kModalBodyPadding : kBodyPadding;
  const int header_top = fixed_height_ ? kModalHeaderTop : kHeaderTop;
  int text_width = width() - 2 * side_pad;
  if (back_button_->GetVisible()) {
    const int back_width = back_button_->GetPreferredSize().width();
    back_button_->SetBounds(width() - side_pad - back_width, header_top,
                            back_width, controls::kRegular.height);
    text_width = std::max(0, back_button_->x() - 12 - side_pad);
  }
  const int title_height = title_->GetPreferredSize().height();
  title_->SetBounds(side_pad, header_top, text_width, title_height);
  const int subtitle_height = subtitle_->GetPreferredSize().height();
  subtitle_->SetBounds(side_pad, title_->bounds().bottom() + 4,
                       text_width, subtitle_height);
  int y = subtitle_->bounds().bottom() + kHeaderBottom;
  const int body_width = width() - 2 * body_pad;
  if (searching_->GetVisible()) {
    const int h = searching_->GetPreferredSize().height();
    searching_->SetBounds(body_pad + 12, y, body_width - 12, h);
    y += h;
  }
  for (views::View* child : children()) {
    auto* fold = views::AsViewClass<Fold>(child);
    if (!fold || !fold->GetVisible()) {
      continue;
    }
    const int height = fold->Height(body_width);
    const int gap = fold->Gap();
    fold->SetBounds(body_pad, y + gap, body_width,
                    std::max(0, height - gap));
    y += height;
  }
}

void ImportPicker::OnPaint(gfx::Canvas* canvas) {
  // In standalone modal mode, ApplyBubbleGlass paints the single frosted sheet.
  if (fixed_height_) {
    return;
  }
  // Its own dark glass, so it reads on the welcome's fields and over any
  // window theme.
  cc::PaintFlags flags;
  flags.setAntiAlias(true);
  const float radius = 20;
  gfx::RectF shell(GetLocalBounds());
  flags.setColor(SkColorSetARGB(0xCC, 0x0F, 0x13, 0x1F));
  canvas->DrawRoundRect(shell, radius, flags);
  shell.Inset(0.5f);
  flags.setStyle(cc::PaintFlags::kStroke_Style);
  flags.setStrokeWidth(1);
  flags.setColor(SkColorSetA(SK_ColorWHITE, 0x26));
  canvas->DrawRoundRect(shell, radius - 0.5f, flags);
}

bool ImportPicker::AcceleratorPressed(const ui::Accelerator& accelerator) {
  if (accelerator.key_code() != ui::VKEY_ESCAPE) {
    return views::View::AcceleratorPressed(accelerator);
  }
  HandleEscape();
  return true;
}

BEGIN_METADATA(ImportPicker)
END_METADATA

void ShowImportPicker(Profile& profile, gfx::NativeWindow parent) {
  auto* parent_widget = views::Widget::GetWidgetForNativeWindow(parent);
  // Set once the sheet exists; the picker's buttons close it through this.
  auto sheet = std::make_shared<base::WeakPtr<views::Widget>>();
  const auto close = [](std::shared_ptr<base::WeakPtr<views::Widget>> sheet) {
    if (sheet && *sheet) {
      (*sheet)->Close();
    }
  };
  // Keeps the sheet centred over its window as its height settles.
  const auto resized = [](std::shared_ptr<base::WeakPtr<views::Widget>> sheet,
                          gfx::NativeWindow parent) {
    views::Widget* widget = sheet ? sheet->get() : nullptr;
    if (!widget || !widget->widget_delegate()) {
      return;
    }
    if (auto* bubble = widget->widget_delegate()->AsBubbleDialogDelegate()) {
      bubble->SizeToContents();
    }
    auto* owner = views::Widget::GetWidgetForNativeWindow(parent);
    if (!owner) {
      return;
    }
    gfx::Rect centered = owner->GetWindowBoundsInScreen();
    centered.ClampToCenteredSize(widget->GetWindowBoundsInScreen().size());
    widget->SetBounds(centered);
  };
  auto picker = std::make_unique<ImportPicker>(
      base::BindRepeating(
          [](base::WeakPtr<Profile> profile, gfx::NativeWindow parent,
             std::shared_ptr<base::WeakPtr<views::Widget>> sheet,
             foundation::BrowserImportKind kind, const std::u16string&) {
            if (sheet && *sheet) {
              (*sheet)->Close();
            }
            // Posted, so the sheet finishes closing before the next sheet or
            // file picker attaches to `parent`.
            base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
                FROM_HERE,
                base::BindOnce(
                    [](base::WeakPtr<Profile> profile,
                       gfx::NativeWindow parent,
                       foundation::BrowserImportKind kind) {
                      if (profile) {
                        ImportFromBrowser(*profile, parent, kind);
                      }
                    },
                    std::move(profile), parent, kind));
          },
          profile.GetWeakPtr(), parent, sheet),
      base::BindRepeating(close, sheet), /*fixed_height=*/true,
      base::BindRepeating(resized, sheet, parent));
  auto model = ui::DialogModel::Builder()
                   .OverrideShowCloseButton(false)
                   .AddCustomField(
                       std::make_unique<views::BubbleDialogModelHost::CustomView>(
                           std::move(picker),
                           views::BubbleDialogModelHost::FieldType::kControl))
                   .Build();
  auto host = views::BubbleDialogModelHost::CreateModal(
      std::move(model), ui::mojom::ModalType::kWindow);
  host->set_fixed_width(kWidth);
  host->set_margins(gfx::Insets());
  if (parent_widget) {
    host->SetAnchorRect(parent_widget->GetWindowBoundsInScreen());
    host->SetArrow(views::BubbleBorder::FLOAT);
  }
  views::Widget* widget = views::DialogDelegate::CreateDialogWidget(
      std::move(host), parent,
      parent_widget ? parent_widget->GetNativeView() : gfx::NativeView());
  *sheet = widget->GetWeakPtr();
  ApplyBubbleGlass(*widget, GlassMaterial::kSheet, /*dark=*/true,
                   SkColorSetARGB(0x80, 0x0F, 0x13, 0x1F),
                   SkColorSetRGB(0x0F, 0x13, 0x1F));
  widget->Show();
  resized(sheet, parent);
}

}  // namespace myarc
