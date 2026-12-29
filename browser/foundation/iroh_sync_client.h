#ifndef MYARC_IROH_SYNC_CLIENT_H_
#define MYARC_IROH_SYNC_CLIENT_H_

#include <cstdint>
#include <map>
#include <optional>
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

// The browser's Direct Sync: runs the `myarc-sync` helper, which keeps an iroh
// document in step with the user's other devices, and speaks its JSON-lines
// protocol, version 3 (.rex/iroh-sync-protocol.md), over stdin and stdout. The
// document holds every Profile; DirectSyncManager says which is which.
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
    // Its workspace replaced the others' when they paired. Older helpers don't
    // say.
    bool is_main = false;
  };

  // A myArc device on this network that this one doesn't sync with yet.
  struct NearbyDevice {
    std::string node_id;
    std::string name;
    // "macos" or "linux".
    std::string os;
  };

  struct Status {
    State state = State::kOff;
    std::vector<Device> devices;
    std::vector<NearbyDevice> nearby;
    base::Time last_sync;
    // Why `state` is kError, for the user.
    std::string error;
  };

  // Whose Profiles count when two devices pair, as this device sees it.
  enum class PairMode {
    // Both: Profiles merge.
    kMerge,
    // This device's, which replace the other one's.
    kPreferSelf,
    // The other device's, which replace this one's.
    kPreferPeer,
  };

  // What this device has to do now that it paired.
  struct Paired {
    enum class InitialSync { kMerge, kSendAuthoritative, kReceiveAuthoritative };
    InitialSync initial_sync = InitialSync::kMerge;
    // Marks what the main device sends, unless both merge.
    int64_t replace_epoch = 0;
    // This device joined the other one's document, not the reverse.
    bool joined = false;
  };

  // A Profile's workspace or settings as the document holds them.
  struct Document {
    std::string profile_key;
    std::string profile_name;
    // Above 0, the main device of that pairing sent this.
    int64_t replace_epoch = 0;
    std::string json;
  };

  // Two devices about to pair. Both show `code`, and each user confirms that
  // the other screen shows the same one.
  struct PairRequest {
    std::string session_id;
    std::string peer_node_id;
    std::string peer_name;
    std::string peer_os;
    // Six digits, such as "482 917".
    std::string code;
    PairMode mode = PairMode::kMerge;
    // The other device asked.
    bool incoming = false;
    // Confirmed here; the other device has yet to.
    bool accepted = false;
  };

  // A short code to type on a device that isn't nearby.
  struct PairCode {
    std::string code;
    base::TimeDelta expires_in;
  };

  class Observer : public base::CheckedObserver {
   public:
    // Also runs when what the pairing accessors below report changes.
    virtual void OnSyncStatusChanged() {}
    // This device and another one now share a document. Runs before the
    // callback of JoinWithCode.
    virtual void OnPaired(const Paired& paired) {}
    // The helper has a document open, so pushes and tickets work. Runs again
    // after a restart and after Leave.
    virtual void OnSyncReady() {}
    // Another device's workspace mirror or settings. The key and the name are
    // short and printable, and otherwise unchecked.
    virtual void OnRemoteWorkspace(Document document) {}
    virtual void OnRemoteSettings(Document document) {}
  };

  // `error` is empty on success, else a message for the user.
  using DoneCallback = base::OnceCallback<void(const std::string& error)>;
  using TicketCallback =
      base::OnceCallback<void(base::expected<std::string, std::string>)>;
  using PairCodeCallback =
      base::OnceCallback<void(base::expected<PairCode, std::string>)>;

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

  // A ticket lets whoever has it read and write this browser's sync document.
  void ExportTicket(TicketCallback callback);
  void JoinTicket(std::string_view ticket, DoneCallback callback);

  // Asks a device in `status().nearby` to pair. The callback says whether it
  // could be asked; pair_request() follows once both have a code to compare.
  void PairNearbyDevice(std::string_view node_id,
                        PairMode mode,
                        DoneCallback callback);
  // Answers pair_request(). Accepting pairs once the other user does too.
  void RespondToPairRequest(std::string_view session_id,
                            bool accept,
                            DoneCallback callback);
  // The pairing to confirm or waiting for the other device, or null.
  const PairRequest* pair_request() const;
  // The nearby device being asked, until pair_request() has it; else empty.
  const std::string& pairing_with() const { return pairing_with_; }
  // Why the last pairing ended without a pair, for the user. Clears itself
  // after a few seconds.
  const std::string& pair_error() const { return pair_error_; }

  // Makes a code that lets one device pair with JoinWithCode, in place of the
  // one before.
  void StartCodePair(PairCodeCallback callback);
  void CancelCodePair();
  // Pairs with the device that shows this code. Takes a ticket too, which can
  // only merge.
  void JoinWithCode(std::string_view code_or_ticket,
                    PairMode mode,
                    DoneCallback callback);

  void PushWorkspace(const Document& document,
                     DoneCallback callback = base::DoNothing());
  void PushSettings(const Document& document,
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
  void Push(std::string_view command,
            const Document& document,
            DoneCallback callback);
  void OnJoined(DoneCallback callback, Reply reply);
  void OnReplyTimeout(int generation, int id);
  // `generation` tells the helper that reports from one stopped before.
  void OnEvent(int generation, base::DictValue event);
  void OnStatusEvent(const base::DictValue& event);
  void OnPairRequestEvent(const base::DictValue& event);
  void OnPairResultEvent(const base::DictValue& event);
  void OnPairAsked(std::string node_id, DoneCallback callback, Reply reply);
  void OnPairAnswered(std::string session_id,
                      DoneCallback callback,
                      Reply reply);
  // Drops the pairing in progress and shows `error` for a while, if any.
  void EndPairing(std::string error);
  void OnPairTimer();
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
  // One pairing at a time. A declined one stays, hidden, until its result.
  std::optional<PairRequest> pair_request_;
  bool pair_declined_ = false;
  std::string pairing_with_;
  std::string pairing_session_;
  // JoinWithCode or JoinTicket awaits its reply, which says how it ended.
  bool joining_ = false;
  std::string pair_error_;
  // Ends a pairing the helper never finished, then clears `pair_error_`.
  base::OneShotTimer pair_timer_;
  base::ObserverList<Observer> observers_;
  // Made by the first Start.
  base::SequenceBound<Core> core_;
  SEQUENCE_CHECKER(sequence_checker_);
  base::WeakPtrFactory<IrohSyncClient> weak_factory_{this};
};

}  // namespace myarc

#endif  // MYARC_IROH_SYNC_CLIENT_H_
