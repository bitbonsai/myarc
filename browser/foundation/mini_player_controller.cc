#include "myarc/mini_player_controller.h"

#include <algorithm>
#include <optional>
#include <set>
#include <utility>
#include <vector>

#include "base/functional/bind.h"
#include "base/task/sequenced_task_runner.h"
#include "chrome/browser/picture_in_picture/auto_picture_in_picture_tab_helper.h"
#include "chrome/browser/picture_in_picture/picture_in_picture_window_manager.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/favicon_status.h"
#include "content/public/browser/media_player_id.h"
#include "content/public/browser/media_session.h"
#include "content/public/browser/media_session_service.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/navigation_entry.h"
#include "content/public/browser/web_contents.h"
#include "content/public/browser/web_contents_observer.h"
#include "mojo/public/cpp/bindings/receiver.h"
#include "myarc/browser_workspace_adapter.h"
#include "myarc/mini_player_playback.h"
#include "services/media_session/public/mojom/media_session.mojom.h"

namespace myarc {
namespace {
using Action = media_session::mojom::MediaSessionAction;
using Info = media_session::mojom::MediaSessionInfo;
using Session = content::MediaSession;
using Observer = media_session::mojom::MediaSessionObserver;
using PlayerId = content::MediaPlayerId;
}  // namespace

class MiniPlayerController::Source final : public content::WebContentsObserver,
                                           public Observer {
 public:
  Source(MiniPlayerController& owner, content::WebContents* page)
      : WebContentsObserver(page), owner_(owner) {
    Attach();
  }

  ~Source() override {
    if (auto* helper =
            AutoPictureInPictureTabHelper::FromWebContents(web_contents())) {
      helper->SetMyarcVisibility(false, {});
    }
  }

  void SetVisibility(bool swapped_out, bool blank) {
    auto* helper =
        AutoPictureInPictureTabHelper::FromWebContents(web_contents());
    if (!helper) {
      return;
    }
    base::RepeatingClosure reveal;
    if (blank && web_contents()) {
      reveal = base::BindRepeating(&Source::Perform, weak_factory_.GetWeakPtr(),
                                   Item(), PlayerAction::kReveal);
    }
    helper->SetMyarcVisibility(swapped_out, std::move(reveal));
  }

  auto Rank(bool foreground) const {
    return playback_.Rank(foreground || !web_contents() || !Item());
  }

  MiniPlayerState Model() {
    MiniPlayerState state;
    auto* page = web_contents();
    auto* session = Session::GetIfExists(page);
    if (!session) {
      return state;
    }
    const auto info = session->GetMediaSessionInfoSync();
    const auto actions = session->GetMediaSessionActionsSync();
    const auto can = [&](Action action) {
      return std::ranges::contains(actions, action);
    };
    if (!info->hide_metadata) {
      state.title = session->GetMediaSessionMetadata().title;
      if (state.title.empty()) {
        state.title = page->GetTitle();
      }
      if (auto* entry = page->GetController().GetLastCommittedEntry();
          entry && entry->GetFavicon().valid) {
        state.icon = entry->GetFavicon().image;
      }
    }
    if (state.title.empty()) {
      state.title = info->hide_metadata ? u"Private media" : u"Playing media";
    }
    state.muted = page->IsAudioMuted();
    state.playing = playback_.playing;
    state.previous = info->is_controllable && can(Action::kPreviousTrack);
    state.next = info->is_controllable && can(Action::kNextTrack);
    state.can_toggle = info->is_controllable &&
                       can(state.playing ? Action::kPause : Action::kPlay);
    auto* manager = PictureInPictureWindowManager::GetInstance();
    state.in_pip = manager->GetWebContents() == page &&
                   (page->HasPictureInPictureVideo() ||
                    page->HasPictureInPictureDocument());
    state.can_pip = state.in_pip ? can(Action::kExitPictureInPicture)
                                 : !manager->GetWebContents() &&
                                       !manager->IsPictureInPictureDisabled() &&
                                       can(Action::kEnterPictureInPicture);
    state.perform = base::BindRepeating(&Source::Perform,
                                        weak_factory_.GetWeakPtr(), Item());
    return state;
  }

 private:
  uint64_t Item() const {
    return BrowserWorkspaceAdapter::ItemIdForContents(*web_contents());
  }

  void Perform(uint64_t item, PlayerAction action) {
    auto* page = web_contents();
    if (!page || page->IsBeingDestroyed() || owner_->swapped_out_ ||
        !owner_->workspace_->ready() || !item || item != Item() ||
        owner_->tabs_->GetIndexOfWebContents(page) == TabStripModel::kNoTab) {
      return;
    }
    if (action == PlayerAction::kReveal) {
      owner_->workspace_->ActivateItem(item);
      return;
    }
    if (owner_->workspace_->DisplayedContents() &&
        std::ranges::contains(owner_->tabs_->GetForegroundTabs(), page,
                              &tabs::TabInterface::GetContents)) {
      return;
    }
    auto* session = Session::GetIfExists(page);
    if (!session || playback_.dismissed) {
      return;
    }
    const auto state = Model();
    switch (action) {
      case PlayerAction::kPrevious:
        if (state.previous) {
          session->PreviousTrack();
        }
        break;
      case PlayerAction::kNext:
        if (state.next) {
          session->NextTrack();
        }
        break;
      case PlayerAction::kToggle:
        if (state.can_toggle) {
          if (state.playing) {
            session->Suspend(Session::SuspendType::kUI);
          } else {
            session->Resume(Session::SuspendType::kUI);
          }
        }
        break;
      case PlayerAction::kMute:
        page->SetAudioMuted(!state.muted);
        break;
      case PlayerAction::kPip:
        if (state.can_pip) {
          if (state.in_pip) {
            session->ExitPictureInPicture();
          } else {
            session->EnterPictureInPicture();
          }
        }
        break;
      case PlayerAction::kClose:
        playback_.dismissed = true;
        owner_->ScheduleUpdate();
        if (state.muted && !state.can_toggle) {
          content::PauseMutedMediaPlayers(*page);
        } else if (state.playing) {
          session->Suspend(Session::SuspendType::kUI);
        }
        break;
      case PlayerAction::kReveal:
        break;
    }
  }

  void Attach() {
    if (auto* session = Session::GetIfExists(web_contents())) {
      MediaSessionCreated(session);
    }
  }

  void Reset() {
    weak_factory_.InvalidateWeakPtrs();
    receiver_.reset();
    playback_ = {};
    playing_ids_.clear();
    owner_->ScheduleUpdate();
  }

  void PrimaryPageChanged(content::Page&) override {
    Reset();
    Attach();
  }
  void PrimaryMainFrameRenderProcessGone(base::TerminationStatus) override {
    Reset();
  }
  void WebContentsDestroyed() override { Reset(); }
  void DidUpdateAudioMutingState(bool) override { owner_->ScheduleUpdate(); }
  void MediaPictureInPictureChanged(bool) override { owner_->ScheduleUpdate(); }
  void MediaStartedPlaying(const MediaPlayerInfo&,
                           const PlayerId& id) override {
    playing_ids_.insert(id);
    if (web_contents()->IsAudioMuted() && playback_.started &&
        !playback_.playing) {
      playback_.Update(true, true, true, owner_->sequence_);
      owner_->ScheduleUpdate();
    }
  }
  void MediaStoppedPlaying(const MediaPlayerInfo&,
                           const PlayerId& id,
                           MediaStoppedReason reason) override {
    playing_ids_.erase(id);
    if (playing_ids_.empty()) {
      if (reason == MediaStoppedReason::kReachedEndOfStream) {
        playback_ = {};
      } else if (web_contents()->IsAudioMuted()) {
        playback_.playing = false;
      }
      owner_->ScheduleUpdate();
    }
  }
  void MediaSessionCreated(Session* session) override {
    receiver_.reset();
    session->AddObserver(receiver_.BindNewPipeAndPassRemote());
  }
  void MediaSessionInfoChanged(
      media_session::mojom::MediaSessionInfoPtr info) override {
    playback_.Update(
        info->playback_state ==
            media_session::mojom::MediaPlaybackState::kPlaying,
        info->is_controllable && info->state != Info::SessionState::kInactive,
        web_contents()->IsAudioMuted(), owner_->sequence_);
    owner_->ScheduleUpdate();
  }
  void MediaSessionMetadataChanged(
      const std::optional<media_session::MediaMetadata>&) override {
    owner_->ScheduleUpdate();
  }
  void MediaSessionActionsChanged(const std::vector<Action>&) override {
    owner_->ScheduleUpdate();
  }
  void MediaSessionImagesChanged(
      const base::flat_map<media_session::mojom::MediaSessionImageType,
                           std::vector<media_session::MediaImage>>&) override {}
  void MediaSessionPositionChanged(
      const std::optional<media_session::MediaPosition>&) override {}

  const raw_ref<MiniPlayerController> owner_;
  MiniPlayerPlayback playback_;
  std::set<PlayerId> playing_ids_;
  mojo::Receiver<Observer> receiver_{this};
  base::WeakPtrFactory<Source> weak_factory_{this};
};

MiniPlayerController::MiniPlayerController(BrowserWorkspaceAdapter& workspace,
                                           TabStripModel& tabs)
    : workspace_(workspace), tabs_(tabs) {
  for (auto* tab : tabs) {
    Watch(tab->GetContents());
  }
}

MiniPlayerController::~MiniPlayerController() = default;

void MiniPlayerController::Watch(content::WebContents* page) {
  auto& source = sources_[page];
  source = std::make_unique<Source>(*this, page);
  if (swapped_out_) {
    source->SetVisibility(true, false);
  }
}

void MiniPlayerController::TabsChanged(const TabStripModelChange& change) {
  if (change.type() == TabStripModelChange::kInserted) {
    for (const auto& added : change.GetInsert()->contents) {
      Watch(added.contents);
    }
  } else if (change.type() == TabStripModelChange::kRemoved) {
    for (const auto& removed : change.GetRemove()->contents) {
      sources_.erase(removed.contents);
    }
  } else if (change.type() == TabStripModelChange::kReplaced) {
    sources_.erase(change.GetReplace()->old_contents);
    Watch(change.GetReplace()->new_contents);
  }
  ScheduleUpdate();
}

void MiniPlayerController::SetUpdate(PlayerUpdate update) {
  update_ = std::move(update);
  ScheduleUpdate();
}

void MiniPlayerController::WorkspaceChanged(bool swapped_out) {
  const bool ready = workspace_->ready();
  const bool blank = ready && !workspace_->DisplayedContents();
  const bool hidden = swapped_out || !ready;
  if (hidden || blank || swapped_out_ || blank_) {
    swapped_out_ = hidden;
    blank_ = blank;
    const auto visible = tabs_->GetForegroundTabs();
    for (const auto& [page, source] : sources_) {
      source->SetVisibility(
          hidden,
          blank && std::ranges::contains(visible, page,
                                         &tabs::TabInterface::GetContents));
    }
  }
  ScheduleUpdate();
}

void MiniPlayerController::ScheduleUpdate() {
  if (scheduled_) {
    return;
  }
  scheduled_ = true;
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, base::BindOnce(&MiniPlayerController::Refresh,
                                weak_factory_.GetWeakPtr()));
}

void MiniPlayerController::Refresh() {
  scheduled_ = false;
  if (!update_) {
    return;
  }
  Source* best = nullptr;
  if (!swapped_out_ && workspace_->ready()) {
    const auto visible = tabs_->GetForegroundTabs();
    std::pair<bool, uint64_t> rank;
    for (const auto& [page, source] : sources_) {
      auto candidate = source->Rank(
          !blank_ && std::ranges::contains(visible, page,
                                           &tabs::TabInterface::GetContents));
      if (candidate > rank) {
        best = source.get();
        rank = candidate;
      }
    }
  }
  update_.Run(best ? best->Model() : MiniPlayerState());
}

}  // namespace myarc
