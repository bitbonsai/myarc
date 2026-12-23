#ifndef MYARC_ONBOARDING_CONTROLLER_H_
#define MYARC_ONBOARDING_CONTROLLER_H_

#include <memory>
#include <string>

#include "base/functional/callback.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "base/scoped_observation.h"
#include "base/time/time.h"
#include "base/timer/timer.h"
#include "myarc/bridge.rs.h"
#include "myarc/welcome_intro.h"
#include "myarc/welcome_sound.h"
#include "myarc/welcome_view.h"
#include "ui/views/view_observer.h"

class PrefService;
class Profile;

namespace myarc {

struct ArcImportOutcome;
class RevealFrames;

// The welcome in one browser window, owned by BrowserView next to the
// sidebar and destroyed before it. Feeds the welcome's events to Rust
// through the saved record and runs the effects it returns. Only one window
// shows the welcome at a time. A committed import crossfades the welcome to
// the first imported Space's theme. The reveal follows Let's go, or a
// committed import once Let's go is pressed: the window switches to the first
// imported Space, the welcome fades away and the sidebar's rows settle in,
// then `reveal_done` ends the welcome. When that opened the quick start
// page and myArc isn't the default browser, a toast offers to make it so.
// Replay, from Settings > More, starts the welcome again in this window. Unless
// Reduce Motion is on, the welcome arrives through WelcomeIntro with
// WelcomeSound: the window becomes a centred 16:10 frame, three quarters of the
// visible area where that fits and at most 1440 pt wide, on the main display on
// first run and on its own on Replay. The sound, the desktop dim and a blob
// start together, the blob grows into the window and the welcome plays, all on
// welcome_timeline.h's times. The sound and the dim stay under the welcome and
// fade out together once a button is pressed or the welcome closes. UI sequence
// only.
//
// With test hooks, --myarc-test-onboarding-event=skip_tour, start_browsing
// or import presses that button (Esc for skip_tour; import imports from Arc)
// a second after the welcome shows, or
// --myarc-test-onboarding-event-delay=<ms> after it, and an import's reveal
// then follows without Let's go.
// --myarc-test-onboarding-import=<file> imports that export instead of
// asking for one, pressing Import in the preview.
// --myarc-test-onboarding-hold keeps the welcome at the reveal after the
// crossfade, so a capture can kill the browser there.
// --myarc-test-onboarding-show-delay=<ms> holds the welcome back that long,
// --myarc-test-reduce-motion plays it as Reduce Motion does and
// --myarc-test-mute-sound keeps it silent.
// --myarc-test-replay-intro=<ms> runs PlayIntro() that long after the window
// opens. With
// --myarc-test-onboarding, the reveal logs its length and frame gaps.
class OnboardingController final : public views::ViewObserver {
 public:
  // `host` holds the welcome, which covers it, and `area` is the window's
  // page area; both must outlive this. `restore_focus` gives focus back to
  // the window once the welcome closes.
  // `settle_rows` runs the sidebar's row settle after the delay it gets and
  // returns how long until its last row lands. `select_space` shows a Space
  // in the window.
  using SettleRowsCallback =
      base::RepeatingCallback<base::TimeDelta(base::TimeDelta delay)>;
  using SelectSpaceCallback = base::RepeatingCallback<void(uint64_t space)>;
  OnboardingController(Profile& profile,
                       views::View& host,
                       views::View& area,
                       base::RepeatingClosure restore_focus,
                       SettleRowsCallback settle_rows,
                       SelectSpaceCallback select_space);
  OnboardingController(const OnboardingController&) = delete;
  OnboardingController& operator=(const OnboardingController&) = delete;
  ~OnboardingController() override;

  // Shows or ends the welcome as the saved record says. Call whenever the
  // window's workspace changes; the first load decides the record.
  void Refresh();

  // Settings > More > Welcome > Replay: resets the record with the replay
  // rule, which keeps the import receipt, and shows the welcome in this
  // window. Never imports on its own.
  void Replay();
  // Replay for a window with no welcome, such as Incognito: only resets the
  // record, so the next regular window shows the welcome.
  static void ReplayRecord();

  // Ctrl+Option+Cmd+A, a hidden extra: plays the welcome's whole arrival
  // again in this window, sound included, without touching the record.
  // Esc, any click or any of its buttons closes it and the dim lifts. Only
  // when the welcome isn't showing.
  void PlayIntro();

  // True while any part of the welcome shows, or the saved record hasn't
  // finished, so launch leaves the command bar to the welcome.
  bool Active() const;

  // views::ViewObserver:
  void OnViewBoundsChanged(views::View* observed_view) override;
  void OnViewIsDeleting(views::View* observed_view) override;

 private:
  void ShowWelcome(bool offers_import);
  void StartWelcome(bool replay);
  void CloseWelcome();
  // Gives focus back to the window if the sheet holds it.
  void ReleaseFocus();
  void OnAction(WelcomeView::Action action);
  void OnImportDone(const ArcImportOutcome& outcome);
  // Crossfades the welcome to the theme of `space`, then runs the reveal.
  void ShowImported(uint64_t space);
  void OpenImport();
  // The picker's Import button: imports from `kind` through the record's
  // import step.
  void ImportFrom(foundation::BrowserImportKind kind);
  // The CLI card's Install: the installer Settings > Advanced uses.
  void InstallCli();
  void OnReportClosed();
  // The welcome fades away while the rows settle, then FinishReveal feeds
  // `reveal_done`.
  void StartReveal();
  void FinishReveal();
  // Feeds `event` to the saved record and, when the welcome ends on a fresh
  // workspace, opens or drops the quick start page (onboarding::quick_start).
  foundation::OnboardingTransition Feed(
      PrefService& local_state,
      const foundation::OnboardingEvent& event);
  // Runs the effect of a saved transition.
  void Run(const foundation::OnboardingTransition& transition);
  // Shows the default browser toast unless myArc is the default already.
  void OnDefaultState(bool is_default);
  void PressForTest();
  // Ends PlayIntro()'s welcome: the dim and the sound fade out at once and
  // the screen fades before the view goes.
  void EndShowcase();

  const raw_ptr<Profile> profile_;
  raw_ptr<views::View> host_;
  raw_ptr<views::View> area_;
  const base::RepeatingClosure restore_focus_;
  const SettleRowsCallback settle_rows_;
  const SelectSpaceCallback select_space_;
  raw_ptr<WelcomeView> sheet_ = nullptr;
  // The desktop dim and blob, from the welcome's arrival until a press or
  // CloseWelcome drops it, which fades the dim out. It never drops itself.
  std::unique_ptr<WelcomeIntro> intro_;
  // The welcome's sound, Mac only. Dropping it fades it out.
  std::unique_ptr<WelcomeSound> sound_;
  // Replay is showing the welcome: the window keeps its size and display.
  bool replaying_ = false;
  // The welcome shows only for PlayIntro(), so its buttons change nothing.
  bool showcase_ = false;
  bool importing_ = false;
  foundation::BrowserImportKind importing_kind_ =
      foundation::BrowserImportKind::Arc;
  // The browser the committed import came from, for the Import card.
  std::u16string imported_from_;
  // An import landed and the welcome holds its theme until Let's go, or Esc,
  // starts the reveal the record is at.
  bool awaiting_go_ = false;
  // The welcome crossfades to the imported theme; the reveal follows.
  bool recolouring_ = false;
  // The import's report shows; the reveal waits for it to close.
  bool report_open_ = false;
  bool revealing_ = false;
  base::OneShotTimer reveal_timer_;
  base::TimeTicks reveal_start_;
  // Counts the reveal's frames for the test log.
  std::unique_ptr<RevealFrames> reveal_frames_;
  // The quick start page opened: the toast offers to make myArc the default
  // once the welcome has gone.
  bool offer_default_ = false;
  [[maybe_unused]] bool test_event_scheduled_ = false;
  [[maybe_unused]] bool test_show_delayed_ = false;
  base::ScopedObservation<views::View, views::ViewObserver> area_observation_{
      this};
  base::WeakPtrFactory<OnboardingController> weak_factory_{this};
};

}  // namespace myarc

#endif  // MYARC_ONBOARDING_CONTROLLER_H_
