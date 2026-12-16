#ifndef MYARC_GMAIL_PREVIEW_POPOVER_H_
#define MYARC_GMAIL_PREVIEW_POPOVER_H_

#include <cstdint>
#include <memory>

#include "base/memory/weak_ptr.h"
#include "base/timer/timer.h"
#include "content/public/browser/weak_document_ptr.h"
#include "ui/events/event_observer.h"
#include "ui/views/view_tracker.h"

namespace base {
class Value;
}
namespace views {
class EventMonitor;
class Widget;
}  // namespace views

namespace myarc {

class GmailPreviewPopover final : public ui::EventObserver {
 public:
  GmailPreviewPopover();
  ~GmailPreviewPopover() override;

  base::WeakPtr<GmailPreviewPopover> GetWeakPtr() {
    return lifetime_.GetWeakPtr();
  }
  void Enter(views::View& tile, uint64_t item, bool dark);
  void Exit(views::View& tile);
  void Close();
  bool IsOpen() const { return widget_ != nullptr; }

 private:
  void Read();
  void Show(base::Value result);
  enum class Action { kOpen, kReply, kDelete };
  void RunAction(int index, Action action);
  void OnDeleted(int index, base::Value result);
  void CheckPointer();
  void OnEvent(const ui::Event& event) override;

  views::ViewTracker tile_;
  uint64_t item_ = 0;
  bool dark_ = false;
  content::WeakDocumentPtr document_;
  base::OneShotTimer delay_;
  base::RepeatingTimer pointer_;
  std::unique_ptr<views::EventMonitor> monitor_;
  std::unique_ptr<views::Widget> widget_;
  base::WeakPtrFactory<GmailPreviewPopover> lifetime_{this};
  base::WeakPtrFactory<GmailPreviewPopover> weak_factory_{this};
};

}  // namespace myarc

#endif  // MYARC_GMAIL_PREVIEW_POPOVER_H_
