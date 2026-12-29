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

void EmitPairRequest(const std::string& session, std::string_view direction) {
  Emit(base::DictValue()
           .Set("type", "pair_request")
           .Set("session_id", session)
           .Set("peer_node_id", "c")
           .Set("peer_name", "thinkpad\n")
           .Set("peer_os", "linux")
           .Set("code", "482 917")
           .Set("direction", direction)
           .Set("expires_ms", 60000));
}

void EmitPairResult(const std::string& session, bool ok) {
  auto result = base::DictValue()
                    .Set("type", "pair_result")
                    .Set("session_id", session)
                    .Set("ok", ok);
  if (ok) {
    result.Set("peer_name", "thinkpad");
  } else {
    result.Set("error", "Cancelled");
  }
  Emit(std::move(result));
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
                                    .Set("os", "linux")))
               .Set("nearby",
                    base::ListValue()
                        .Append(base::DictValue()
                                    .Set("node_id", "c")
                                    .Set("name", "thinkpad\t")
                                    .Set("os", "linux"))
                        .Append(base::DictValue().Set("name", "no id"))
                        .Append(base::DictValue().Set("node_id", "d"))));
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
    } else if (cmd == "pair_peer") {
      const std::string node = *command->FindString("node_id");
      if (node == "gone") {
        reply.Set("ok", false);
        reply.Set("error", "unreachable");
        Emit(std::move(reply));
        continue;
      }
      reply.Set("session_id", "s-" + node);
      Emit(std::move(reply));
      if (node == "refuses") {
        // Fails before there is a code.
        EmitPairResult("s-" + node, false);
      } else {
        EmitPairRequest("s-" + node, "outgoing");
      }
    } else if (cmd == "pair_respond") {
      const std::string session = *command->FindString("session_id");
      const bool accept = *command->FindBool("accept");
      std::ofstream(data_dir.Append("answers").value(), std::ios::app)
          << session << (accept ? " yes\n" : " no\n");
      Emit(std::move(reply));
      // "s-slow" waits for its other user forever.
      if (session != "s-slow" || !accept) {
        EmitPairResult(session, accept);
      }
    } else if (cmd == "start_code_pair") {
      reply.Set("code", "42-coral-pine");
      reply.Set("expires_in_secs", 120);
      Emit(std::move(reply));
    } else if (cmd == "cancel_code_pair") {
      Emit(std::move(reply));
      // Stands in for another device that asks to pair, then a second one.
      EmitPairRequest("in-1", "incoming");
      EmitPairRequest("in-2", "incoming");
    } else if (cmd == "join_code") {
      if (*command->FindString("code") != "42-coral-pine") {
        reply.Set("ok", false);
        reply.Set("error", "code expired");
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
  void OnJoinedByPairing() override { ++joined; }
  void OnRemoteWorkspace(std::string json) override { workspace = json; }
  void OnRemoteSettings(std::string json) override { settings = json; }
  int ready = 0;
  int joined = 0;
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

void CheckPairing(IrohSyncClient& client,
                  const Recorder& recorder,
                  const base::FilePath& dir) {
  const std::vector<IrohSyncClient::NearbyDevice>& nearby =
      client.status().nearby;
  Expect(nearby.size() == 2 && nearby[0].node_id == "c" &&
             nearby[0].name == "thinkpad" && nearby[0].os == "linux" &&
             nearby[1].node_id == "d" && nearby[1].name == "Unnamed device",
         "nearby devices are read, and ones without an ID dropped");

  // Runs `start` and returns the error it reports.
  const auto run =
      [](base::FunctionRef<void(IrohSyncClient::DoneCallback)> start) {
        std::optional<std::string> result;
        start(base::BindOnce(
            [](std::optional<std::string>* out, const std::string& error) {
              *out = error;
            },
            &result));
        WaitFor([&] { return result.has_value(); });
        return result.value_or("no reply");
      };
  const auto pair = [&](std::string_view node) {
    return run([&](IrohSyncClient::DoneCallback done) {
      client.PairNearbyDevice(node, std::move(done));
    });
  };
  const auto respond = [&](std::string_view session, bool accept) {
    return run([&](IrohSyncClient::DoneCallback done) {
      client.RespondToPairRequest(session, accept, std::move(done));
    });
  };
  const auto join = [&](std::string_view code) {
    return run([&](IrohSyncClient::DoneCallback done) {
      client.JoinWithCode(code, std::move(done));
    });
  };
  const auto settled = [&] {
    return !client.pair_request() && client.pairing_with().empty();
  };

  Expect(pair("gone") == "unreachable" && settled(),
         "a device that can't be asked ends the pairing");
  Expect(pair("refuses").empty() && WaitFor(settled) &&
             client.pair_error() == "Pairing with that device was cancelled.",
         "a pairing can fail before its code");

  Expect(pair("c").empty() && WaitFor([&] { return client.pair_request(); }),
         "asking a device brings a code");
  if (const IrohSyncClient::PairRequest* request = client.pair_request()) {
    Expect(request->session_id == "s-c" && request->peer_name == "thinkpad" &&
               request->peer_os == "linux" && request->code == "482 917" &&
               !request->incoming && !request->accepted &&
               client.pairing_with().empty() && client.pair_error().empty(),
           "the code comes with the other device");
  }
  Expect(!pair("d").empty(), "one pairing runs at a time");
  Expect(!respond("s-other", true).empty() && client.pair_request(),
         "an answer to another session is refused");
  Expect(respond("s-c", true).empty() && WaitFor(settled) &&
             client.pair_error().empty() && recorder.joined == 0,
         "accepting pairs, and the one that asked keeps its document");

  pair("slow");
  WaitFor([&] { return client.pair_request(); });
  Expect(respond("s-slow", true).empty() && client.pair_request() &&
             client.pair_request()->accepted,
         "an accepted pairing waits for the other device");
  Expect(respond("s-slow", false).empty() && settled() &&
             client.pair_error().empty(),
         "cancelling here hides it at once, without an error");

  std::string code;
  client.StartCodePair(base::BindOnce(
      [](std::string* out,
         base::expected<IrohSyncClient::PairCode, std::string> code) {
        *out = code.has_value() && code->expires_in == base::Seconds(120)
                   ? code->code
                   : "failed";
      },
      &code));
  Expect(WaitFor([&] { return !code.empty(); }) && code == "42-coral-pine",
         "a pairing code is made");

  // The stand-in answers this with two devices asking to pair.
  client.CancelCodePair();
  std::string answers;
  Expect(WaitFor([&] {
           base::ReadFileToString(dir.Append("answers"), &answers);
           return answers.find("in-2 no\n") != std::string::npos;
         }) && client.pair_request() &&
             client.pair_request()->session_id == "in-1" &&
             client.pair_request()->incoming,
         "a second device can't replace the code on screen");
  Expect(respond("in-1", true).empty() &&
             WaitFor([&] { return recorder.joined == 1; }) && settled(),
         "accepting another device's request joins its document");

  Expect(join("  42 Coral  Pine\n").empty(), "a code is taken as typed");
  Expect(join("1-wrong-code") == "code expired",
         "the helper refuses an old code");
  Expect(join("https://a.test/").find("pairing code") != std::string::npos,
         "what is no code is refused here");
  Expect(join("docgood").empty() && join("docbad") == "ticket expired",
         "the code field takes a ticket");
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

  CheckPairing(client, recorder, dir);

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
