#include "myarc/control_prompt.h"

#include <algorithm>
#include <memory>
#include <string_view>
#include <utility>

#include "base/functional/bind.h"
#include "base/task/single_thread_task_runner.h"
#include "cc/paint/paint_flags.h"
#include "myarc/control_views.h"
#include "myarc/glass_mac.h"
#include "myarc/icons.h"
#include "third_party/skia/include/core/SkColor.h"
#include "ui/accessibility/ax_enums.mojom.h"
#include "ui/base/metadata/metadata_header_macros.h"
#include "ui/base/metadata/metadata_impl_macros.h"
#include "ui/compositor/layer.h"
#include "ui/gfx/canvas.h"
#include "ui/gfx/font.h"
#include "ui/gfx/font_list.h"
#include "ui/gfx/geometry/insets.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/gfx/geometry/rect_f.h"
#include "ui/gfx/geometry/size.h"
#include "ui/gfx/skia_paint_util.h"
#include "ui/views/accessibility/view_accessibility.h"
#include "ui/views/background.h"
#include "ui/views/border.h"
#include "base/no_destructor.h"
#include "ui/base/accelerators/accelerator.h"
#include "ui/events/keycodes/keyboard_codes.h"
#include "ui/views/controls/button/button_controller.h"
#include "third_party/skia/include/core/SkPath.h"
#include "third_party/skia/include/core/SkPathBuilder.h"
#include "ui/gfx/text_utils.h"
#include "ui/views/controls/highlight_path_generator.h"
#include "ui/views/controls/image_view.h"
#include "ui/views/controls/button/label_button.h"
#include "ui/views/controls/label.h"
#include "ui/views/layout/box_layout.h"
#include "ui/views/layout/box_layout_view.h"
#include "ui/views/view.h"
#include "ui/views/view_class_properties.h"
#include "ui/views/view_utils.h"

namespace myarc {
namespace {

// Unified frosted-glass card using myarc::dialog tokens.
constexpr int kWidth = 360;
constexpr int kInset = dialog::kPadding;
constexpr int kTextWidth = kWidth - 2 * kInset;
// Prompt corners match the canonical sheet corner radius.
constexpr int kButtonMinWidth = dialog::kButtonMinWidth;
// The quit prompt is a short question, so its card is narrower.
constexpr int kQuitWidth = 320;
// Spacing beside the sidebar next to the Agent Space footer button.
constexpr int kAnchorGap = 10;
constexpr int kWindowMargin = 14;
constexpr int kTopMargin = 19;
constexpr SkColor kTitle = SkColorSetRGB(0xF5, 0xF5, 0xF7);
constexpr SkColor kBody = SkColorSetRGB(0xD0, 0xD0, 0xD4);

gfx::FontList Font(int size, gfx::Font::Weight weight) {
  const gfx::FontList base;
  return base.Derive(size - base.GetFontSize(), gfx::Font::NORMAL, weight);
}

views::Label* AddText(views::View* parent,
                      const std::u16string& text,
                      int size,
                      gfx::Font::Weight weight,
                      SkColor color) {
  auto* label = parent->AddChildView(std::make_unique<views::Label>(text));
  label->SetFontList(Font(size, weight));
  label->SetEnabledColor(color);
  label->SetAutoColorReadabilityEnabled(false);
  label->SetSubpixelRenderingEnabled(false);
  label->SetMultiLine(true);
  label->SetMaximumWidth(kTextWidth);
  label->SetHorizontalAlignment(gfx::ALIGN_LEFT);
  return label;
}

views::LabelButton* AddButton(views::View* parent,
                              views::Button::PressedCallback callback,
                              const std::u16string& text,
                              bool primary,
                              bool default_action = false) {
  auto* button = parent->AddChildView(controls::MakeDialogButton(
      std::move(callback), text, primary, default_action));
  button->SetMinSize(gfx::Size(kButtonMinWidth, controls::kLarge.height));
  return button;
}

class CloseDotButton : public views::Button {
  METADATA_HEADER(CloseDotButton, views::Button)

 public:
  explicit CloseDotButton(PressedCallback callback)
      : views::Button(std::move(callback)) {
    const int d = static_cast<int>(dialog::kCloseDotSize);
    SetSize(gfx::Size(d, d));
    SetPreferredSize(gfx::Size(d, d));
    GetViewAccessibility().SetName(u"Close");
    SetTooltipText(u"Close");
  }

  void PaintButtonContents(gfx::Canvas* canvas) override {
    const gfx::RectF bounds(GetLocalBounds());
    const float r = bounds.width() * 0.5f;
    cc::PaintFlags flags;
    flags.setAntiAlias(true);
    flags.setColor(GetState() == STATE_PRESSED
                       ? SkColorSetRGB(0xE0, 0x44, 0x3E)
                       : SkColorSetRGB(0xFF, 0x5F, 0x57));
    canvas->DrawCircle(bounds.CenterPoint(), r, flags);
    if (GetState() == STATE_HOVERED || GetState() == STATE_PRESSED) {
      cc::PaintFlags x_flags;
      x_flags.setAntiAlias(true);
      x_flags.setStyle(cc::PaintFlags::kStroke_Style);
      x_flags.setStrokeWidth(1.35f);
      x_flags.setStrokeCap(cc::PaintFlags::kRound_Cap);
      x_flags.setColor(SkColorSetARGB(0xB8, 0x4D, 0x00, 0x00));
      const float m = 3.5f;
      canvas->DrawLine(gfx::PointF(m, m),
                       gfx::PointF(bounds.width() - m, bounds.height() - m),
                       x_flags);
      canvas->DrawLine(gfx::PointF(bounds.width() - m, m),
                       gfx::PointF(m, bounds.height() - m), x_flags);
    }
  }
};

BEGIN_METADATA(CloseDotButton)
END_METADATA

// A checkbox drawn to match the glass card: a rounded box, brand blue with a
// white tick when checked, and its label beside it.
class GlassCheck : public views::Button {
  METADATA_HEADER(GlassCheck, views::Button)

 public:
  explicit GlassCheck(const std::u16string& text, bool default_checked = false)
      : views::Button(base::BindRepeating(&GlassCheck::Toggle,
                                          base::Unretained(this))),
        text_(text),
        font_(Font(12, gfx::Font::Weight::NORMAL)),
        checked_(default_checked) {
    GetViewAccessibility().SetRole(ax::mojom::Role::kCheckBox);
    GetViewAccessibility().SetName(text);
    GetViewAccessibility().SetCheckedState(
        checked_ ? ax::mojom::CheckedState::kTrue
                 : ax::mojom::CheckedState::kFalse);
    SetFocusBehavior(FocusBehavior::ALWAYS);
    views::InstallRoundRectHighlightPathGenerator(this, gfx::Insets(-2), 6);
  }

  bool checked() const { return checked_; }

  gfx::Size CalculatePreferredSize(
      const views::SizeBounds& available_size) const override {
    return gfx::Size(kBox + kGap + gfx::GetStringWidth(text_, font_),
                     std::max(kBox, font_.GetHeight()));
  }

  void PaintButtonContents(gfx::Canvas* canvas) override {
    const float top = (height() - kBox) / 2.f;
    const gfx::RectF box(0.5f, top + 0.5f, kBox - 1, kBox - 1);
    const bool hot = GetState() == STATE_HOVERED || GetState() == STATE_PRESSED;
    cc::PaintFlags fill;
    fill.setAntiAlias(true);
    if (checked_) {
      fill.setColor(SkColorSetRGB(0x0A, 0x84, 0xFF));
      canvas->DrawRoundRect(box, 4.5f, fill);
      cc::PaintFlags tick;
      tick.setAntiAlias(true);
      tick.setStyle(cc::PaintFlags::kStroke_Style);
      tick.setStrokeWidth(1.8f);
      tick.setStrokeCap(cc::PaintFlags::kRound_Cap);
      tick.setStrokeJoin(cc::PaintFlags::kRound_Join);
      tick.setColor(SK_ColorWHITE);
      const SkPath path =
          SkPathBuilder()
              .moveTo(box.x() + 4.f, box.y() + kBox / 2.f)
              .lineTo(box.x() + 6.8f, box.y() + kBox / 2.f + 2.8f)
              .lineTo(box.right() - 3.8f, box.y() + 4.6f)
              .detach();
      canvas->DrawPath(path, tick);
    } else {
      fill.setColor(SkColorSetA(SK_ColorWHITE, hot ? 0x24 : 0x12));
      canvas->DrawRoundRect(box, 4.5f, fill);
      cc::PaintFlags rim;
      rim.setAntiAlias(true);
      rim.setStyle(cc::PaintFlags::kStroke_Style);
      rim.setStrokeWidth(1.f);
      rim.setColor(SkColorSetA(SK_ColorWHITE, hot ? 0x70 : 0x48));
      canvas->DrawRoundRect(box, 4.5f, rim);
    }
    canvas->DrawStringRect(
        text_, font_, hot ? kTitle : kBody,
        gfx::Rect(kBox + kGap, 0, width() - kBox - kGap, height()));
  }

 private:
  static constexpr int kBox = 16;
  static constexpr int kGap = 8;

  void Toggle() {
    checked_ = !checked_;
    GetViewAccessibility().SetCheckedState(
        checked_ ? ax::mojom::CheckedState::kTrue
                 : ax::mojom::CheckedState::kFalse);
    SchedulePaint();
  }

  std::u16string text_;
  gfx::FontList font_;
  bool checked_ = false;
};

BEGIN_METADATA(GlassCheck)
END_METADATA

class PromptView : public views::BoxLayoutView {
  METADATA_HEADER(PromptView, views::BoxLayoutView)

 public:
  PromptView(const ControlPrompt::Copy& copy,
             base::RepeatingCallback<void(bool)> answer) {
    SetOrientation(views::BoxLayout::Orientation::kVertical);
    const int top_inset = copy.show_close_dot ? dialog::kTitleTopPadding : kInset;
    SetInsideBorderInsets(gfx::Insets::TLBR(top_inset, kInset, kInset, kInset));
    SetBetweenChildSpacing(8);
    GetViewAccessibility().SetRole(ax::mojom::Role::kAlertDialog);
    GetViewAccessibility().SetName(copy.title);
    if (copy.show_close_dot) {
      close_dot_ = AddChildView(std::make_unique<CloseDotButton>(
          base::BindRepeating(answer, false)));
      close_dot_->SetProperty(views::kViewIgnoredByLayoutKey, true);
    }
    if (copy.activatable) {
      width_ = kQuitWidth;
    }
    if (!copy.icon.IsEmpty() && copy.center_icon) {
      auto* icon_row = AddChildView(std::make_unique<views::BoxLayoutView>());
      icon_row->SetMainAxisAlignment(
          views::BoxLayout::MainAxisAlignment::kCenter);
      icon_row->SetProperty(views::kMarginsKey, gfx::Insets::TLBR(0, 0, 4, 0));
      auto* icon = icon_row->AddChildView(
          std::make_unique<views::ImageView>(copy.icon));
      icon->SetImageSize(gfx::Size(40, 40));
      auto* title =
          AddText(this, copy.title, 15, gfx::Font::Weight::SEMIBOLD, kTitle);
      title->SetHorizontalAlignment(gfx::ALIGN_CENTER);
    } else if (!copy.icon.IsEmpty()) {
      // The icon sits left of the title, and the body lines up with the title.
      auto* header = AddChildView(std::make_unique<views::BoxLayoutView>());
      header->SetBetweenChildSpacing(12);
      header->SetCrossAxisAlignment(
          views::BoxLayout::CrossAxisAlignment::kCenter);
      auto* icon = header->AddChildView(
          std::make_unique<views::ImageView>(copy.icon));
      icon->SetImageSize(gfx::Size(36, 36));
      AddText(header, copy.title, 15, gfx::Font::Weight::SEMIBOLD, kTitle);
    } else {
      AddText(this, copy.title, 15, gfx::Font::Weight::SEMIBOLD, kTitle);
    }
    if (!copy.body.empty()) {
      auto* body =
          AddText(this, copy.body, 12, gfx::Font::Weight::NORMAL, kBody);
      if (copy.center_icon) {
        body->SetHorizontalAlignment(gfx::ALIGN_CENTER);
      }
    }
    if (!copy.option.empty()) {
      auto check = std::make_unique<GlassCheck>(copy.option,
                                                copy.option_default_checked);
      option_ = check.get();
      if (copy.center_icon) {
        auto* row = AddChildView(std::make_unique<views::BoxLayoutView>());
        row->SetMainAxisAlignment(views::BoxLayout::MainAxisAlignment::kCenter);
        row->SetProperty(views::kMarginsKey, gfx::Insets::TLBR(6, 0, 0, 0));
        row->AddChildView(std::move(check));
      } else {
        AddChildView(std::move(check));
        option_->SetProperty(views::kMarginsKey, gfx::Insets::TLBR(6, 0, 0, 0));
      }
    }
    auto* buttons = AddChildView(std::make_unique<views::BoxLayoutView>());
    buttons->SetBetweenChildSpacing(8);
    buttons->SetMainAxisAlignment(
        copy.center_icon ? views::BoxLayout::MainAxisAlignment::kCenter
                         : views::BoxLayout::MainAxisAlignment::kEnd);
    buttons->SetProperty(views::kMarginsKey, gfx::Insets::TLBR(10, 0, 0, 0));
    decline_ = AddButton(buttons, base::BindRepeating(answer, false),
                         copy.decline, /*primary=*/false);
    allow_ = AddButton(buttons, base::BindRepeating(answer, true), copy.accept,
                       /*primary=*/true, copy.activatable);
    if (copy.activatable) {
      decline_answer_ = base::BindRepeating(answer, false);
      AddAccelerator(ui::Accelerator(ui::VKEY_ESCAPE, ui::EF_NONE));
    }
    SetPaintToLayer();
    layer()->SetFillsBoundsOpaquely(false);
  }

  void Layout(PassKey) override {
    LayoutSuperclass<views::BoxLayoutView>(this);
    if (close_dot_) {
      const int inset = static_cast<int>(dialog::kCloseDotInset);
      const int d = static_cast<int>(dialog::kCloseDotSize);
      close_dot_->SetBounds(inset, inset, d, d);
    }
  }

  bool AcceleratorPressed(const ui::Accelerator& accelerator) override {
    if (accelerator.key_code() == ui::VKEY_ESCAPE && decline_answer_) {
      decline_answer_.Run();
      return true;
    }
    return views::BoxLayoutView::AcceleratorPressed(accelerator);
  }

  bool option_checked() const { return option_ && option_->checked(); }
  views::View* default_button() { return allow_; }

  void Press(bool allow) {
    views::LabelButton* button = allow ? allow_ : decline_;
    button->button_controller()->NotifyClick();
  }

  gfx::Size CalculatePreferredSize(
      const views::SizeBounds& available_size) const override {
    return gfx::Size(width_, views::BoxLayoutView::CalculatePreferredSize(
                                 views::SizeBounds(width_, {}))
                                 .height());
  }

  void OnPaint(gfx::Canvas* canvas) override {
    PaintDarkGlassSurface(canvas, gfx::RectF(GetLocalBounds()),
                          radii::SheetCornerRadius());
  }

 private:
  raw_ptr<CloseDotButton> close_dot_ = nullptr;
  raw_ptr<views::LabelButton> allow_ = nullptr;
  raw_ptr<views::LabelButton> decline_ = nullptr;
  raw_ptr<GlassCheck> option_ = nullptr;
  int width_ = kWidth;
  base::RepeatingClosure decline_answer_;
};

BEGIN_METADATA(PromptView)
END_METADATA

views::View* FindViewByClassName(views::View* root, std::string_view name) {
  if (!root) {
    return nullptr;
  }
  if (std::string_view(root->GetClassName()) == name && root->IsDrawn()) {
    return root;
  }
  for (views::View* child : root->children()) {
    if (views::View* found = FindViewByClassName(child, name)) {
      return found;
    }
  }
  return nullptr;
}

views::View* FindAgentFooterButton(views::View* root) {
  if (!root) {
    return nullptr;
  }
  if (std::string_view(root->GetClassName()) == "FooterButton" &&
      root->IsDrawn()) {
    const std::u16string tip = root->GetTooltipText();
    if (tip.find(u"Agent Space") != std::u16string::npos) {
      return root;
    }
  }
  for (views::View* child : root->children()) {
    if (views::View* found = FindAgentFooterButton(child)) {
      return found;
    }
  }
  return nullptr;
}

gfx::Rect ComputePromptBounds(views::Widget& parent,
                              const gfx::Size& size,
                              bool centered) {
  const gfx::Rect window = parent.GetClientAreaBoundsInScreen();
  if (centered) {
    const int cx = window.x() + (window.width() - size.width()) / 2;
    const int cy = window.y() + (window.height() - size.height()) / 2;
    return gfx::Rect(cx, cy, size.width(), size.height());
  }
  int x = window.x() + kWindowMargin;
  int y = window.bottom() - kWindowMargin - size.height();
  if (views::View* sidebar =
          FindViewByClassName(parent.GetRootView(), "SidebarView")) {
    const gfx::Rect sb = sidebar->GetBoundsInScreen();
    if (!sb.IsEmpty()) {
      x = sb.right() + kAnchorGap;
      y = sb.bottom() - kWindowMargin - size.height();
      if (views::View* agent = FindAgentFooterButton(sidebar)) {
        const gfx::Rect ab = agent->GetBoundsInScreen();
        if (!ab.IsEmpty()) {
          y = ab.bottom() - size.height();
        }
      }
    }
  } else if (views::View* bar = FindViewByClassName(parent.GetRootView(),
                                                    "LocationBarView")) {
    const gfx::Rect anchor = bar->GetBoundsInScreen();
    if (!anchor.IsEmpty()) {
      x = anchor.x();
      y = anchor.bottom() + kAnchorGap;
    }
  }
  const int max_x = std::max(window.x() + kWindowMargin,
                             window.right() - kWindowMargin - size.width());
  const int max_y = std::max(window.y() + kTopMargin,
                             window.bottom() - kWindowMargin - size.height());
  x = std::clamp(x, window.x() + kWindowMargin, max_x);
  y = std::clamp(y, window.y() + kTopMargin, max_y);
  return gfx::Rect(x, y, size.width(), size.height());
}

}  // namespace

ControlPrompt::ControlPrompt(views::Widget& parent,
                             const std::u16string& client,
                             bool show_agent_default,
                             bool shared_tabs,
                             Done done)
    : ControlPrompt(
          parent,
          Copy{
              .title = client + u" wants to control your Agent Space",
              .body = shared_tabs
                          ? u"It can open tabs, read pages and click in the "
                            u"Agent Space and in the tabs you shared. It "
                            u"can’t see your other tabs."
                          : u"It can open tabs, read pages and click in the "
                            u"Agent Space. It can’t see your other Spaces.",
              .decline = u"Don’t allow",
              .accept = u"Allow",
              .centered = true,
              .show_close_dot = true,
              .option = u"Switch to Agent Space",
              .option_default_checked = show_agent_default,
              .icon = ui::ImageModel::FromVectorIcon(kBotIcon, kTitle, 40),
              .center_icon = true,
          },
          std::move(done)) {}

ControlPrompt::ControlPrompt(views::Widget& parent, const Copy& copy, Done done)
    : done_(std::move(done)) {
  views::Widget::InitParams params(
      views::Widget::InitParams::CLIENT_OWNS_WIDGET,
      views::Widget::InitParams::TYPE_POPUP);
  params.SetParent(&parent);
  params.opacity = views::Widget::InitParams::WindowOpacity::kTranslucent;
  // Clicks reach the buttons without taking focus from the user's work,
  // unless the prompt asks for the keyboard.
  params.activatable = copy.activatable
                           ? views::Widget::InitParams::Activatable::kYes
                           : views::Widget::InitParams::Activatable::kNo;
  // A centered sheet gets its rounded shadow from the glass; the window's own
  // drop shadow would draw a square outline around the card.
  params.shadow_type = copy.centered
                           ? views::Widget::InitParams::ShadowType::kNone
                           : views::Widget::InitParams::ShadowType::kDrop;
  params.name = "MyarcControlPrompt";
#if BUILDFLAG(IS_LINUX)
  // Drawn inside the browser window, so its glass can blur the page.
  params.use_accelerated_widget_override = false;
#endif
  widget_ = std::make_unique<views::Widget>(std::move(params));
  observation_.Observe(widget_.get());
  // The buttons answer after their own press has unwound.
  auto* contents = widget_->SetContentsView(std::make_unique<PromptView>(
      copy, base::BindRepeating(
                [](ControlPrompt* prompt, bool allow) {
                  base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
                      FROM_HERE,
                      base::BindOnce(
                          &ControlPrompt::Finish,
                          prompt->weak_factory_.GetWeakPtr(),
                          allow ? Answer::kAllow : Answer::kDecline));
                },
                base::Unretained(this))));
  const gfx::Size size = contents->GetPreferredSize();
  widget_->SetBounds(ComputePromptBounds(parent, size, copy.centered));
  if (copy.activatable) {
    widget_->Show();
    contents->default_button()->RequestFocus();
  } else {
    widget_->ShowInactive();
  }
  ApplyWidgetGlass(*widget_,
                   copy.centered ? GlassMaterial::kSheet
                                 : GlassMaterial::kPopover,
                   radii::SheetCornerRadius(), /*dark=*/true);
  contents->GetViewAccessibility().AnnounceText(copy.title);
}

ControlPrompt::~ControlPrompt() {
  Cancel();
  observation_.Reset();
  widget_.reset();
}

void ControlPrompt::Cancel() {
  weak_factory_.InvalidateWeakPtrs();
  done_.Reset();
}

void ControlPrompt::PressForTesting(bool allow) {
  if (widget_) {
    static_cast<PromptView*>(widget_->GetContentsView())->Press(allow);
  }
}

void ControlPrompt::Finish(Answer answer) {
  if (widget_ && answer != Answer::kClosed) {
    option_checked_ =
        static_cast<PromptView*>(widget_->GetContentsView())->option_checked();
  }
  if (done_) {
    // May delete this.
    std::move(done_).Run(answer);
  }
}

void ControlPrompt::OnWidgetDestroying(views::Widget* widget) {
  observation_.Reset();
  if (done_) {
    base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, base::BindOnce(&ControlPrompt::Finish,
                                  weak_factory_.GetWeakPtr(), Answer::kClosed));
  }
}

namespace {

std::unique_ptr<ControlPrompt>& QuitPrompt() {
  static base::NoDestructor<std::unique_ptr<ControlPrompt>> prompt;
  return *prompt;
}

}  // namespace

bool ShowQuitPrompt(gfx::NativeWindow window,
                    const ui::ImageModel& icon,
                    base::OnceCallback<void(bool quit, bool dont_ask)> done) {
  views::Widget* parent = views::Widget::GetWidgetForNativeWindow(window);
  if (!parent || parent->IsClosed() || QuitPrompt()) {
    return false;
  }
  QuitPrompt() = std::make_unique<ControlPrompt>(
      *parent,
      ControlPrompt::Copy{
          .title = u"Quit myArc?",
          .body = u"You can turn this back on in Settings.",
          .decline = u"Cancel",
          .accept = u"Quit",
          .centered = true,
          .option = u"Don't ask again",
          .activatable = true,
          .icon = icon,
      },
      base::BindOnce(
          [](base::OnceCallback<void(bool, bool)> done,
             ControlPrompt::Answer answer) {
            const bool dont_ask = QuitPrompt() && QuitPrompt()->option_checked();
            QuitPrompt().reset();
            std::move(done).Run(answer == ControlPrompt::Answer::kAllow,
                                dont_ask);
          },
          std::move(done)));
  return true;
}

bool IsQuitPromptShowing() {
  return !!QuitPrompt();
}

}  // namespace myarc
