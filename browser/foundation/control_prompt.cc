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
#include "ui/views/controls/button/checkbox.h"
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
constexpr float kRadius = dialog::kCornerRadius;
constexpr int kButtonMinWidth = dialog::kButtonMinWidth;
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
                              controls::Kind kind) {
  auto* button = parent->AddChildView(controls::MakeButton(
      std::move(callback), text, kind, controls::kLarge, /*dark=*/true));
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
    AddText(this, copy.title, 15, gfx::Font::Weight::SEMIBOLD, kTitle);
    if (!copy.body.empty()) {
      AddText(this, copy.body, 12, gfx::Font::Weight::NORMAL, kBody);
    }
    if (!copy.option.empty()) {
      option_ = AddChildView(std::make_unique<views::Checkbox>(copy.option));
      option_->SetTextColor(views::Button::STATE_NORMAL, kBody);
      option_->SetTextColor(views::Button::STATE_HOVERED, kTitle);
      option_->SetTextColor(views::Button::STATE_PRESSED, kTitle);
      option_->SetProperty(views::kMarginsKey, gfx::Insets::TLBR(4, 0, 0, 0));
    }
    auto* buttons = AddChildView(std::make_unique<views::BoxLayoutView>());
    buttons->SetBetweenChildSpacing(8);
    buttons->SetMainAxisAlignment(views::BoxLayout::MainAxisAlignment::kEnd);
    buttons->SetProperty(views::kMarginsKey, gfx::Insets::TLBR(10, 0, 0, 0));
    decline_ = AddButton(buttons, base::BindRepeating(answer, false),
                         copy.decline, controls::Kind::kSecondary);
    allow_ = AddButton(buttons, base::BindRepeating(answer, true), copy.accept,
                       controls::Kind::kPrimary);
    if (copy.activatable) {
      allow_->SetIsDefault(true);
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

  bool option_checked() const { return option_ && option_->GetChecked(); }
  views::View* default_button() { return allow_; }

  void Press(bool allow) {
    views::LabelButton* button = allow ? allow_ : decline_;
    button->button_controller()->NotifyClick();
  }

  gfx::Size CalculatePreferredSize(
      const views::SizeBounds& available_size) const override {
    return gfx::Size(kWidth, views::BoxLayoutView::CalculatePreferredSize(
                                 views::SizeBounds(kWidth, {}))
                                 .height());
  }

  void OnPaint(gfx::Canvas* canvas) override {
    PaintDarkGlassSurface(canvas, gfx::RectF(GetLocalBounds()), kRadius);
  }

 private:
  raw_ptr<CloseDotButton> close_dot_ = nullptr;
  raw_ptr<views::LabelButton> allow_ = nullptr;
  raw_ptr<views::LabelButton> decline_ = nullptr;
  raw_ptr<views::Checkbox> option_ = nullptr;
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
                             Done done)
    : ControlPrompt(
          parent,
          Copy{
              .title = client + u" wants to control your Agent Space",
              .body = u"It can open tabs, read pages and click in the Agent "
                      u"Space. It can’t see your other Spaces.",
              .decline = u"Don’t allow",
              .accept = u"Allow",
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
  params.shadow_type = views::Widget::InitParams::ShadowType::kDrop;
  params.name = "MyarcControlPrompt";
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
                   kRadius, /*dark=*/true);
  contents->GetViewAccessibility().AnnounceText(copy.title);
}

ControlPrompt::~ControlPrompt() {
  observation_.Reset();
  widget_.reset();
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
                    base::OnceCallback<void(bool quit, bool dont_ask)> done) {
  views::Widget* parent = views::Widget::GetWidgetForNativeWindow(window);
  if (!parent || parent->IsClosed() || QuitPrompt()) {
    return false;
  }
  QuitPrompt() = std::make_unique<ControlPrompt>(
      *parent,
      ControlPrompt::Copy{
          .title = u"Quit myArc?",
          .decline = u"Cancel",
          .accept = u"Quit",
          .centered = true,
          .option = u"Don't ask again",
          .activatable = true,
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
