#ifndef MYARC_OFFSCREEN_FRAMES_AURA_H_
#define MYARC_OFFSCREEN_FRAMES_AURA_H_

#include <memory>

#include "base/functional/callback_helpers.h"
#include "base/scoped_observation.h"
#include "base/timer/timer.h"
#include "components/viz/common/surfaces/frame_sink_id.h"
#include "components/viz/common/surfaces/surface_id.h"
#include "ui/aura/window.h"
#include "ui/aura/window_observer.h"
#include "ui/compositor/compositor.h"
#include "ui/compositor/compositor_observer.h"

namespace content {
class RenderWidgetHostView;
}  // namespace content

namespace myarc {

// Draws a page that no window on screen shows, such as an agent's background
// tab, so a copy of it can be taken. On Aura only a window's compositor fulfils
// copy requests: a page outside any window has none, and a hidden window's
// never draws, so a copy would wait until it times out. While this lives, the
// compositor of a visible myArc window keeps the page's surface referenced. The
// page itself never shows there. On the UI thread.
class OffscreenFrames final : public aura::WindowObserver,
                              public ui::CompositorObserver {
 public:
  // Whether `view` needs this for a copy to finish.
  static bool IsNeededFor(content::RenderWidgetHostView& view);
  // Null when no myArc window is on screen to draw with.
  static std::unique_ptr<OffscreenFrames> Start(
      content::RenderWidgetHostView& view);

  OffscreenFrames(const OffscreenFrames&) = delete;
  OffscreenFrames& operator=(const OffscreenFrames&) = delete;
  ~OffscreenFrames() override;

 private:
  OffscreenFrames(content::RenderWidgetHostView& view,
                  ui::Compositor& compositor);

  void Attach(ui::Compositor& compositor);
  void Detach();
  // Follows a resize's new surface, and asks for a frame.
  void Update();

  // aura::WindowObserver:
  void OnWindowHierarchyChanging(const HierarchyChangeParams& params) override;
  void OnWindowDestroying(aura::Window* window) override;
  // ui::CompositorObserver:
  void OnCompositingShuttingDown(ui::Compositor* compositor) override;

  const viz::FrameSinkId frame_sink_id_;
  viz::SurfaceId surface_id_;
  base::ScopedClosureRunner keep_surface_;
  base::RepeatingTimer frames_;
  // The page's window.
  base::ScopedObservation<aura::Window, aura::WindowObserver> page_{this};
  // The compositor drawing the page, while it draws it.
  base::ScopedObservation<ui::Compositor, ui::CompositorObserver> compositor_{
      this};
};

}  // namespace myarc

#endif  // MYARC_OFFSCREEN_FRAMES_AURA_H_
