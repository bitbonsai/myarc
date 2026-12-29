#include "myarc/iroh_sync_client.h"

#include <errno.h>
#include <unistd.h>

#include <algorithm>
#include <array>
#include <cstdlib>
#include <memory>
#include <optional>
#include <utility>

#include "base/containers/circular_deque.h"
#include "base/files/file_descriptor_watcher_posix.h"
#include "base/files/file_util.h"
#include "base/files/scoped_file.h"
#include "base/functional/bind.h"
#include "base/json/json_reader.h"
#include "base/json/json_writer.h"
#include "base/location.h"
#include "base/logging.h"
#include "base/path_service.h"
#include "base/posix/eintr_wrapper.h"
#include "base/process/kill.h"
#include "base/process/launch.h"
#include "base/process/process.h"
#include "base/strings/strcat.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/string_util.h"
#include "base/task/bind_post_task.h"
#include "base/task/thread_pool.h"
#include "build/build_config.h"

#if BUILDFLAG(IS_MAC)
#include "base/apple/bundle_locations.h"
#endif

namespace myarc {

namespace {

// Nesting of a status event, the deepest line.
constexpr size_t kMaxJsonDepth = 8;
// Lines waiting for a helper that doesn't read them.
constexpr size_t kMaxQueuedBytes = 4 * IrohSyncClient::kMaxLineBytes;
constexpr size_t kMaxTicketBytes = 16 * 1024;
constexpr size_t kMaxDevices = 32;
constexpr size_t kMaxNameBytes = 64;
constexpr size_t kMaxErrorBytes = 240;
constexpr size_t kMaxSessionBytes = 128;
constexpr size_t kMaxPairCodeBytes = 64;
// The session of a pairing by code, as its host hears of it.
constexpr char kCodeSessionPrefix[] = "code-";
// One past the longest key, so one cut here never passes for a key.
constexpr size_t kMaxKeyBytes = 65;
// Exact in a JSON number.
constexpr double kMaxEpoch = 9007199254740991.0;
constexpr base::TimeDelta kReplyTimeout = base::Seconds(60);
// How long the helper gives both users to answer, unless it says otherwise,
// and how much later this gives up on hearing from it.
constexpr base::TimeDelta kPairTimeout = base::Seconds(60);
constexpr base::TimeDelta kPairGrace = base::Seconds(5);
constexpr base::TimeDelta kPairErrorShown = base::Seconds(12);
// The helper exits within 2 s of its stdin closing.
constexpr base::TimeDelta kExitGrace = base::Seconds(3);
constexpr base::TimeDelta kExitPoll = base::Milliseconds(100);
constexpr auto kRestartDelays = std::to_array<base::TimeDelta>(
    {base::Seconds(2), base::Seconds(10), base::Minutes(1), base::Minutes(5)});
// A helper that ran this long didn't crash for the reason it did before.
constexpr base::TimeDelta kStableRun = base::Minutes(1);

constexpr char kProblem[] =
    "Direct Sync ran into a problem. Turn it off and on to try again.";

#if BUILDFLAG(IS_MAC)
constexpr char kOs[] = "macos";
#else
constexpr char kOs[] = "linux";
#endif

// Text from another device or the helper, for one line of UI.
std::string CleanText(std::string_view text, size_t max_bytes) {
  std::string clean;
  for (const char c : text) {
    const auto byte = static_cast<unsigned char>(c);
    clean.push_back(byte < 0x20 || byte == 0x7f ? ' ' : c);
  }
  return std::string(base::TrimWhitespaceASCII(
      base::TruncateUTF8ToByteSize(clean, max_bytes), base::TRIM_ALL));
}

// The field `key` of an event, cleaned, or empty.
std::string TextField(const base::DictValue& dict,
                      std::string_view key,
                      size_t max_bytes = kMaxNameBytes) {
  const std::string* text = dict.FindString(key);
  return text ? CleanText(*text, max_bytes) : std::string();
}

std::string_view ModeName(IrohSyncClient::PairMode mode) {
  switch (mode) {
    case IrohSyncClient::PairMode::kMerge:
      return "merge";
    case IrohSyncClient::PairMode::kPreferSelf:
      return "prefer_self";
    case IrohSyncClient::PairMode::kPreferPeer:
      return "prefer_peer";
  }
}

int64_t EpochField(const base::DictValue& dict) {
  const double epoch = dict.FindDouble("replace_epoch").value_or(0);
  return epoch >= 1 && epoch <= kMaxEpoch ? static_cast<int64_t>(epoch) : 0;
}

// What a pairing's result, or the reply to a join, says to do.
IrohSyncClient::Paired PairedFrom(const base::DictValue& dict, bool joined) {
  using InitialSync = IrohSyncClient::Paired::InitialSync;
  IrohSyncClient::Paired paired{.replace_epoch = EpochField(dict),
                                .joined = joined};
  const std::string* sync = dict.FindString("initial_sync");
  if (sync && *sync == "send_authoritative") {
    paired.initial_sync = InitialSync::kSendAuthoritative;
  } else if (sync && *sync == "receive_authoritative") {
    paired.initial_sync = InitialSync::kReceiveAuthoritative;
  }
  return paired;
}

std::string DeviceNameOr(std::string name) {
  return name.empty() ? "Unnamed device" : name;
}

std::string DeviceName() {
  std::array<char, 256> buffer = {};
  // The last byte stays zero.
  if (gethostname(buffer.data(), buffer.size() - 1) != 0) {
    return "myArc";
  }
  std::string name = CleanText(buffer.data(), kMaxNameBytes);
  if (base::EndsWith(name, ".local")) {
    name.resize(name.size() - std::string_view(".local").size());
  }
  // A leading dash would read as an option.
  return name.empty() || name[0] == '-' ? "myArc" : name;
}

// Blocking. The helper to run, or empty when there is none.
base::FilePath FindHelper() {
  if (const char* env = std::getenv("MYARC_SYNC_BIN"); env && *env) {
    const base::FilePath path(env);
    // A wrong override must not fall back to another binary unnoticed.
    return path.IsAbsolute() && base::PathExists(path) ? path
                                                       : base::FilePath();
  }
  base::FilePath out_dir;
#if BUILDFLAG(IS_MAC)
  const base::FilePath bundle = base::apple::OuterBundlePath();
  const base::FilePath bundled =
      bundle.Append("Contents/Helpers/myarc-sync");
  out_dir = bundle.DirName();
#else
  base::FilePath exe;
  if (!base::PathService::Get(base::FILE_EXE, &exe)) {
    return base::FilePath();
  }
  out_dir = exe.DirName();
  const base::FilePath bundled = out_dir.Append("helpers/myarc-sync");
#endif
  if (base::PathExists(bundled)) {
    return bundled;
  }
  // A build in Chromium's out/<config>, whose src/myarc links to
  // <repo>/browser/foundation.
  if (out_dir.DirName().BaseName().value() == "out") {
    const base::FilePath foundation = base::MakeAbsoluteFilePath(
        out_dir.DirName().DirName().Append("myarc"));
    const base::FilePath built =
        foundation.DirName().DirName().Append("target/release/myarc-sync");
    if (!foundation.empty() && base::PathExists(built)) {
      return built;
    }
  }
  return base::FilePath();
}

}  // namespace

// The helper process and its pipes. Lives on a sequence that may block, but
// reads and writes never do: a helper stuck on its stdout must not keep this
// from reading it.
class IrohSyncClient::Core {
 public:
  using EventCallback = base::RepeatingCallback<void(int, base::DictValue)>;
  using ExitCallback = base::RepeatingCallback<void(int, bool)>;

  Core(base::FilePath data_dir, EventCallback on_event, ExitCallback on_exit)
      : data_dir_(std::move(data_dir)),
        on_event_(std::move(on_event)),
        on_exit_(std::move(on_exit)) {}

  Core(const Core&) = delete;
  Core& operator=(const Core&) = delete;

  ~Core() {
    ClosePipes();
    if (process_.IsValid()) {
      // Its stdin is closed, so it is on its way out.
      base::ThreadPool::PostDelayedTask(
          FROM_HERE, {base::MayBlock(), base::TaskPriority::BEST_EFFORT},
          base::BindOnce(&base::EnsureProcessTerminated, std::move(process_)),
          kExitGrace);
    }
  }

  void Start(int generation, std::string relay_url) {
    generation_ = generation;
    relay_url_ = std::move(relay_url);
    queue_.clear();
    queued_bytes_ = 0;
    if (process_.IsValid()) {
      // The one before still holds the data directory.
      start_after_exit_ = true;
      if (!stopping_) {
        BeginStop();
      }
      return;
    }
    Launch();
  }

  void Stop() {
    start_after_exit_ = false;
    queue_.clear();
    queued_bytes_ = 0;
    if (process_.IsValid() && !stopping_) {
      BeginStop();
    }
  }

  void Send(int generation, std::string line) {
    if (generation != generation_ || (stopping_ && !start_after_exit_)) {
      return;
    }
    if (queued_bytes_ + line.size() > kMaxQueuedBytes) {
      LOG(WARNING) << "Direct Sync's helper doesn't take commands; restarting";
      queue_.clear();
      queued_bytes_ = 0;
      if (!stopping_ && process_.IsValid()) {
        BeginStop();
        on_exit_.Run(generation_, /*missing=*/false);
      }
      return;
    }
    queued_bytes_ += line.size();
    queue_.push_back(std::move(line));
    Write();
  }

 private:
  void Launch() {
    start_after_exit_ = false;
    stopping_ = false;
    const base::FilePath helper = FindHelper();
    if (helper.empty()) {
      LOG(WARNING) << "Direct Sync's helper myarc-sync was not found";
      on_exit_.Run(generation_, /*missing=*/true);
      return;
    }
    base::ScopedFD child_in;
    base::ScopedFD child_out;
    // Close-on-exec, so no other child keeps the helper's stdin open.
    if (!base::CreateDirectory(data_dir_) ||
        !base::SetPosixFilePermissions(data_dir_, 0700) ||
        !base::CreatePipe(&child_in, &stdin_) ||
        !base::CreatePipe(&stdout_, &child_out) ||
        !base::SetCloseOnExec(stdin_.get()) ||
        !base::SetCloseOnExec(stdout_.get()) ||
        !base::SetNonBlocking(stdin_.get()) ||
        !base::SetNonBlocking(stdout_.get())) {
      PLOG(WARNING) << "Direct Sync could not prepare its helper";
      ClosePipes();
      on_exit_.Run(generation_, /*missing=*/false);
      return;
    }
    std::vector<std::string> argv = {
        helper.value(), "--data-dir", data_dir_.value(), "--device-name",
        DeviceName(),   "--os",       kOs};
    if (!relay_url_.empty()) {
      argv.insert(argv.end(), {"--relay-url", relay_url_});
    }
    base::LaunchOptions options;
    options.fds_to_remap = {{child_in.get(), STDIN_FILENO},
                            {child_out.get(), STDOUT_FILENO}};
    process_ = base::LaunchProcess(argv, options);
    if (!process_.IsValid()) {
      ClosePipes();
      on_exit_.Run(generation_, /*missing=*/false);
      return;
    }
    // Unretained: the watchers go before this does.
    read_watcher_ = base::FileDescriptorWatcher::WatchReadable(
        stdout_.get(),
        base::BindRepeating(&Core::Read, base::Unretained(this)));
    Write();
  }

  void ClosePipes() {
    read_watcher_.reset();
    write_watcher_.reset();
    stdin_.reset();
    stdout_.reset();
    buffer_.clear();
    skipping_line_ = false;
    written_ = 0;
  }

  // Closes the helper's stdin, which tells it to exit, and waits for that.
  void BeginStop() {
    stopping_ = true;
    write_watcher_.reset();
    stdin_.reset();
    // A line cut off by the close means nothing to the next helper.
    if (written_ > 0 && !queue_.empty()) {
      queued_bytes_ -= queue_.front().size();
      queue_.pop_front();
    }
    written_ = 0;
    stop_began_ = base::TimeTicks::Now();
    exit_timer_.Start(FROM_HERE, kExitPoll,
                      base::BindRepeating(&Core::CheckExit,
                                          base::Unretained(this)));
  }

  void CheckExit() {
    if (!process_.WaitForExitWithTimeout(base::TimeDelta(), nullptr)) {
      if (base::TimeTicks::Now() - stop_began_ > kExitGrace) {
        process_.Terminate(/*exit_code=*/1, /*wait=*/false);
      }
      return;
    }
    exit_timer_.Stop();
    process_.Close();
    ClosePipes();
    stopping_ = false;
    if (start_after_exit_) {
      Launch();
    }
  }

  void Write() {
    if (!stdin_.is_valid() || write_watcher_) {
      return;
    }
    while (!queue_.empty()) {
      const std::string& line = queue_.front();
      const auto rest = std::string_view(line).substr(written_);
      const ssize_t count =
          HANDLE_EINTR(write(stdin_.get(), rest.data(), rest.size()));
      if (count < 0) {
        if (errno == EAGAIN || errno == EWOULDBLOCK) {
          write_watcher_ = base::FileDescriptorWatcher::WatchWritable(
              stdin_.get(), base::BindRepeating(&Core::OnWritable,
                                                base::Unretained(this)));
        }
        // Otherwise the helper is gone, which its stdout reports.
        return;
      }
      written_ += static_cast<size_t>(count);
      if (written_ == line.size()) {
        queued_bytes_ -= line.size();
        queue_.pop_front();
        written_ = 0;
      }
    }
  }

  void OnWritable() {
    write_watcher_.reset();
    Write();
  }

  void Read() {
    std::array<char, 64 * 1024> chunk;
    // Bounded, so commands get their turn.
    for (int i = 0; i < 32; ++i) {
      const ssize_t count =
          HANDLE_EINTR(read(stdout_.get(), chunk.data(), chunk.size()));
      if (count < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) {
        return;
      }
      if (count <= 0) {
        OnStdoutClosed();
        return;
      }
      if (!stopping_) {
        TakeChunk(
            std::string_view(chunk.data(), static_cast<size_t>(count)));
      }
    }
  }

  void OnStdoutClosed() {
    read_watcher_.reset();
    if (!stopping_) {
      BeginStop();
      on_exit_.Run(generation_, /*missing=*/false);
    }
  }

  void TakeChunk(std::string_view chunk) {
    while (!chunk.empty()) {
      const size_t end = chunk.find('\n');
      const std::string_view part = chunk.substr(0, end);
      if (!skipping_line_ && buffer_.size() + part.size() > kMaxLineBytes) {
        LOG(WARNING) << "Direct Sync skipped a line over " << kMaxLineBytes
                     << " bytes";
        skipping_line_ = true;
        buffer_ = std::string();
        on_event_.Run(
            generation_,
            base::DictValue()
                .Set("type", "error")
                .Set("message",
                     "Another device sent more than Direct Sync can take."));
      }
      if (!skipping_line_) {
        buffer_.append(part);
      }
      if (end == std::string_view::npos) {
        return;
      }
      if (!skipping_line_) {
        TakeLine(std::exchange(buffer_, std::string()));
      }
      skipping_line_ = false;
      chunk.remove_prefix(end + 1);
    }
  }

  void TakeLine(const std::string& line) {
    if (line.empty()) {
      return;
    }
    std::optional<base::DictValue> event =
        base::JSONReader::ReadDict(line, base::JSON_PARSE_RFC, kMaxJsonDepth);
    if (!event) {
      // Its content may hold a ticket or a workspace.
      LOG(WARNING) << "Direct Sync's helper wrote a line that is not JSON";
      return;
    }
    on_event_.Run(generation_, std::move(*event));
  }

  const base::FilePath data_dir_;
  const EventCallback on_event_;
  const ExitCallback on_exit_;
  int generation_ = 0;
  std::string relay_url_;

  base::Process process_;
  // The helper was told to exit and has not yet.
  bool stopping_ = false;
  bool start_after_exit_ = false;
  base::TimeTicks stop_began_;
  base::RepeatingTimer exit_timer_;

  base::ScopedFD stdin_;
  base::ScopedFD stdout_;
  // After the descriptors, which must outlive them.
  std::unique_ptr<base::FileDescriptorWatcher::Controller> read_watcher_;
  std::unique_ptr<base::FileDescriptorWatcher::Controller> write_watcher_;
  std::string buffer_;
  bool skipping_line_ = false;
  base::circular_deque<std::string> queue_;
  size_t queued_bytes_ = 0;
  // How much of the queue's first line went out.
  size_t written_ = 0;
};

IrohSyncClient::IrohSyncClient(base::FilePath data_dir)
    : data_dir_(std::move(data_dir)) {}

IrohSyncClient::~IrohSyncClient() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
}

void IrohSyncClient::AddObserver(Observer* observer) {
  observers_.AddObserver(observer);
}

void IrohSyncClient::RemoveObserver(Observer* observer) {
  observers_.RemoveObserver(observer);
}

void IrohSyncClient::Start(const std::string& relay_url) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (wanted_) {
    return;
  }
  wanted_ = true;
  relay_url_ = relay_url;
  restarts_ = 0;
  if (!core_) {
    core_ = base::SequenceBound<Core>(
        base::ThreadPool::CreateSequencedTaskRunner(
            {base::MayBlock(), base::TaskPriority::USER_VISIBLE,
             base::TaskShutdownBehavior::SKIP_ON_SHUTDOWN}),
        data_dir_,
        base::BindPostTaskToCurrentDefault(base::BindRepeating(
            &IrohSyncClient::OnEvent, weak_factory_.GetWeakPtr())),
        base::BindPostTaskToCurrentDefault(base::BindRepeating(
            &IrohSyncClient::OnExited, weak_factory_.GetWeakPtr())));
  }
  Launch();
}

void IrohSyncClient::Stop() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (!wanted_) {
    return;
  }
  wanted_ = false;
  running_ = false;
  ready_ = false;
  ++generation_;
  restart_timer_.Stop();
  core_.AsyncCall(&Core::Stop);
  status_ = Status();
  EndPairing(std::string());
  auto weak = weak_factory_.GetWeakPtr();
  FailPending("Direct Sync is off.");
  if (weak) {
    NotifyStatus();
  }
}

void IrohSyncClient::Launch() {
  restart_timer_.Stop();
  ++generation_;
  running_ = true;
  ready_ = false;
  launched_ = base::TimeTicks::Now();
  status_.state = State::kStarting;
  status_.error.clear();
  core_.AsyncCall(&Core::Start).WithArgs(generation_, relay_url_);
  OpenDocument();
  NotifyStatus();
}

void IrohSyncClient::OpenDocument() {
  Send("start", base::DictValue(),
       base::BindOnce(&IrohSyncClient::OnOpened, weak_factory_.GetWeakPtr()));
}

void IrohSyncClient::OnOpened(Reply reply) {
  if (!wanted_ || !running_) {
    return;
  }
  if (!reply.has_value()) {
    SetError(std::move(reply.error()));
    return;
  }
  ready_ = true;
  if (status_.state == State::kStarting || status_.state == State::kError) {
    status_.state = State::kIdle;
    status_.error.clear();
  }
  auto weak = weak_factory_.GetWeakPtr();
  NotifyStatus();
  if (weak) {
    observers_.Notify(&Observer::OnSyncReady);
  }
}

void IrohSyncClient::ExportTicket(TicketCallback callback) {
  Send("export_ticket", base::DictValue(),
       base::BindOnce(
           [](TicketCallback callback, Reply reply) {
             if (!reply.has_value()) {
               std::move(callback).Run(
                   base::unexpected(std::move(reply.error())));
               return;
             }
             const std::string* ticket = reply->FindString("ticket");
             if (!ticket || ticket->empty()) {
               std::move(callback).Run(base::unexpected(
                   std::string("No pairing ticket came back. Try again.")));
               return;
             }
             std::move(callback).Run(base::ok(*ticket));
           },
           std::move(callback)));
}

void IrohSyncClient::JoinTicket(std::string_view ticket,
                                DoneCallback callback) {
  const std::string_view trimmed =
      base::TrimWhitespaceASCII(ticket, base::TRIM_ALL);
  if (!trimmed.starts_with("doc") || trimmed.size() > kMaxTicketBytes ||
      !std::ranges::all_of(trimmed, [](char c) {
        return base::IsAsciiAlphaNumeric(c);
      })) {
    std::move(callback).Run(
        "That isn\u2019t a pairing ticket. Copy it again on the other "
        "device.");
    return;
  }
  joining_ = true;
  Send("join_ticket", base::DictValue().Set("ticket", trimmed),
       base::BindOnce(&IrohSyncClient::OnJoined, weak_factory_.GetWeakPtr(),
                      std::move(callback)));
}

void IrohSyncClient::OnJoined(DoneCallback callback, Reply reply) {
  joining_ = false;
  auto weak = weak_factory_.GetWeakPtr();
  if (reply.has_value()) {
    observers_.Notify(&Observer::OnPaired, PairedFrom(*reply, /*joined=*/true));
  }
  if (weak) {
    std::move(callback).Run(reply.error_or(std::string()));
  }
}

void IrohSyncClient::PairNearbyDevice(std::string_view node_id,
                                      PairMode mode,
                                      DoneCallback callback) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (pair_request() || !pairing_with_.empty()) {
    std::move(callback).Run("Finish pairing the other device first.");
    return;
  }
  // Its own copy: the caller's may be in the status this replaces.
  const std::string node(node_id);
  EndPairing(std::string());
  pairing_with_ = node;
  pair_timer_.Start(FROM_HERE, kReplyTimeout + kPairGrace, this,
                    &IrohSyncClient::OnPairTimer);
  Send("pair_peer",
       base::DictValue().Set("node_id", node).Set("mode", ModeName(mode)),
       base::BindOnce(&IrohSyncClient::OnPairAsked, weak_factory_.GetWeakPtr(),
                      node, std::move(callback)));
  NotifyStatus();
}

void IrohSyncClient::OnPairAsked(std::string node_id,
                                 DoneCallback callback,
                                 Reply reply) {
  auto weak = weak_factory_.GetWeakPtr();
  if (pairing_with_ == node_id) {
    if (reply.has_value()) {
      pairing_session_ = TextField(*reply, "session_id", kMaxSessionBytes);
    } else {
      EndPairing(std::string());
      NotifyStatus();
    }
  }
  if (weak) {
    std::move(callback).Run(reply.error_or(std::string()));
  }
}

void IrohSyncClient::RespondToPairRequest(std::string_view session_id,
                                          bool accept,
                                          DoneCallback callback) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (!pair_request() || pair_request_->session_id != session_id) {
    std::move(callback).Run("That pairing has ended. Try again.");
    return;
  }
  const std::string session = pair_request_->session_id;
  if (accept) {
    pair_request_->accepted = true;
  } else {
    pair_declined_ = true;
  }
  Send("pair_respond",
       base::DictValue().Set("session_id", session).Set("accept", accept),
       base::BindOnce(&IrohSyncClient::OnPairAnswered,
                      weak_factory_.GetWeakPtr(), session,
                      std::move(callback)));
  NotifyStatus();
}

void IrohSyncClient::OnPairAnswered(std::string session_id,
                                    DoneCallback callback,
                                    Reply reply) {
  auto weak = weak_factory_.GetWeakPtr();
  if (!reply.has_value() && pair_request_ &&
      pair_request_->session_id == session_id) {
    EndPairing(std::string());
    NotifyStatus();
  }
  if (weak) {
    std::move(callback).Run(reply.error_or(std::string()));
  }
}

const IrohSyncClient::PairRequest* IrohSyncClient::pair_request() const {
  return pair_request_ && !pair_declined_ ? &*pair_request_ : nullptr;
}

void IrohSyncClient::StartCodePair(PairCodeCallback callback) {
  Send("start_code_pair", base::DictValue(),
       base::BindOnce(
           [](PairCodeCallback callback, Reply reply) {
             if (!reply.has_value()) {
               std::move(callback).Run(
                   base::unexpected(std::move(reply.error())));
               return;
             }
             PairCode code{
                 .code = TextField(*reply, "code", kMaxPairCodeBytes),
                 .expires_in = base::Seconds(std::clamp(
                     reply->FindInt("expires_in_secs").value_or(120), 1,
                     3600))};
             if (code.code.empty()) {
               std::move(callback).Run(base::unexpected(
                   std::string("No pairing code came back. Try again.")));
               return;
             }
             std::move(callback).Run(base::ok(std::move(code)));
           },
           std::move(callback)));
}

void IrohSyncClient::CancelCodePair() {
  Send("cancel_code_pair", base::DictValue(), base::DoNothing());
}

void IrohSyncClient::JoinWithCode(std::string_view code_or_ticket,
                                  PairMode mode,
                                  DoneCallback callback) {
  const std::string_view trimmed =
      base::TrimWhitespaceASCII(code_or_ticket, base::TRIM_ALL);
  if (trimmed.starts_with("doc")) {
    if (mode != PairMode::kMerge) {
      std::move(callback).Run(
          "That’s a pairing ticket. Enter the 6-character code from the other "
          "device.");
      return;
    }
    JoinTicket(trimmed, std::move(callback));
    return;
  }
  // As people type it: "42 Coral Pine" is 42-coral-pine.
  std::string code;
  for (const char c : trimmed) {
    if (!base::IsAsciiWhitespace(c)) {
      code.push_back(base::ToLowerASCII(c));
    } else if (!code.ends_with('-')) {
      code.push_back('-');
    }
  }
  if (code.empty() || code.size() > kMaxPairCodeBytes ||
      !std::ranges::all_of(code, [](char c) {
        return base::IsAsciiAlphaNumeric(c) || c == '-';
      })) {
    std::move(callback).Run(
        "That isn’t a pairing code. Check it on the other device.");
    return;
  }
  joining_ = true;
  Send("join_code",
       base::DictValue().Set("code", code).Set("mode", ModeName(mode)),
       base::BindOnce(&IrohSyncClient::OnJoined, weak_factory_.GetWeakPtr(),
                      std::move(callback)));
}

void IrohSyncClient::PushWorkspace(const Document& document,
                                   DoneCallback callback) {
  Push("push_workspace", document, std::move(callback));
}

void IrohSyncClient::PushSettings(const Document& document,
                                  DoneCallback callback) {
  Push("push_settings", document, std::move(callback));
}

void IrohSyncClient::Push(std::string_view command,
                          const Document& document,
                          DoneCallback callback) {
  Send(command,
       base::DictValue()
           .Set("profile_key", document.profile_key)
           .Set("profile_name", document.profile_name)
           .Set("replace_epoch", static_cast<double>(document.replace_epoch))
           .Set("json", document.json),
       base::BindOnce(
           [](DoneCallback callback, Reply reply) {
             std::move(callback).Run(reply.error_or(std::string()));
           },
           std::move(callback)));
}

void IrohSyncClient::SyncNow() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (!wanted_) {
    return;
  }
  if (!running_) {
    restarts_ = 0;
    Launch();
  } else if (!ready_) {
    OpenDocument();
  } else {
    Send("sync_now", base::DictValue(), base::DoNothing());
  }
}

void IrohSyncClient::Leave(DoneCallback callback) {
  Send("leave", base::DictValue(),
       base::BindOnce(&IrohSyncClient::OnLeft, weak_factory_.GetWeakPtr(),
                      std::move(callback)));
}

void IrohSyncClient::OnLeft(DoneCallback callback, Reply reply) {
  auto weak = weak_factory_.GetWeakPtr();
  if (reply.has_value() && wanted_ && running_) {
    ready_ = false;
    status_ = Status{.state = State::kStarting};
    EndPairing(std::string());
    // Before the callback, so nothing it sends gets there first.
    OpenDocument();
    NotifyStatus();
  }
  if (weak) {
    std::move(callback).Run(reply.error_or(std::string()));
  }
}

void IrohSyncClient::Send(std::string_view command,
                          base::DictValue fields,
                          ReplyCallback callback) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (!running_ || (!ready_ && command != "start")) {
    std::move(callback).Run(base::unexpected(
        std::string(wanted_ ? "Direct Sync is still starting. Try again."
                            : "Direct Sync is off.")));
    return;
  }
  const int id = ++next_id_;
  fields.Set("id", base::NumberToString(id));
  fields.Set("cmd", command);
  // An epoch is a whole number past 32 bits, which must not become "1.0".
  std::optional<std::string> line = base::WriteJsonWithOptions(
      fields, base::OPTIONS_OMIT_DOUBLE_TYPE_PRESERVATION);
  // The other device's browser reads what is pushed under the same limit, as
  // one line with a few more fields.
  if (!line || line->size() + 1024 > kMaxLineBytes) {
    std::move(callback).Run(base::unexpected(std::string(
        "A Profile is too large for Direct Sync, which takes up to 8 MB. "
        "Clear Archived Tabs, then sync again.")));
    return;
  }
  line->push_back('\n');
  pending_[id] = std::move(callback);
  core_.AsyncCall(&Core::Send).WithArgs(generation_, std::move(*line));
  base::SequencedTaskRunner::GetCurrentDefault()->PostDelayedTask(
      FROM_HERE,
      base::BindOnce(&IrohSyncClient::OnReplyTimeout,
                     weak_factory_.GetWeakPtr(), generation_, id),
      kReplyTimeout);
}

void IrohSyncClient::OnReplyTimeout(int generation, int id) {
  const auto found = pending_.find(id);
  if (generation != generation_ || found == pending_.end()) {
    return;
  }
  ReplyCallback callback = std::move(found->second);
  pending_.erase(found);
  std::move(callback).Run(base::unexpected(
      std::string("Direct Sync took too long to answer. Try again.")));
}

void IrohSyncClient::OnEvent(int generation, base::DictValue event) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (generation != generation_ || !running_) {
    return;
  }
  const std::string* type = event.FindString("type");
  if (!type) {
    return;
  }
  if (*type == "reply") {
    const std::string* text = event.FindString("id");
    int id = 0;
    if (!text || !base::StringToInt(*text, &id)) {
      return;
    }
    const auto found = pending_.find(id);
    if (found == pending_.end()) {
      return;
    }
    ReplyCallback callback = std::move(found->second);
    pending_.erase(found);
    if (event.FindBool("ok").value_or(false)) {
      std::move(callback).Run(std::move(event));
      return;
    }
    const std::string* error = event.FindString("error");
    std::string message =
        error ? CleanText(*error, kMaxErrorBytes) : std::string();
    std::move(callback).Run(base::unexpected(
        message.empty() ? "Direct Sync could not do that. Try again."
                        : std::move(message)));
  } else if (*type == "status") {
    OnStatusEvent(event);
  } else if (*type == "pair_request") {
    OnPairRequestEvent(event);
  } else if (*type == "pair_result") {
    OnPairResultEvent(event);
  } else if (*type == "remote_workspace" || *type == "remote_settings") {
    std::string* json = event.FindString("json");
    if (!json || json->empty()) {
      return;
    }
    Document document{
        .profile_key = TextField(event, "profile_key", kMaxKeyBytes),
        .profile_name = TextField(event, "profile_name"),
        .replace_epoch = EpochField(event),
        .json = std::move(*json)};
    if (document.profile_key.empty()) {
      // From a helper that knew only one Profile.
      document.profile_key = "default";
    }
    observers_.Notify(*type == "remote_workspace"
                          ? &Observer::OnRemoteWorkspace
                          : &Observer::OnRemoteSettings,
                      document);
  } else if (*type == "error") {
    const std::string* message = event.FindString("message");
    SetError(message ? CleanText(*message, kMaxErrorBytes) : std::string());
  }
}

void IrohSyncClient::OnStatusEvent(const base::DictValue& event) {
  const std::string* state = event.FindString("state");
  Status status;
  status.state = State::kIdle;
  if (state && *state == "syncing") {
    status.state = State::kSyncing;
  } else if (state && *state == "synced") {
    status.state = State::kSynced;
  } else if (state && *state == "offline") {
    status.state = State::kOffline;
  } else if (state && *state == "error") {
    status.state = State::kError;
    const std::string* error = event.FindString("error");
    status.error = error ? CleanText(*error, kMaxErrorBytes) : std::string();
    if (status.error.empty()) {
      status.error = kProblem;
    }
  }
  if (const std::optional<double> ms = event.FindDouble("last_sync_ms");
      ms && *ms > 0) {
    status.last_sync = base::Time::FromMillisecondsSinceUnixEpoch(*ms);
  }
  if (const base::ListValue* devices = event.FindList("devices")) {
    for (const base::Value& value : *devices) {
      const base::DictValue* dict = value.GetIfDict();
      const std::string* id = dict ? dict->FindString("node_id") : nullptr;
      if (!id || status.devices.size() == kMaxDevices) {
        continue;
      }
      status.devices.push_back(
          Device{.id = CleanText(*id, kMaxNameBytes),
                 .name = DeviceNameOr(TextField(*dict, "name")),
                 .os = TextField(*dict, "os"),
                 .is_self = dict->FindBool("is_self").value_or(false),
                 .is_main = dict->FindBool("is_main").value_or(false)});
    }
  }
  if (const base::ListValue* nearby = event.FindList("nearby")) {
    for (const base::Value& value : *nearby) {
      const base::DictValue* dict = value.GetIfDict();
      std::string id = dict ? TextField(*dict, "node_id") : std::string();
      if (id.empty() || status.nearby.size() == kMaxDevices) {
        continue;
      }
      status.nearby.push_back(
          NearbyDevice{.node_id = std::move(id),
                       .name = DeviceNameOr(TextField(*dict, "name")),
                       .os = TextField(*dict, "os")});
    }
  }
  status_ = std::move(status);
  NotifyStatus();
}

void IrohSyncClient::OnPairRequestEvent(const base::DictValue& event) {
  PairRequest request{
      .session_id = TextField(event, "session_id", kMaxSessionBytes),
      .peer_node_id = TextField(event, "peer_node_id"),
      .peer_name = DeviceNameOr(TextField(event, "peer_name")),
      .peer_os = TextField(event, "peer_os"),
      .code = TextField(event, "code", kMaxPairCodeBytes)};
  const std::string* mode = event.FindString("mode");
  for (const PairMode known : {PairMode::kPreferSelf, PairMode::kPreferPeer}) {
    if (mode && *mode == ModeName(known)) {
      request.mode = known;
    }
  }
  const std::string* direction = event.FindString("direction");
  request.incoming = !direction || *direction != "outgoing";
  if (request.session_id.empty() || request.code.empty()) {
    return;
  }
  // The code on screen must not change under the user's click, so another
  // device can't take the place of the one being confirmed.
  if (pair_request()) {
    if (pair_request_->session_id != request.session_id) {
      Send("pair_respond",
           base::DictValue()
               .Set("session_id", request.session_id)
               .Set("accept", false),
           base::DoNothing());
    }
    return;
  }
  const base::TimeDelta expires =
      base::Milliseconds(std::clamp(event.FindDouble("expires_ms").value_or(
                                        kPairTimeout.InMillisecondsF()),
                                    1000.0, 600000.0));
  EndPairing(std::string());
  pair_request_ = std::move(request);
  pair_timer_.Start(FROM_HERE, expires + kPairGrace, this,
                    &IrohSyncClient::OnPairTimer);
  NotifyStatus();
}

void IrohSyncClient::OnPairResultEvent(const base::DictValue& event) {
  const std::string session = TextField(event, "session_id", kMaxSessionBytes);
  const bool ok = event.FindBool("ok").value_or(false);
  // Without a request yet, it may be about the device being asked.
  if (session.empty() ||
      session != (pair_request_ ? pair_request_->session_id
                                : pairing_session_)) {
    // This device's own code was used, or a pairing given up on here worked
    // out after all. A code typed here has its reply for that.
    if (ok && !(joining_ && session.starts_with(kCodeSessionPrefix))) {
      observers_.Notify(&Observer::OnPaired,
                        PairedFrom(event, /*joined=*/false));
    }
    return;
  }
  // The one that asked shares its document; the other joins it.
  const bool joined = pair_request_ && pair_request_->incoming;
  std::string error;
  if (!ok && !pair_declined_) {
    const std::string name =
        pair_request_ ? pair_request_->peer_name : "that device";
    const std::string reason = TextField(event, "error", kMaxErrorBytes);
    error = reason.empty() || reason == "Cancelled"
                ? base::StrCat({"Pairing with ", name, " was cancelled."})
                : base::StrCat({"Couldn’t pair with ", name, ": ", reason});
  }
  EndPairing(std::move(error));
  auto weak = weak_factory_.GetWeakPtr();
  NotifyStatus();
  if (weak && ok) {
    observers_.Notify(&Observer::OnPaired, PairedFrom(event, joined));
  }
}

void IrohSyncClient::EndPairing(std::string error) {
  pair_timer_.Stop();
  pair_request_.reset();
  pair_declined_ = false;
  pairing_with_.clear();
  pairing_session_.clear();
  pair_error_ = std::move(error);
  if (!pair_error_.empty()) {
    pair_timer_.Start(FROM_HERE, kPairErrorShown, this,
                      &IrohSyncClient::OnPairTimer);
  }
}

void IrohSyncClient::OnPairTimer() {
  const bool unanswered = pair_request() || !pairing_with_.empty();
  EndPairing(unanswered ? "Pairing timed out. Try again." : std::string());
  NotifyStatus();
}

void IrohSyncClient::OnExited(int generation, bool missing) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (generation != generation_ || !running_) {
    return;
  }
  running_ = false;
  ready_ = false;
  status_.nearby.clear();
  EndPairing(std::string());
  if (base::TimeTicks::Now() - launched_ > kStableRun) {
    restarts_ = 0;
  }
  if (!missing) {
    const size_t delay = std::min<size_t>(restarts_, kRestartDelays.size() - 1);
    ++restarts_;
    restart_timer_.Start(
        FROM_HERE, kRestartDelays[delay],
        base::BindOnce(&IrohSyncClient::Launch, base::Unretained(this)));
  }
  const std::string error =
      missing ? "Direct Sync\u2019s helper is missing. Reinstall myArc."
              : "Direct Sync stopped. It restarts by itself in a moment.";
  auto weak = weak_factory_.GetWeakPtr();
  FailPending(error);
  if (weak && wanted_ && !running_) {
    SetError(error);
  }
}

void IrohSyncClient::FailPending(const std::string& error) {
  auto weak = weak_factory_.GetWeakPtr();
  for (auto& [id, callback] : std::exchange(pending_, {})) {
    std::move(callback).Run(base::unexpected(error));
    if (!weak) {
      return;
    }
  }
}

void IrohSyncClient::SetError(std::string error) {
  status_.state = State::kError;
  status_.error = error.empty()
                      ? kProblem
                      : std::move(error);
  NotifyStatus();
}

void IrohSyncClient::NotifyStatus() {
  observers_.Notify(&Observer::OnSyncStatusChanged);
}

}  // namespace myarc
