#include "myarc/drm_fallback_dialog.h"

#include <memory>
#include <string>
#include <utility>

#include "base/functional/bind.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "base/no_destructor.h"
#include "base/scoped_observation.h"
#include "base/task/single_thread_task_runner.h"
#include "cc/paint/paint_flags.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/navigator/browser_navigator.h"
#include "chrome/browser/ui/navigator/browser_navigator_params.h"
#include "components/prefs/pref_service.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/page.h"
#include "content/public/browser/visibility.h"
#include "content/public/browser/web_contents.h"
#include "content/public/browser/web_contents_observer.h"
#include "myarc/control_views.h"
#include "myarc/drm_fallback_policy.h"
#include "myarc/glass_mac.h"
#include "myarc/open_in_safari_mac.h"
#include "myarc/toast.h"
#include "myarc/webkit_playback_mac.h"
#include "myarc/webkit_playback_prefs.h"
#include "third_party/skia/include/core/SkColor.h"
#include "ui/accessibility/ax_enums.mojom.h"
#include "ui/base/accelerators/accelerator.h"
#include "ui/base/base_window.h"
#include "ui/base/metadata/metadata_header_macros.h"
#include "ui/base/metadata/metadata_impl_macros.h"
#include "ui/base/mojom/ui_base_types.mojom-shared.h"
#include "ui/base/page_transition_types.h"
#include "ui/base/window_open_disposition.h"
#include "ui/compositor/layer.h"
#include "ui/events/keycodes/keyboard_codes.h"
#include "ui/gfx/canvas.h"
#include "ui/gfx/font.h"
#include "ui/gfx/font_list.h"
#include "ui/gfx/geometry/insets.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/gfx/geometry/rect_f.h"
#include "ui/gfx/geometry/size.h"
#include "ui/views/accessibility/view_accessibility.h"
#include "ui/views/border.h"
#include "ui/views/controls/button/button.h"
#include "ui/views/controls/button/checkbox.h"
#include "ui/views/controls/button/label_button.h"
#include "ui/views/controls/label.h"
#include "ui/views/layout/box_layout.h"
#include "ui/views/layout/box_layout_view.h"
#include "ui/views/view.h"
#include "ui/views/view_class_properties.h"
#include "ui/views/widget/widget.h"
#include "ui/views/widget/widget_observer.h"
#include "ui/views/widget/widget_delegate.h"
#include "url/gurl.h"
#include "url/origin.h"

namespace myarc {
namespace {

constexpr int kWidth = 480;
constexpr int kInset = dialog::kPadding;
constexpr int kTextWidth = kWidth - 2 * kInset;
// DRM fallback dialog corners match the canonical sheet corner radius.
constexpr int kButtonMinWidth = dialog::kButtonMinWidth;
constexpr SkColor kTitleColor = SkColorSetRGB(0xF5, 0xF5, 0xF7);
constexpr SkColor kBodyColor = SkColorSetRGB(0xD0, 0xD0, 0xD4);

constexpr char16_t kDialogTitle[] = u"DRM video isn’t supported on macOS yet";
constexpr char16_t kDialogBody[] =
    u"This site uses Widevine copy protection. You can open this page in "
    u"Safari to play it.";
constexpr char16_t kWebKitTitle[] = u"This video needs Apple FairPlay";
constexpr char16_t kWebKitBody[] =
    u"myArc can play it here with macOS WebKit, or open it in Safari.";
constexpr char kLearnWhyUrl[] =
    "https://myarc.dev/docs/known-limitations/#video-and-media";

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

class DrmFallbackView : public views::BoxLayoutView {
  METADATA_HEADER(DrmFallbackView, views::BoxLayoutView)

 public:
  // With `on_play_in_myarc`, WebKit playback is the default action and
  // Safari the alternative; without it, Safari is the only way to play.
  DrmFallbackView(base::RepeatingClosure on_play_in_myarc,
                  base::RepeatingClosure on_open_in_safari,
                  base::RepeatingClosure on_learn_why,
                  base::RepeatingClosure on_cancel)
      : on_cancel_(on_cancel) {
    const bool offer_webkit = !on_play_in_myarc.is_null();
    const std::u16string title = offer_webkit ? kWebKitTitle : kDialogTitle;
    SetOrientation(views::BoxLayout::Orientation::kVertical);
    SetInsideBorderInsets(
        gfx::Insets::TLBR(dialog::kTitleTopPadding, kInset, kInset, kInset));
    SetBetweenChildSpacing(8);
    GetViewAccessibility().SetRole(ax::mojom::Role::kAlertDialog);
    GetViewAccessibility().SetName(title);

    close_dot_ = AddChildView(std::make_unique<CloseDotButton>(on_cancel));
    close_dot_->SetProperty(views::kViewIgnoredByLayoutKey, true);

    AddText(this, title, 15, gfx::Font::Weight::SEMIBOLD, kTitleColor);
    AddText(this, offer_webkit ? kWebKitBody : kDialogBody, 12,
            gfx::Font::Weight::NORMAL, kBodyColor);
    if (offer_webkit) {
      always_ = AddChildView(
          std::make_unique<views::Checkbox>(u"Always for this site"));
      always_->SetEnabledTextColors(kBodyColor);
      always_->SetProperty(views::kMarginsKey, gfx::Insets::TLBR(4, 0, 0, 0));
    }

    auto* buttons = AddChildView(std::make_unique<views::BoxLayoutView>());
    buttons->SetBetweenChildSpacing(8);
    buttons->SetCrossAxisAlignment(
        views::BoxLayout::CrossAxisAlignment::kCenter);
    buttons->SetProperty(views::kMarginsKey, gfx::Insets::TLBR(12, 0, 0, 0));

    auto* learn_why = buttons->AddChildView(controls::MakeButton(
        std::move(on_learn_why), u"Learn why", controls::Kind::kQuiet,
        controls::kLarge, /*dark=*/true));
    learn_why->SetBorder(views::CreateEmptyBorder(gfx::Insets::VH(0, 10)));

    auto* spacer = buttons->AddChildView(std::make_unique<views::View>());
    buttons->SetFlexForView(spacer, 1);

    if (offer_webkit) {
      auto* safari = buttons->AddChildView(controls::MakeButton(
          std::move(on_open_in_safari), u"Open in Safari",
          controls::Kind::kSecondary, controls::kLarge, /*dark=*/true));
      safari->SetMinSize(gfx::Size(kButtonMinWidth, controls::kLarge.height));
      open_button_ = buttons->AddChildView(controls::MakeDialogButton(
          std::move(on_play_in_myarc), u"Play in myArc", /*primary=*/true,
          /*default_action=*/true));
    } else {
      auto* cancel = buttons->AddChildView(controls::MakeDialogButton(
          on_cancel, u"Cancel", /*primary=*/false, /*default_action=*/false));
      cancel->SetMinSize(gfx::Size(kButtonMinWidth, controls::kLarge.height));
      open_button_ = buttons->AddChildView(controls::MakeDialogButton(
          std::move(on_open_in_safari), u"Open in Safari", /*primary=*/true,
          /*default_action=*/true));
    }
    open_button_->SetMinSize(
        gfx::Size(kButtonMinWidth, controls::kLarge.height));

    AddAccelerator(ui::Accelerator(ui::VKEY_ESCAPE, ui::EF_NONE));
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
    if (accelerator.key_code() == ui::VKEY_ESCAPE && on_cancel_) {
      on_cancel_.Run();
      return true;
    }
    return views::BoxLayoutView::AcceleratorPressed(accelerator);
  }

  views::View* default_button() { return open_button_; }
  bool always() const { return always_ && always_->GetChecked(); }

  gfx::Size CalculatePreferredSize(
      const views::SizeBounds& available_size) const override {
    return gfx::Size(kWidth, views::BoxLayoutView::CalculatePreferredSize(
                                 views::SizeBounds(kWidth, {}))
                                 .height());
  }

  void OnPaint(gfx::Canvas* canvas) override {
    PaintDarkGlassSurface(canvas, gfx::RectF(GetLocalBounds()),
                          radii::SheetCornerRadius());
  }

 private:
  raw_ptr<CloseDotButton> close_dot_ = nullptr;
  raw_ptr<views::LabelButton> open_button_ = nullptr;
  raw_ptr<views::Checkbox> always_ = nullptr;
  base::RepeatingClosure on_cancel_;
};

BEGIN_METADATA(DrmFallbackView)
END_METADATA

gfx::Rect ComputeCenteredBounds(views::Widget& parent, const gfx::Size& size) {
  const gfx::Rect window = parent.GetClientAreaBoundsInScreen();
  const int cx = window.x() + (window.width() - size.width()) / 2;
  const int cy = window.y() + (window.height() - size.height()) / 2;
  return gfx::Rect(cx, cy, size.width(), size.height());
}

class DrmFallbackDialog;

std::unique_ptr<DrmFallbackDialog>& ActiveDialog() {
  static base::NoDestructor<std::unique_ptr<DrmFallbackDialog>> dialog;
  return *dialog;
}

class DrmFallbackDialog : public content::WebContentsObserver,
                          public views::WidgetObserver {
 public:
  DrmFallbackDialog(content::WebContents* web_contents,
                    views::Widget& parent,
                    bool offer_webkit)
      : content::WebContentsObserver(web_contents) {
    views::Widget::InitParams params(
        views::Widget::InitParams::CLIENT_OWNS_WIDGET,
        views::Widget::InitParams::TYPE_POPUP);
    delegate_.SetModalType(ui::mojom::ModalType::kWindow);
    delegate_.SetTitle(kDialogTitle);
    params.delegate = &delegate_;
    params.remove_standard_frame = true;
    params.SetParent(&parent);
    params.opacity = views::Widget::InitParams::WindowOpacity::kTranslucent;
    params.activatable = views::Widget::InitParams::Activatable::kYes;
    params.shadow_type = views::Widget::InitParams::ShadowType::kNone;
    params.name = "MyarcDrmFallbackDialog";

    widget_ = std::make_unique<views::Widget>(std::move(params));
    widget_observation_.Observe(widget_.get());
    parent_observation_.Observe(&parent);

    auto* contents = widget_->SetContentsView(std::make_unique<DrmFallbackView>(
        offer_webkit ? base::BindRepeating(&DrmFallbackDialog::PostPlayInMyarc,
                                           base::Unretained(this))
                     : base::RepeatingClosure(),
        base::BindRepeating(&DrmFallbackDialog::PostOpenInSafari,
                            base::Unretained(this)),
        base::BindRepeating(&DrmFallbackDialog::PostLearnWhy,
                            base::Unretained(this)),
        base::BindRepeating(&DrmFallbackDialog::PostCancel,
                            base::Unretained(this))));
    const gfx::Size size = contents->GetPreferredSize();
    widget_->SetBounds(ComputeCenteredBounds(parent, size));
    if (parent.IsActive()) {
      widget_->Show();
      contents->default_button()->RequestFocus();
    } else {
      widget_->ShowInactive();
    }
    ApplyWidgetGlass(*widget_, GlassMaterial::kSheet,
                     radii::SheetCornerRadius(), /*dark=*/true);
    contents->GetViewAccessibility().AnnounceText(offer_webkit ? kWebKitTitle
                                                               : kDialogTitle);
    view_ = contents;
  }

  DrmFallbackDialog(const DrmFallbackDialog&) = delete;
  DrmFallbackDialog& operator=(const DrmFallbackDialog&) = delete;

  ~DrmFallbackDialog() override {
    weak_factory_.InvalidateWeakPtrs();
    Observe(nullptr);
    widget_observation_.Reset();
    parent_observation_.Reset();
    view_ = nullptr;
    widget_.reset();
  }

 private:
  void PostPlayInMyarc() {
    base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, base::BindOnce(&DrmFallbackDialog::OnPlayInMyarc,
                                  weak_factory_.GetWeakPtr()));
  }

  void PostOpenInSafari() {
    base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, base::BindOnce(&DrmFallbackDialog::OnOpenInSafari,
                                  weak_factory_.GetWeakPtr()));
  }

  void PostLearnWhy() {
    base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, base::BindOnce(&DrmFallbackDialog::OnLearnWhy,
                                  weak_factory_.GetWeakPtr()));
  }

  void PostCancel() {
    base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, base::BindOnce(&DrmFallbackDialog::DestroySelf,
                                  weak_factory_.GetWeakPtr()));
  }

  void OnOpenInSafari() {
    if (closing_) {
      return;
    }
    const GURL current_url =
        web_contents() ? web_contents()->GetLastCommittedURL() : GURL();
    DestroySelf();
    if (IsAllowedSafariFallbackUrl(current_url)) {
      OpenUrlInSafari(current_url);
    }
  }

  void OnPlayInMyarc() {
    if (closing_) {
      return;
    }
    content::WebContents* contents = web_contents();
    const bool always = view_ && view_->always();
    DestroySelf();
    if (!contents) {
      return;
    }
    if (always) {
      Profile* profile =
          Profile::FromBrowserContext(contents->GetBrowserContext());
      if (profile && profile->GetPrefs()) {
        RememberWebKitPlaybackSite(
            *profile->GetPrefs(),
            WebKitPlaybackSite(contents->GetLastCommittedURL()));
      }
    }
    StartWebKitPlayback(contents);
  }

  void OnLearnWhy() {
    if (closing_) {
      return;
    }
    BrowserWindowInterface* browser = nullptr;
    if (content::WebContents* wc = web_contents()) {
      if (tabs::TabInterface* tab = tabs::TabInterface::MaybeGetFromContents(wc)) {
        browser = tab->GetBrowserWindowInterface();
      }
    }
    DestroySelf();
    if (!browser) {
      return;
    }
    NavigateParams params(browser, GURL(kLearnWhyUrl), ui::PAGE_TRANSITION_LINK);
    params.disposition = WindowOpenDisposition::kNewForegroundTab;
    params.window_action = NavigateParams::WindowAction::kShowWindow;
    Navigate(&params);
  }

  void ScheduleClose() {
    if (closing_) {
      return;
    }
    closing_ = true;
    Observe(nullptr);
    if (widget_ && !widget_->IsClosed()) {
      widget_->Hide();
    }
    base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, base::BindOnce(&DrmFallbackDialog::DestroySelf,
                                  weak_factory_.GetWeakPtr()));
  }

  void DestroySelf() {
    closing_ = true;
    if (ActiveDialog().get() == this) {
      ActiveDialog().reset();
    }
  }

  // content::WebContentsObserver:
  void PrimaryPageChanged(content::Page& page) override { ScheduleClose(); }

  void OnVisibilityChanged(content::Visibility visibility) override {
    if (visibility != content::Visibility::VISIBLE) {
      ScheduleClose();
    }
  }

  void WebContentsDestroyed() override { ScheduleClose(); }

  // views::WidgetObserver:
  void OnWidgetDestroying(views::Widget* widget) override {
    if (widget == widget_.get()) {
      widget_observation_.Reset();
    } else {
      parent_observation_.Reset();
    }
    ScheduleClose();
  }

  bool closing_ = false;
  raw_ptr<DrmFallbackView> view_ = nullptr;
  views::WidgetDelegate delegate_;
  std::unique_ptr<views::Widget> widget_;
  base::ScopedObservation<views::Widget, views::WidgetObserver>
      widget_observation_{this};
  base::ScopedObservation<views::Widget, views::WidgetObserver>
      parent_observation_{this};
  base::WeakPtrFactory<DrmFallbackDialog> weak_factory_{this};
};

// Starts WebKit playback without asking when this Profile always plays the
// site, or all protected video, with WebKit.
bool MaybeAutoStartWebKitPlayback(content::WebContents* web_contents,
                                  views::Widget& parent) {
  if (WasWebKitPlaybackDismissed(web_contents)) {
    return false;
  }
  Profile* profile =
      Profile::FromBrowserContext(web_contents->GetBrowserContext());
  PrefService* prefs = profile ? profile->GetPrefs() : nullptr;
  if (!prefs) {
    return false;
  }
  const std::string site =
      WebKitPlaybackSite(web_contents->GetLastCommittedURL());
  if (!IsWebKitPlaybackAuto(*prefs) &&
      !IsWebKitPlaybackSiteRemembered(*prefs, site)) {
    return false;
  }
  if (!StartWebKitPlayback(web_contents)) {
    return false;
  }
  ToastSpec spec;
  spec.id = "webkit_playback";
  spec.title = u"Playing with macOS WebKit";
  spec.secondary_label = u"Back";
  spec.on_secondary = base::BindOnce(
      [](base::WeakPtr<content::WebContents> contents) {
        if (contents) {
          StopWebKitPlayback(contents.get());
        }
      },
      web_contents->GetWeakPtr());
  ShowToast(&parent, std::move(spec));
  return true;
}

}  // namespace

void MaybeShowDrmFallbackDialog(content::WebContents* web_contents) {
  if (!web_contents) {
    return;
  }
  tabs::TabInterface* tab =
      tabs::TabInterface::MaybeGetFromContents(web_contents);
  if (!tab || !tab->IsActivated()) {
    return;
  }
  if (web_contents->GetVisibility() != content::Visibility::VISIBLE) {
    return;
  }
  BrowserWindowInterface* browser = tab->GetBrowserWindowInterface();
  if (!browser || !browser->GetWindow()) {
    return;
  }
  views::Widget* parent = views::Widget::GetWidgetForNativeWindow(
      browser->GetWindow()->GetNativeWindow());
  if (!parent || parent->IsClosed() || !parent->IsVisible()) {
    return;
  }
  const GURL current_url = web_contents->GetLastCommittedURL();
  if (!IsAllowedSafariFallbackUrl(current_url)) {
    return;
  }
  const url::Origin origin = url::Origin::Create(current_url);
  if (origin.opaque()) {
    return;
  }
  if (IsWebKitPlaybackActive(web_contents)) {
    return;
  }
  const bool offer_webkit = CanUseWebKitPlayback(web_contents);
  if (offer_webkit && MaybeAutoStartWebKitPlayback(web_contents, *parent)) {
    return;
  }
  if (ActiveDialog()) {
    return;
  }
  // Insert before showing so every dismissal/action remains suppressed for the
  // rest of this browser session.
  if (!RecordDrmFallbackOriginShown(origin)) {
    return;
  }
  ActiveDialog() =
      std::make_unique<DrmFallbackDialog>(web_contents, *parent, offer_webkit);
}

}  // namespace myarc
