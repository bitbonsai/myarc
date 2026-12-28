#include "myarc/offscreen_frames_aura.h"

#include "base/functional/bind.h"
#include "base/location.h"
#include "base/memory/ptr_util.h"
#include "base/time/time.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/browser_window/public/global_browser_collection.h"
#include "content/public/browser/render_widget_host.h"
#include "content/public/browser/render_widget_host_view.h"
#include "ui/aura/window_tree_host.h"
#include "ui/base/base_window.h"
#include "ui/compositor/layer.h"
#include "ui/compositor/layer_surface.h"
#include "ui/views/widget/widget.h"

namespace myarc {
namespace {

// A copy finishes with a frame drawn after the page's own first frame arrives.
constexpr base::TimeDelta kFrameInterval = base::Milliseconds(50);

// The compositor of `window`'s top-level window, or null when that window is
// not on screen.
ui::Compositor* DrawingCompositor(aura::Window* window) {
  aura::WindowTreeHost* host = window ? window->GetHost() : nullptr;
  views::Widget* widget =
      host ? views::Widget::GetTopLevelWidgetForNativeView(window) : nullptr;
  ui::Compositor* compositor =
      widget && widget->IsVisible() ? host->compositor() : nullptr;
  return compositor && compositor->IsVisible() ? compositor : nullptr;
}

// The most recently active browser window on screen draws the page.
ui::Compositor* FindCompositor() {
  ui::Compositor* found = nullptr;
  GlobalBrowserCollection::GetInstance()->ForEach(
      [&found](BrowserWindowInterface* browser) {
        if (ui::BaseWindow* window = browser->GetWindow()) {
          found = DrawingCompositor(window->GetNativeWindow());
        }
        return found == nullptr;
      },
      BrowserCollection::Order::kActivation);
  return found;
}

}  // namespace

// static
bool OffscreenFrames::IsNeededFor(content::RenderWidgetHostView& view) {
  return !DrawingCompositor(view.GetNativeView());
}

// static
std::unique_ptr<OffscreenFrames> OffscreenFrames::Start(
    content::RenderWidgetHostView& view) {
  ui::Compositor* compositor = FindCompositor();
  if (!compositor || !view.GetNativeView()) {
    return nullptr;
  }
  return base::WrapUnique(new OffscreenFrames(view, *compositor));
}

OffscreenFrames::OffscreenFrames(content::RenderWidgetHostView& view,
                                 ui::Compositor& compositor)
    : frame_sink_id_(view.GetRenderWidgetHost()->GetFrameSinkId()) {
  page_.Observe(view.GetNativeView());
  Attach(compositor);
  Update();
  frames_.Start(FROM_HERE, kFrameInterval, this, &OffscreenFrames::Update);
}

OffscreenFrames::~OffscreenFrames() {
  Detach();
}

void OffscreenFrames::Attach(ui::Compositor& compositor) {
  compositor_.Observe(&compositor);
  // The page gets this compositor's frame ticks, without which a page that was
  // never on screen draws nothing.
  compositor.AddChildFrameSink(frame_sink_id_);
}

void OffscreenFrames::Detach() {
  if (!compositor_.IsObserving()) {
    return;
  }
  keep_surface_.RunAndReset();
  surface_id_ = viz::SurfaceId();
  ui::Compositor* compositor = compositor_.GetSource();
  compositor_.Reset();
  compositor->RemoveChildFrameSink(frame_sink_id_);
}

void OffscreenFrames::Update() {
  if (!page_.IsObserving()) {
    return;
  }
  aura::Window* page = page_.GetSource();
  if (!compositor_.IsObserving()) {
    // The page moved. It may have gone into another hidden window.
    ui::Compositor* compositor =
        DrawingCompositor(page) ? nullptr : FindCompositor();
    if (!compositor) {
      return;
    }
    Attach(*compositor);
  }
  ui::Compositor* compositor = compositor_.GetSource();
  ui::LayerSurface* layer = page->layer() ? page->layer()->AsSurface() : nullptr;
  const viz::SurfaceId* surface = layer ? layer->GetSurfaceId() : nullptr;
  if (surface && surface->is_valid() && *surface != surface_id_) {
    surface_id_ = *surface;
    keep_surface_ = compositor->TakeScopedKeepSurfaceAliveCallback(surface_id_);
  }
  compositor->ScheduleFullRedraw();
}

void OffscreenFrames::OnWindowHierarchyChanging(
    const HierarchyChangeParams& params) {
  // The page's own compositor registers its frames as the page enters a window.
  // Registering them twice with one compositor is fatal, so this lets go first.
  Detach();
}

void OffscreenFrames::OnWindowDestroying(aura::Window* window) {
  frames_.Stop();
  Detach();
  page_.Reset();
}

void OffscreenFrames::OnCompositingShuttingDown(ui::Compositor* compositor) {
  Detach();
}

}  // namespace myarc
