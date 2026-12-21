#include "myarc/glass_mac.h"

#import <Cocoa/Cocoa.h>
#import <QuartzCore/QuartzCore.h>
#import <objc/runtime.h>

#include <algorithm>
#include <cmath>
#include <optional>

#include "skia/ext/skia_utils_mac.h"
#include "ui/gfx/native_ui_types.h"
#include "ui/views/border.h"
#include "ui/views/bubble/bubble_dialog_delegate_view.h"
#include "ui/views/bubble/bubble_frame_view.h"
#include "ui/views/controls/button/button.h"
#include "ui/views/controls/scroll_view.h"
#include "ui/views/view_utils.h"
#include "ui/views/widget/widget.h"
#include "ui/views/widget/widget_delegate.h"
#include "ui/views/window/non_client_view.h"

// Behind-window frosted glass view placed beneath Chromium's compositor view.
// Ignores pointer events so clicks always reach the hosted content, and tracks
// superview resizes with exact edge insets even if installed before layout.
@interface MyarcGlassBackdropView : NSVisualEffectView
@property(nonatomic) NSEdgeInsets myarcInsets;
- (void)updateFrameForSuperview;
@end

@implementation MyarcGlassBackdropView
@synthesize myarcInsets = _myarcInsets;

- (NSView*)hitTest:(NSPoint)point {
  return nil;
}

- (void)updateFrameForSuperview {
  NSView* superview = self.superview;
  if (!superview) {
    return;
  }
  const NSRect bounds = superview.bounds;
  self.frame = NSMakeRect(
      _myarcInsets.left, _myarcInsets.bottom,
      std::max<CGFloat>(0,
                        NSWidth(bounds) - _myarcInsets.left - _myarcInsets.right),
      std::max<CGFloat>(
          0, NSHeight(bounds) - _myarcInsets.top - _myarcInsets.bottom));
}

- (void)resizeWithOldSuperviewSize:(NSSize)oldSize {
  [self updateFrameForSuperview];
}
@end

#if defined(__MAC_26_0)
API_AVAILABLE(macos(26.0))
@interface MyarcLiquidGlassBackdropView : NSGlassEffectView
@property(nonatomic) NSEdgeInsets myarcInsets;
- (void)updateFrameForSuperview;
@end

@implementation MyarcLiquidGlassBackdropView
@synthesize myarcInsets = _myarcInsets;

- (NSView*)hitTest:(NSPoint)point {
  return nil;
}

- (void)updateFrameForSuperview {
  NSView* superview = self.superview;
  if (!superview) {
    return;
  }
  const NSRect bounds = superview.bounds;
  self.frame = NSMakeRect(
      _myarcInsets.left, _myarcInsets.bottom,
      std::max<CGFloat>(0,
                        NSWidth(bounds) - _myarcInsets.left - _myarcInsets.right),
      std::max<CGFloat>(
          0, NSHeight(bounds) - _myarcInsets.top - _myarcInsets.bottom));
}

- (void)resizeWithOldSuperviewSize:(NSSize)oldSize {
  [self updateFrameForSuperview];
}
@end
#endif  // defined(__MAC_26_0)

// Native-style red traffic-light close dot in the top-left of frosted-glass
// modal dialogs, matching About myArc and the Sparkle updater panels.
@interface MyarcGlassCloseButton : NSButton
@property(nonatomic) NSEdgeInsets myarcInsets;
- (void)updateFrameForSuperview;
@end

@implementation MyarcGlassCloseButton {
  BOOL _hovered;
  NSTrackingArea* _tracking;
}

@synthesize myarcInsets = _myarcInsets;

- (instancetype)initWithFrame:(NSRect)frame {
  self = [super initWithFrame:frame];
  if (self) {
    self.bordered = NO;
    self.title = @"";
    self.focusRingType = NSFocusRingTypeNone;
    self.target = self;
    self.action = @selector(closeOwnerWindow:);
  }
  return self;
}

- (void)closeOwnerWindow:(id)sender {
  [self.window performClose:nil];
}

- (void)updateFrameForSuperview {
  NSView* superview = self.superview;
  if (!superview) {
    return;
  }
  constexpr CGFloat kDot = myarc::dialog::kCloseDotSize;
  constexpr CGFloat kInset = myarc::dialog::kCloseDotInset;
  const NSRect bounds = superview.bounds;
  const CGFloat x = _myarcInsets.left + kInset;
  const CGFloat y =
      superview.isFlipped
          ? (_myarcInsets.top + kInset)
          : (NSHeight(bounds) - _myarcInsets.top - kInset - kDot);
  self.frame = NSMakeRect(x, y, kDot, kDot);
}

- (void)resizeWithOldSuperviewSize:(NSSize)oldSize {
  [self updateFrameForSuperview];
}

- (void)updateTrackingAreas {
  [super updateTrackingAreas];
  if (_tracking) {
    [self removeTrackingArea:_tracking];
  }
  _tracking = [[NSTrackingArea alloc]
      initWithRect:self.bounds
           options:NSTrackingMouseEnteredAndExited | NSTrackingActiveAlways
             owner:self
          userInfo:nil];
  [self addTrackingArea:_tracking];
}

- (void)mouseEntered:(NSEvent*)event {
  _hovered = YES;
  [self setNeedsDisplay:YES];
}

- (void)mouseExited:(NSEvent*)event {
  _hovered = NO;
  [self setNeedsDisplay:YES];
}

- (void)drawRect:(NSRect)dirtyRect {
  const NSRect bounds = self.bounds;
  const BOOL pressed = self.cell.isHighlighted;
  NSBezierPath* dot = [NSBezierPath bezierPathWithOvalInRect:bounds];
  [[NSColor colorWithSRGBRed:pressed ? 0.78 : 1.0
                       green:pressed ? 0.25 : 0.373
                        blue:pressed ? 0.22 : 0.341
                       alpha:1.0] setFill];
  [dot fill];

  NSBezierPath* ring =
      [NSBezierPath bezierPathWithOvalInRect:NSInsetRect(bounds, 0.25, 0.25)];
  ring.lineWidth = 0.5;
  [[NSColor colorWithWhite:0.0 alpha:0.20] setStroke];
  [ring stroke];

  if (_hovered || pressed) {
    NSBezierPath* glyph = [NSBezierPath bezierPath];
    [glyph moveToPoint:NSMakePoint(3.5, 3.5)];
    [glyph lineToPoint:NSMakePoint(8.5, 8.5)];
    [glyph moveToPoint:NSMakePoint(8.5, 3.5)];
    [glyph lineToPoint:NSMakePoint(3.5, 8.5)];
    glyph.lineWidth = 1.2;
    glyph.lineCapStyle = NSLineCapStyleRound;
    [[NSColor colorWithSRGBRed:0.30 green:0.0 blue:0.0 alpha:0.75] setStroke];
    [glyph stroke];
  }
}
@end

namespace myarc {
namespace {

const char kMyarcGlassStyledKey = 0;

NSVisualEffectMaterial ToAppKitMaterial(GlassMaterial material) {
  switch (material) {
    case GlassMaterial::kPopover:
      return NSVisualEffectMaterialMenu;
    case GlassMaterial::kHud:
    case GlassMaterial::kSheet:
      return NSVisualEffectMaterialPopover;
    case GlassMaterial::kWindow:
      return NSVisualEffectMaterialHUDWindow;
  }
}

// Stretchable rounded-rect mask cached by half-point corner radius.
NSImage* RoundedMask(CGFloat radius) {
  if (radius <= 0) {
    return nil;
  }
  static NSMutableDictionary<NSNumber*, NSImage*>* cache =
      [[NSMutableDictionary alloc] init];
  const int key_val = static_cast<int>(std::lround(radius * 2.0));
  NSNumber* key = @(key_val);
  if (NSImage* existing = cache[key]) {
    return existing;
  }
  const CGFloat r = key_val / 2.0;
  const CGFloat side = r * 2.0 + 1.0;
  NSImage* image =
      [NSImage imageWithSize:NSMakeSize(side, side)
                     flipped:NO
              drawingHandler:^BOOL(NSRect rect) {
                [NSColor.blackColor setFill];
                [[NSBezierPath bezierPathWithRoundedRect:rect
                                                 xRadius:r
                                                 yRadius:r] fill];
                return YES;
              }];
  image.capInsets = NSEdgeInsetsMake(r, r, r, r);
  image.resizingMode = NSImageResizingModeStretch;
  cache[key] = image;
  return image;
}

MyarcGlassBackdropView* FindBackdrop(NSView* content) {
  for (NSView* view in content.subviews) {
    if ([view isKindOfClass:[MyarcGlassBackdropView class]]) {
      return static_cast<MyarcGlassBackdropView*>(view);
    }
  }
  return nil;
}

#if defined(__MAC_26_0)
API_AVAILABLE(macos(26.0))
MyarcLiquidGlassBackdropView* FindLiquidBackdrop(NSView* content) {
  for (NSView* view in content.subviews) {
    if ([view isKindOfClass:[MyarcLiquidGlassBackdropView class]]) {
      return static_cast<MyarcLiquidGlassBackdropView*>(view);
    }
  }
  return nil;
}
#endif  // defined(__MAC_26_0)

void MarkWindowGlassStyled(NSWindow* window) {
  if (window) {
    objc_setAssociatedObject(window, &kMyarcGlassStyledKey, @YES,
                             OBJC_ASSOCIATION_RETAIN_NONATOMIC);
  }
}

MyarcGlassCloseButton* FindCloseDot(NSView* content) {
  for (NSView* view in content.subviews) {
    if ([view isKindOfClass:[MyarcGlassCloseButton class]]) {
      return static_cast<MyarcGlassCloseButton*>(view);
    }
  }
  return nil;
}

void ApplyModalCloseDot(NSWindow* window, NSEdgeInsets insets, bool show) {
  if (!window || !window.contentView) {
    return;
  }
  NSView* content = window.contentView;
  if (!show) {
    if (MyarcGlassCloseButton* existing = FindCloseDot(content)) {
      [existing removeFromSuperview];
    }
    return;
  }
  MyarcGlassCloseButton* dot = FindCloseDot(content);
  if (!dot) {
    dot = [[MyarcGlassCloseButton alloc] initWithFrame:NSZeroRect];
    dot.autoresizingMask = NSViewMaxXMargin | NSViewMinYMargin;
    [content addSubview:dot positioned:NSWindowAbove relativeTo:nil];
  }
  dot.myarcInsets = insets;
  [dot updateFrameForSuperview];
  [dot setNeedsDisplay:YES];
}

}  // namespace

bool ShouldReduceTransparency() {
  return NSWorkspace.sharedWorkspace
      .accessibilityDisplayShouldReduceTransparency;
}

bool HasWidgetGlass(const views::Widget& widget) {
  NSWindow* window = widget.GetNativeWindow().GetNativeNSWindow();
  return window &&
         objc_getAssociatedObject(window, &kMyarcGlassStyledKey) != nil;
}

NSView* ApplyNSWindowGlass(NSWindow* window,
                           GlassMaterial material,
                           CGFloat corner_radius,
                           bool dark,
                           NSEdgeInsets insets) {
  if (!window) {
    return nil;
  }
  NSView* content = window.contentView;
  if (!content) {
    return nil;
  }
  NSAppearance* appearance = [NSAppearance
      appearanceNamed:dark ? NSAppearanceNameDarkAqua : NSAppearanceNameAqua];
  window.appearance = appearance;
  MarkWindowGlassStyled(window);

  if (ShouldReduceTransparency()) {
    if (MyarcGlassBackdropView* existing = FindBackdrop(content)) {
      [existing removeFromSuperview];
    }
#if defined(__MAC_26_0)
    if (@available(macOS 26.0, *)) {
      if (MyarcLiquidGlassBackdropView* existing = FindLiquidBackdrop(content)) {
        [existing removeFromSuperview];
      }
    }
#endif  // defined(__MAC_26_0)
    return nil;
  }

  // Borderless rounded glass panels (sheets, popovers, HUDs) must use
  // clearColor on the NSWindow backing store: RemoteCocoa's alpha=0.001
  // windowBackgroundColor causes macOS 26 WindowServer to draw a crisp 1px
  // dark square border around the rectangular window bounds outside the
  // rounded glass corners. Full titled windows keep alpha=0.001 to avoid
  // continuous redraws.
  const bool was_opaque = window.opaque;
  if (was_opaque) {
    [window setOpaque:NO];
  }
  if (material != GlassMaterial::kWindow && corner_radius > 0) {
    [window setBackgroundColor:[NSColor clearColor]];
  } else if (was_opaque) {
    [window setBackgroundColor:[NSColor.windowBackgroundColor
                                   colorWithAlphaComponent:0.001]];
  }

  const bool has_shadow_insets = insets.top > 0 || insets.left > 0 ||
                                 insets.bottom > 0 || insets.right > 0;

#if defined(__MAC_26_0)
  if (@available(macOS 26.0, *)) {
    if (MyarcGlassBackdropView* existing = FindBackdrop(content)) {
      [existing removeFromSuperview];
    }
    MyarcLiquidGlassBackdropView* glass = FindLiquidBackdrop(content);
    if (!glass) {
      glass = [[MyarcLiquidGlassBackdropView alloc] initWithFrame:content.bounds];
      glass.wantsLayer = YES;
      glass.autoresizingMask = NSViewWidthSizable | NSViewHeightSizable;
      [content addSubview:glass positioned:NSWindowBelow relativeTo:nil];
    }
    glass.myarcInsets = insets;
    [glass updateFrameForSuperview];
    glass.style = NSGlassEffectViewStyleRegular;
    glass.cornerRadius = corner_radius;
    glass.appearance = appearance;
    if (!has_shadow_insets && corner_radius > 0) {
      content.wantsLayer = YES;
      content.layer.cornerRadius = corner_radius;
      content.layer.cornerCurve = kCACornerCurveContinuous;
      content.layer.masksToBounds = YES;
    }
    if (!has_shadow_insets && window.hasShadow) {
      [window invalidateShadow];
    }
    return glass;
  }
#endif  // defined(__MAC_26_0)

  MyarcGlassBackdropView* glass = FindBackdrop(content);
  if (!glass) {
    glass = [[MyarcGlassBackdropView alloc] initWithFrame:content.bounds];
    glass.wantsLayer = YES;
    glass.blendingMode = NSVisualEffectBlendingModeBehindWindow;
    glass.state = NSVisualEffectStateActive;
    glass.autoresizingMask = NSViewWidthSizable | NSViewHeightSizable;
    [content addSubview:glass positioned:NSWindowBelow relativeTo:nil];
  }
  glass.myarcInsets = insets;
  [glass updateFrameForSuperview];
  glass.material = ToAppKitMaterial(material);
  glass.appearance = appearance;
  glass.maskImage = RoundedMask(corner_radius);
  if (!has_shadow_insets && corner_radius > 0) {
    content.wantsLayer = YES;
    content.layer.cornerRadius = corner_radius;
    content.layer.cornerCurve = kCACornerCurveContinuous;
    content.layer.masksToBounds = YES;
  }
  if (!has_shadow_insets && window.hasShadow) {
    [window invalidateShadow];
  }
  return glass;
}

bool ApplyWidgetGlass(views::Widget& widget,
                      GlassMaterial material,
                      float corner_radius,
                      bool dark,
                      const gfx::Insets& insets) {
  NSWindow* window = widget.GetNativeWindow().GetNativeNSWindow();
  return ApplyNSWindowGlass(
             window, material, corner_radius, dark,
             NSEdgeInsetsMake(insets.top(), insets.left(), insets.bottom(),
                              insets.right())) != nil;
}

bool ApplyBubbleGlass(views::Widget& widget,
                      GlassMaterial material,
                      bool dark,
                      SkColor glass_tint,
                      SkColor opaque_fill) {
  const bool reduced = ShouldReduceTransparency();

  views::BubbleFrameView* frame =
      widget.non_client_view()
          ? views::AsViewClass<views::BubbleFrameView>(
                widget.non_client_view()->frame_view())
          : nullptr;
  const bool has_visible_arrow = frame && frame->GetDisplayVisibleArrow();
  const SkColor fill = reduced ? opaque_fill : glass_tint;
  if (widget.widget_delegate()) {
    if (auto* bubble = widget.widget_delegate()->AsBubbleDialogDelegate()) {
      bubble->SetBackgroundColor(fill);
    }
    // Modal BubbleDialogModelHost wraps its contents in a ScrollView whose
    // default opaque kColorDialogBackground would cover the frosted backdrop.
    if (auto* scroll = views::AsViewClass<views::ScrollView>(
            widget.widget_delegate()->GetContentsView())) {
      scroll->SetBackgroundColor(std::nullopt);
    }
  }
  if (frame) {
    frame->SetBackgroundColor(fill);
  }

  NSWindow* window = widget.GetNativeWindow().GetNativeNSWindow();
  if (reduced) {
    ApplyWidgetGlass(widget, material, 0, dark);
    return false;
  }

  gfx::Insets insets;
  const float radius = radii::PopoverCornerRadius();
  if (frame) {
    frame->SetRoundedCorners(gfx::RoundedCornersF(radius));
    if (frame->GetBorder()) {
      insets = frame->GetBorder()->GetInsets();
    }
  }
  const bool applied =
      ApplyWidgetGlass(widget, material, radius, dark, insets);
  const NSEdgeInsets ns_insets =
      NSEdgeInsetsMake(insets.top(), insets.left(), insets.bottom(),
                       insets.right());
  const bool show_close_dot =
      applied && material == GlassMaterial::kSheet && !has_visible_arrow;
  ApplyModalCloseDot(window, ns_insets, show_close_dot);
  if (applied && !has_visible_arrow && insets.IsEmpty()) {
    // Clip the native backing too: its almost-transparent rectangular surface
    // otherwise casts a square outline beyond the rounded compositor content.
    NSView* host = window.contentView.superview;
    host.wantsLayer = YES;
    host.layer.cornerRadius = radius;
    host.layer.masksToBounds = YES;
    [window invalidateShadow];
  }
  if (show_close_dot) {
    // Update the delegate rather than hiding frame->close_button() directly;
    // BubbleFrameView::Layout CHECKs that close_->GetVisible() matches
    // WidgetDelegate::ShouldShowCloseButton().
    if (views::WidgetDelegate* delegate = widget.widget_delegate()) {
      delegate->SetShowCloseButton(false);
    }
    if (frame) {
      frame->ResetWindowControls();
    }
  }
  return applied;
}

void AnimateCardShuffle(gfx::NativeView native_view,
                        const SkBitmap& snapshot,
                        bool reverse) {
  NSView* view = native_view.GetNativeNSView();
  if (!view || !view.window || snapshot.drawsNothing() ||
      [[NSWorkspace sharedWorkspace] accessibilityDisplayShouldReduceMotion]) {
    return;
  }

  NSWindow* parent = view.window;
  const NSRect in_window = [view convertRect:view.bounds toView:nil];
  const NSRect on_screen = [parent convertRectToScreen:in_window];
  if (NSWidth(on_screen) <= 1.0 || NSHeight(on_screen) <= 1.0) {
    return;
  }

  NSBitmapImageRep* rep = skia::SkBitmapToNSBitmapImageRep(snapshot);
  CGImageRef cg_image = rep ? rep.CGImage : nullptr;
  if (!cg_image) {
    return;
  }

  // Create a transparent overlay child window aligned to the web content rect.
  NSWindow* overlay =
      [[NSWindow alloc] initWithContentRect:on_screen
                                  styleMask:NSWindowStyleMaskBorderless
                                    backing:NSBackingStoreBuffered
                                      defer:NO];
  overlay.opaque = NO;
  overlay.backgroundColor = [NSColor clearColor];
  overlay.hasShadow = NO;
  overlay.ignoresMouseEvents = YES;
  overlay.releasedWhenClosed = NO;

  NSView* host = [[NSView alloc]
      initWithFrame:NSMakeRect(0, 0, NSWidth(on_screen), NSHeight(on_screen))];
  host.wantsLayer = YES;
  host.layer.masksToBounds = YES;
  overlay.contentView = host;

  CALayer* card = [CALayer layer];
  card.frame = host.bounds;
  card.contents = (__bridge id)cg_image;
  card.contentsGravity = kCAGravityResize;
  card.masksToBounds = YES;
  [host.layer addSublayer:card];

  [parent addChildWindow:overlay ordered:NSWindowAbove];

  const CGFloat dir = reverse ? 1.0 : -1.0;
  const CGFloat w = NSWidth(on_screen);

  CATransform3D end_t = CATransform3DMakeTranslation(dir * w * 0.45, 0.0, 0.0);

  CAMediaTimingFunction* curve =
      [CAMediaTimingFunction functionWithControlPoints:0.22f:1.0f:0.36f:1.0f];

  CABasicAnimation* move_anim =
      [CABasicAnimation animationWithKeyPath:@"transform"];
  move_anim.fromValue = [NSValue valueWithCATransform3D:CATransform3DIdentity];
  move_anim.toValue = [NSValue valueWithCATransform3D:end_t];
  move_anim.duration = 0.34;
  move_anim.timingFunction = curve;
  move_anim.fillMode = kCAFillModeForwards;
  move_anim.removedOnCompletion = NO;

  CABasicAnimation* fade_anim =
      [CABasicAnimation animationWithKeyPath:@"opacity"];
  fade_anim.fromValue = @1.0;
  fade_anim.toValue = @0.0;
  fade_anim.duration = 0.28;
  fade_anim.beginTime = CACurrentMediaTime() + 0.04;
  fade_anim.timingFunction = curve;
  fade_anim.fillMode = kCAFillModeForwards;
  fade_anim.removedOnCompletion = NO;

  [CATransaction begin];
  [CATransaction setCompletionBlock:^{
    [parent removeChildWindow:overlay];
    [overlay orderOut:nil];
  }];
  [card addAnimation:move_anim forKey:@"myarcCardShuffleMove"];
  [card addAnimation:fade_anim forKey:@"myarcCardShuffleFade"];
  [CATransaction commit];
}

}  // namespace myarc
