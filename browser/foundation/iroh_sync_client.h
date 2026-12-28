#ifndef MYARC_IROH_SYNC_CLIENT_H_
#define MYARC_IROH_SYNC_CLIENT_H_

#include <cstdint>
#include <map>
#include <string>
#include <string_view>
#include <vector>

#include "base/files/file_path.h"
#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/weak_ptr.h"
#include "base/observer_list.h"
#include "base/observer_list_types.h"
#include "base/sequence_checker.h"
#include "base/threading/sequence_bound.h"
#include "base/time/time.h"
#include "base/timer/timer.h"
#include "base/types/expected.h"
#include "base/values.h"

namespace myarc {

// One Profile's Direct Sync: runs the `myarc-sync` helper, which keeps an
// iroh document in step with the user's other devices, and speaks its
// JSON-lines protocol (.rex/iroh-sync-protocol.md) over stdin and stdout.
//
// UI sequence only. The helper and its pipes live on a sequence of their own.
// Nothing runs, and so no socket is open, before Start or after Stop. Whatever
// the helper reports comes from other devices and is untrusted.
class IrohSyncClient {
 public:
  enum class State {
    kOff,
    kStarting,
    kIdle,
    kSyncing,
    kSynced,
    kOffline,
    kError,
  };

  struct Device {
    std::string id;
    std::string name;
    // "macos" or "linux".
    std::string os;
    bool is_self = false;
  };

  struct Status {
    State state = State::kOff;
    std::vector<Device> devices;
    base::Time last_sync;
    // Why `state` is kError, for the user.
    std::string error;
  };

  class Observer : public base::CheckedObserver {
   public:
    virtual void OnSyncStatusChanged() {}
    // The helper has a document open, so pushes and tickets work. Runs again
    // after a restart and after Leave.
    virtual void OnSyncReady() {}
    // Another device's workspace mirror or settings.
    virtual void OnRemoteWorkspace(std::string json) {}
    virtual void OnRemoteSettings(std::string json) {}
  };

  // `error` is empty on success, else a message for the user.
  using DoneCallback = base::OnceCallback<void(const std::string& error)>;
  using TicketCallback =
      base::OnceCallback<void(base::expected<std::string, std::string>)>;

  // Largest line, and so largest document, sent or taken.
  static constexpr size_t kMaxLineBytes = 8 * 1024 * 1024;

  // The helper keeps its keys and documents in `data_dir`.
  explicit IrohSyncClient(base::FilePath data_dir);
  IrohSyncClient(const IrohSyncClient&) = delete;
  IrohSyncClient& operator=(const IrohSyncClient&) = delete;
  // Stops the helper without waiting for it.
  ~IrohSyncClient();

  void AddObserver(Observer* observer);
  void RemoveObserver(Observer* observer);

  // Starts the helper, which restarts by itself when it crashes. An empty
  // `relay_url` uses iroh's default relays.
  void Start(const std::string& relay_url);
  void Stop();

  // Whether pushes and tickets work now.
  bool ready() const { return ready_; }
  const Status& status() const { return status_; }

  // A ticket lets whoever has it read and write this Profile's sync document.
  void ExportTicket(TicketCallback callback);
  void JoinTicket(std::string_view ticket, DoneCallback callback);
  void PushWorkspace(const std::string& json,
                     DoneCallback callback = base::DoNothing());
  void PushSettings(const std::string& json,
                    DoneCallback callback = base::DoNothing());
  void SyncNow();
  // Leaves the devices this one syncs with, then opens a document of its own.
  void Leave(DoneCallback callback);

 private:
  class Core;
  using Reply = base::expected<base::DictValue, std::string>;
  using ReplyCallback = base::OnceCallback<void(Reply)>;

  void Launch();
  void OpenDocument();
  void OnOpened(Reply reply);
  void OnLeft(DoneCallback callback, Reply reply);
  void Send(std::string_view command,
            base::DictValue fields,
            ReplyCallback callback);
  void OnReplyTimeout(int generation, int id);
  // `generation` tells the helper that reports from one stopped before.
  void OnEvent(int generation, base::DictValue event);
  void OnStatusEvent(const base::DictValue& event);
  void OnExited(int generation, bool missing);
  void FailPending(const std::string& error);
  void SetError(std::string error);
  void NotifyStatus();

  const base::FilePath data_dir_;
  std::string relay_url_;
  bool wanted_ = false;
  bool running_ = false;
  bool ready_ = false;
  int generation_ = 0;
  int next_id_ = 0;
  int restarts_ = 0;
  base::TimeTicks launched_;
  base::OneShotTimer restart_timer_;
  Status status_;
  std::map<int, ReplyCallback> pending_;
  base::ObserverList<Observer> observers_;
  // Made by the first Start.
  base::SequenceBound<Core> core_;
  SEQUENCE_CHECKER(sequence_checker_);
  base::WeakPtrFactory<IrohSyncClient> weak_factory_{this};
};

}  // namespace myarc

#endif  // MYARC_IROH_SYNC_CLIENT_H_
