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
constexpr base::TimeDelta kReplyTimeout = base::Seconds(60);
// The helper exits within 2 s of its stdin closing.
constexpr base::TimeDelta kExitGrace = base::Seconds(3);
constexpr base::TimeDelta kExitPoll = base::Milliseconds(100);
constexpr auto kRestartDelays = std::to_array<base::TimeDelta>(
    {base::Seconds(2), base::Seconds(10), base::Minutes(1), base::Minutes(5)});
// A helper that ran this long didn't crash for the reason it did before.
constexpr base::TimeDelta kStableRun = base::Minutes(1);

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
  Send("join_ticket", base::DictValue().Set("ticket", trimmed),
       base::BindOnce(
           [](DoneCallback callback, Reply reply) {
             std::move(callback).Run(reply.error_or(std::string()));
           },
           std::move(callback)));
}

void IrohSyncClient::PushWorkspace(const std::string& json,
                                   DoneCallback callback) {
  Send("push_workspace", base::DictValue().Set("json", json),
       base::BindOnce(
           [](DoneCallback callback, Reply reply) {
             std::move(callback).Run(reply.error_or(std::string()));
           },
           std::move(callback)));
}

void IrohSyncClient::PushSettings(const std::string& json,
                                  DoneCallback callback) {
  Send("push_settings", base::DictValue().Set("json", json),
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
  std::optional<std::string> line = base::WriteJson(fields);
  // The other device's browser reads what is pushed under the same limit, as
  // one line with a few more fields.
  if (!line || line->size() + 1024 > kMaxLineBytes) {
    std::move(callback).Run(base::unexpected(std::string(
        "This Profile is too large for Direct Sync, which takes up to 8 MB. "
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
  } else if (*type == "remote_workspace" || *type == "remote_settings") {
    std::string* json = event.FindString("json");
    if (!json || json->empty()) {
      return;
    }
    observers_.Notify(*type == "remote_workspace"
                          ? &Observer::OnRemoteWorkspace
                          : &Observer::OnRemoteSettings,
                      *json);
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
      status.error = "Direct Sync ran into a problem. Try Sync Now.";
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
      const std::string* name = dict->FindString("name");
      const std::string* os = dict->FindString("os");
      Device device{.id = CleanText(*id, kMaxNameBytes),
                    .name = name ? CleanText(*name, kMaxNameBytes)
                                 : std::string(),
                    .os = os ? CleanText(*os, kMaxNameBytes) : std::string(),
                    .is_self = dict->FindBool("is_self").value_or(false)};
      if (device.name.empty()) {
        device.name = "Unnamed device";
      }
      status.devices.push_back(std::move(device));
    }
  }
  status_ = std::move(status);
  NotifyStatus();
}

void IrohSyncClient::OnExited(int generation, bool missing) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (generation != generation_ || !running_) {
    return;
  }
  running_ = false;
  ready_ = false;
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
              : "Direct Sync stopped and will restart. Sync Now retries.";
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
                      ? "Direct Sync ran into a problem. Try Sync Now."
                      : std::move(error);
  NotifyStatus();
}

void IrohSyncClient::NotifyStatus() {
  observers_.Notify(&Observer::OnSyncStatusChanged);
}

}  // namespace myarc
