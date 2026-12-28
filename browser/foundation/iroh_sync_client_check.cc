// Checks the Direct Sync client against a stand-in for myarc-sync: this program
// run again, which speaks the protocol without any network.

#include "myarc/iroh_sync_client.h"

#include <signal.h>
#include <stdlib.h>
#include <unistd.h>

#include <fstream>
#include <iostream>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "base/command_line.h"
#include "base/files/file_path.h"
#include "base/files/file_util.h"
#include "base/files/scoped_temp_dir.h"
#include "base/functional/function_ref.h"
#include "base/json/json_reader.h"
#include "base/json/json_writer.h"
#include "base/path_service.h"
#include "base/run_loop.h"
#include "base/strings/string_number_conversions.h"
#include "base/task/sequenced_task_runner.h"
#include "base/test/task_environment.h"
#include "base/values.h"

namespace {

using myarc::IrohSyncClient;

bool failed = false;

void Expect(bool ok, std::string_view what) {
  if (!ok) {
    failed = true;
    std::cerr << "FAIL: " << what << "\n";
  }
}

// ---- The stand-in ----

void Emit(base::DictValue event) {
  std::cout << base::WriteJson(event).value() << "\n" << std::flush;
}

int RunHelper(const std::vector<std::string>& args) {
  const base::FilePath data_dir(args[2]);
  std::ofstream(data_dir.Append("pid").value()) << getpid();
  std::string all;
  for (const std::string& arg : args) {
    all += arg + "\n";
  }
  base::WriteFile(data_dir.Append("args"), all);
  bool hang = false;
  std::string line;
  while (std::getline(std::cin, line)) {
    const auto command = base::JSONReader::ReadDict(line, base::JSON_PARSE_RFC);
    if (!command) {
      return 3;
    }
    const std::string cmd = *command->FindString("cmd");
    auto reply = base::DictValue()
                     .Set("type", "reply")
                     .Set("id", *command->FindString("id"))
                     .Set("ok", true);
    if (cmd == "start") {
      Emit(std::move(reply));
      Emit(base::DictValue()
               .Set("type", "status")
               .Set("state", "synced")
               .Set("last_sync_ms", 1735412000000.0)
               .Set("devices",
                    base::ListValue()
                        .Append(base::DictValue()
                                    .Set("node_id", "a")
                                    .Set("name", "Mac")
                                    .Set("os", "macos")
                                    .Set("is_self", true))
                        .Append(base::DictValue()
                                    .Set("node_id", "b")
                                    .Set("name", "x1\n")
                                    .Set("os", "linux"))));
    } else if (cmd == "export_ticket") {
      reply.Set("ticket", "docabc123");
      Emit(std::move(reply));
    } else if (cmd == "join_ticket") {
      const std::string ticket = *command->FindString("ticket");
      if (ticket == "docbad") {
        reply.Set("ok", false);
        reply.Set("error", "ticket expired");
      } else if (ticket == "dochang") {
        hang = true;
      }
      Emit(std::move(reply));
    } else if (cmd == "push_settings") {
      Emit(std::move(reply));
      Emit(base::DictValue()
               .Set("type", "remote_settings")
               .Set("json", *command->FindString("json")));
    } else if (cmd == "push_workspace") {
      // A line past the limit, junk, then a good one.
      std::cout << std::string(9 * 1024 * 1024, 'x') << "\nnot json\n";
      Emit(base::DictValue()
               .Set("type", "remote_workspace")
               .Set("json", *command->FindString("json")));
      Emit(std::move(reply));
    } else if (cmd == "sync_now") {
      return 7;  // A crash.
    } else {
      Emit(std::move(reply));
    }
  }
  while (hang) {
    sleep(1);
  }
  return 0;
}

// ---- The checks ----

class Recorder : public IrohSyncClient::Observer {
 public:
  void OnSyncReady() override { ++ready; }
  void OnRemoteWorkspace(std::string json) override { workspace = json; }
  void OnRemoteSettings(std::string json) override { settings = json; }
  int ready = 0;
  std::string workspace;
  std::string settings;
};

bool WaitFor(base::FunctionRef<bool()> done,
             base::TimeDelta limit = base::Seconds(10)) {
  const base::TimeTicks end = base::TimeTicks::Now() + limit;
  while (!done()) {
    if (base::TimeTicks::Now() > end) {
      return false;
    }
    base::RunLoop loop;
    base::SequencedTaskRunner::GetCurrentDefault()->PostDelayedTask(
        FROM_HERE, loop.QuitClosure(), base::Milliseconds(20));
    loop.Run();
  }
  return true;
}

int HelperPid(const base::FilePath& dir) {
  std::string text;
  int pid = 0;
  base::ReadFileToString(dir.Append("pid"), &text);
  return base::StringToInt(text, &pid) ? pid : 0;
}

bool IsAlive(int pid) {
  return pid > 0 && kill(pid, 0) == 0;
}

void RunChecks(const base::FilePath& self) {
  using State = IrohSyncClient::State;
  base::ScopedTempDir temp;
  Expect(temp.CreateUniqueTempDir(), "a temporary directory");
  const base::FilePath dir = temp.GetPath().Append("myarc-iroh-sync");

  Recorder recorder;
  IrohSyncClient client(dir);
  client.AddObserver(&recorder);

  client.SyncNow();
  std::string off_error;
  client.PushSettings("{}", base::BindOnce([](std::string* out,
                                              const std::string& error) {
                                             *out = error;
                                           },
                                           &off_error));
  Expect(!off_error.empty() && !base::PathExists(dir),
         "nothing runs or is written before Start");

  setenv("MYARC_SYNC_BIN", "/nonexistent/myarc-sync", 1);
  client.Start("");
  Expect(WaitFor([&] { return client.status().state == State::kError; }) &&
             client.status().error.find("missing") != std::string::npos,
         "a missing helper is an error");
  client.Stop();
  Expect(client.status().state == State::kOff, "Stop clears the error");

  setenv("MYARC_SYNC_BIN", self.value().c_str(), 1);
  client.Start("https://relay.test/");
  Expect(WaitFor([&] { return client.status().devices.size() == 2; }) &&
             client.ready() && recorder.ready == 1,
         "the helper starts");
  const IrohSyncClient::Status& status = client.status();
  Expect(status.state == State::kSynced && status.devices.size() == 2 &&
             status.devices[0].is_self && status.devices[1].name == "x1" &&
             !status.last_sync.is_null(),
         "status is read, without control characters");
  int mode = 0;
  Expect(base::GetPosixFilePermissions(dir, &mode) && mode == 0700,
         "the data directory is private");
  std::string args;
  base::ReadFileToString(dir.Append("args"), &args);
  Expect(args.find("--data-dir\n" + dir.value() + "\n--device-name\n") !=
                 std::string::npos &&
             args.find("\n--relay-url\nhttps://relay.test/\n") !=
                 std::string::npos,
         "the helper gets its arguments");

  std::string ticket;
  client.ExportTicket(base::BindOnce(
      [](std::string* out, base::expected<std::string, std::string> ticket) {
        *out = ticket.value_or("failed");
      },
      &ticket));
  Expect(WaitFor([&] { return !ticket.empty(); }) && ticket == "docabc123",
         "a ticket is exported");

  const auto join = [&](std::string_view text) {
    std::optional<std::string> result;
    client.JoinTicket(text, base::BindOnce(
                                [](std::optional<std::string>* out,
                                   const std::string& error) { *out = error; },
                                &result));
    WaitFor([&] { return result.has_value(); });
    return result.value_or("no reply");
  };
  Expect(join("https://a.test/").find("pairing ticket") != std::string::npos,
         "what is no ticket is refused here");
  Expect(join("docbad") == "ticket expired", "the helper's error comes back");
  Expect(join("  docgood\n").empty(), "a ticket is joined");

  // Past any pipe buffer in both directions, several times over.
  const std::string big =
      "{\"a\":\"" + std::string(5 * 1024 * 1024, 'y') + "\"}";
  for (int i = 0; i < 3; ++i) {
    client.PushSettings(big);
  }
  Expect(WaitFor([&] { return recorder.settings == big; }),
         "large documents go both ways");
  std::string push_error;
  client.PushSettings(std::string(8 * 1024 * 1024, 'y'),
                      base::BindOnce(
                          [](std::string* out, const std::string& error) {
                            *out = error;
                          },
                          &push_error));
  Expect(push_error.find("too large") != std::string::npos,
         "a document past the limit is refused");
  client.PushWorkspace("{\"b\":1}");
  Expect(WaitFor([&] { return recorder.workspace == "{\"b\":1}"; }) &&
             client.status().state == State::kError,
         "a line past the limit is skipped, and the next one read");

  const int crashed = HelperPid(dir);
  client.SyncNow();
  Expect(WaitFor([&] { return !client.ready(); }) &&
             client.status().state == State::kError,
         "a crash is reported");
  Expect(WaitFor([&] { return client.ready(); }) && HelperPid(dir) != crashed,
         "the helper restarts after a crash");

  // Off and on again waits for the first helper to leave its directory.
  const int first = HelperPid(dir);
  client.Stop();
  client.Start("");
  Expect(WaitFor([&] { return client.ready(); }) && !IsAlive(first) &&
             HelperPid(dir) != first,
         "a restart waits for the old helper");
  const int second = HelperPid(dir);
  client.Stop();
  Expect(WaitFor([&] { return !IsAlive(second); }, base::Seconds(2)),
         "Stop ends the helper");

  client.Start("");
  WaitFor([&] { return client.ready(); });
  Expect(join("dochang").empty(), "the stand-in will ignore Stop");
  const int stuck = HelperPid(dir);
  client.Stop();
  Expect(WaitFor([&] { return !IsAlive(stuck); }), "a stuck helper is killed");

  // The destructor alone ends it too.
  auto other = std::make_unique<IrohSyncClient>(dir);
  other->Start("");
  Expect(WaitFor([&] { return other->ready(); }), "another client starts");
  const int last = HelperPid(dir);
  other.reset();
  Expect(WaitFor(
             [&] {
               // Reaped only after the grace period; a zombie counts as gone.
               return !IsAlive(last);
             },
             base::Seconds(8)),
         "the destructor ends the helper");
}

}  // namespace

int main(int argc, char** argv) {
  const std::vector<std::string> args(argv, argv + argc);
  if (args.size() > 2 && args[1] == "--data-dir") {
    return RunHelper(args);
  }
  // As in the browser.
  signal(SIGPIPE, SIG_IGN);
  base::CommandLine::Init(argc, argv);
  base::FilePath self;
  base::PathService::Get(base::FILE_EXE, &self);
  {
    base::test::TaskEnvironment environment(
        base::test::TaskEnvironment::MainThreadType::IO);
    RunChecks(self);
  }
  std::cout << (failed ? "FAILED" : "iroh_sync_client_check passed") << "\n";
  return failed ? 1 : 0;
}
