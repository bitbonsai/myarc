// Checks the Direct Sync client against a stand-in for myarc-sync: this program
// run again, which speaks the protocol without any network.

#include "myarc/direct_sync_keys.h"
#include "myarc/iroh_sync_client.h"

#include <signal.h>
#include <stdlib.h>
#include <unistd.h>

#include <fstream>
#include <iostream>
#include <map>
#include <memory>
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

// The epoch the stand-in pairs with, past 32 bits as a real one is.
constexpr double kEpoch = 1735412000000.0;

void EmitPairRequest(const std::string& session,
                     std::string_view direction,
                     std::string_view mode = "merge") {
  Emit(base::DictValue()
           .Set("type", "pair_request")
           .Set("session_id", session)
           .Set("peer_node_id", "c")
           .Set("peer_name", "thinkpad\n")
           .Set("peer_os", "linux")
           .Set("code", "482 917")
           .Set("direction", direction)
           .Set("mode", mode)
           .Set("expires_ms", 60000));
}

// What the side that sees `mode` does once paired.
void SetInitialSync(base::DictValue& dict, std::string_view mode) {
  dict.Set("initial_sync", mode == "prefer_self"   ? "send_authoritative"
                           : mode == "prefer_peer" ? "receive_authoritative"
                                                   : "merge");
  dict.Set("replace_epoch", mode == "merge" ? 0.0 : kEpoch);
}

void EmitPairResult(const std::string& session,
                    bool ok,
                    std::string_view mode = "merge") {
  auto result = base::DictValue()
                    .Set("type", "pair_result")
                    .Set("session_id", session)
                    .Set("ok", ok);
  if (ok) {
    result.Set("peer_name", "thinkpad");
    SetInitialSync(result, mode);
  } else {
    result.Set("error", "Cancelled");
  }
  Emit(std::move(result));
}

// The document another device gets from `command`. The real helper reads the
// epoch as an integer, so one written "1.0" comes back as -1.
base::DictValue RemoteFrom(const base::DictValue& command,
                           std::string_view line,
                           std::string_view type) {
  auto event = base::DictValue()
                   .Set("type", type)
                   .Set("json", *command.FindString("json"));
  const std::string key = *command.FindString("profile_key");
  if (key == "old-helper") {
    return event;
  }
  const double epoch = command.FindDouble("replace_epoch").value_or(-1);
  const std::string field =
      "\"replace_epoch\":" + base::NumberToString(static_cast<int64_t>(epoch));
  const bool whole = line.find(field + ",") != std::string_view::npos ||
                     line.find(field + "}") != std::string_view::npos;
  event.Set("profile_key", key);
  event.Set("profile_name", *command.FindString("profile_name"));
  event.Set("replace_epoch", whole ? epoch : -1.0);
  return event;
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
  // How each session was asked for.
  std::map<std::string, std::string> modes;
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
                                    .Set("is_self", true)
                                    .Set("is_main", true))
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
        const std::string mode = *command->FindString("mode");
        modes["s-" + node] = mode;
        EmitPairRequest("s-" + node, "outgoing", mode);
      }
    } else if (cmd == "pair_respond") {
      const std::string session = *command->FindString("session_id");
      const bool accept = *command->FindBool("accept");
      std::ofstream(data_dir.Append("answers").value(), std::ios::app)
          << session << (accept ? " yes\n" : " no\n");
      Emit(std::move(reply));
      // "s-slow" waits for its other user forever.
      if (session != "s-slow" || !accept) {
        EmitPairResult(session, accept, modes[session]);
      }
    } else if (cmd == "start_code_pair") {
      reply.Set("code", "A7K 9P2");
      reply.Set("expires_in_secs", 120);
      Emit(std::move(reply));
    } else if (cmd == "cancel_code_pair") {
      Emit(std::move(reply));
      // Stands in for another device that asks to pair, then a second one.
      modes["in-1"] = "prefer_peer";
      EmitPairRequest("in-1", "incoming", "prefer_peer");
      EmitPairRequest("in-2", "incoming");
    } else if (cmd == "join_code") {
      if (*command->FindString("code") != "a7k-9p2") {
        reply.Set("ok", false);
        reply.Set("error", "code expired");
        Emit(std::move(reply));
        continue;
      }
      const std::string mode = *command->FindString("mode");
      SetInitialSync(reply, mode);
      // The host hears of it this way. This side has the reply.
      EmitPairResult("code-1", true, mode);
      Emit(std::move(reply));
    } else if (cmd == "push_settings") {
      Emit(std::move(reply));
      Emit(RemoteFrom(*command, line, "remote_settings"));
    } else if (cmd == "push_workspace") {
      // A line past the limit, junk, then a good one.
      std::cout << std::string(9 * 1024 * 1024, 'x') << "\nnot json\n";
      Emit(RemoteFrom(*command, line, "remote_workspace"));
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
  void OnPaired(const IrohSyncClient::Paired& result) override {
    ++pairings;
    paired = result;
  }
  void OnRemoteWorkspace(IrohSyncClient::Document document) override {
    workspace = document;
  }
  void OnRemoteSettings(IrohSyncClient::Document document) override {
    settings = document;
  }
  int ready = 0;
  int pairings = 0;
  IrohSyncClient::Paired paired;
  IrohSyncClient::Document workspace;
  IrohSyncClient::Document settings;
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
  // A ticket was joined already.
  const int before = recorder.pairings;
  using Mode = IrohSyncClient::PairMode;
  using InitialSync = IrohSyncClient::Paired::InitialSync;
  const auto pair = [&](std::string_view node, Mode mode = Mode::kMerge) {
    return run([&](IrohSyncClient::DoneCallback done) {
      client.PairNearbyDevice(node, mode, std::move(done));
    });
  };
  const auto respond = [&](std::string_view session, bool accept) {
    return run([&](IrohSyncClient::DoneCallback done) {
      client.RespondToPairRequest(session, accept, std::move(done));
    });
  };
  const auto join = [&](std::string_view code, Mode mode = Mode::kMerge) {
    return run([&](IrohSyncClient::DoneCallback done) {
      client.JoinWithCode(code, mode, std::move(done));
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
               request->mode == Mode::kMerge &&
               client.pairing_with().empty() && client.pair_error().empty(),
           "the code comes with the other device");
  }
  Expect(!pair("d").empty(), "one pairing runs at a time");
  Expect(!respond("s-other", true).empty() && client.pair_request(),
         "an answer to another session is refused");
  Expect(respond("s-c", true).empty() && WaitFor(settled) &&
             client.pair_error().empty() && recorder.pairings == before + 1 &&
             recorder.paired.initial_sync == InitialSync::kMerge &&
             recorder.paired.replace_epoch == 0 && !recorder.paired.joined,
         "accepting pairs, and the one that asked keeps its document");

  pair("main", Mode::kPreferSelf);
  Expect(WaitFor([&] { return client.pair_request(); }) &&
             client.pair_request()->mode == Mode::kPreferSelf &&
             respond("s-main", true).empty() && WaitFor(settled) &&
             recorder.pairings == before + 2 &&
             recorder.paired.initial_sync == InitialSync::kSendAuthoritative &&
             recorder.paired.replace_epoch == 1735412000000,
         "a main device sends, marked with the pairing's epoch");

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
  Expect(WaitFor([&] { return !code.empty(); }) && code == "A7K 9P2",
         "a pairing code is made");

  // The stand-in answers this with two devices asking to pair.
  client.CancelCodePair();
  std::string answers;
  Expect(WaitFor([&] {
           base::ReadFileToString(dir.Append("answers"), &answers);
           return answers.find("in-2 no\n") != std::string::npos;
         }) && client.pair_request() &&
             client.pair_request()->session_id == "in-1" &&
             client.pair_request()->incoming &&
             client.pair_request()->mode == Mode::kPreferPeer,
         "a second device can't replace the code on screen");
  Expect(respond("in-1", true).empty() &&
             WaitFor([&] { return recorder.pairings == before + 3; }) && settled() &&
             recorder.paired.joined &&
             recorder.paired.initial_sync ==
                 InitialSync::kReceiveAuthoritative &&
             recorder.paired.replace_epoch == 1735412000000,
         "accepting another device's request joins its document");

  Expect(join("  a7K  9p2\n", Mode::kPreferPeer).empty() &&
             recorder.pairings == before + 4 && recorder.paired.joined &&
             recorder.paired.initial_sync ==
                 InitialSync::kReceiveAuthoritative &&
             recorder.paired.replace_epoch == 1735412000000,
         "a code is taken as typed, and its pairing counts once");
  Expect(join("1-wrong-code") == "code expired",
         "the helper refuses an old code");
  Expect(join("https://a.test/").find("pairing code") != std::string::npos,
         "what is no code is refused here");
  Expect(join("docgood").empty() && join("docbad") == "ticket expired",
         "the code field takes a ticket");
  Expect(recorder.pairings == before + 5 &&
             recorder.paired.initial_sync == InitialSync::kMerge,
         "a ticket merges");
  Expect(!join("docgood", Mode::kPreferSelf).empty() && recorder.pairings == before + 5,
         "a ticket can't make a device main");
}

void CheckKeys() {
  using myarc::NormalizeProfileKey;
  Expect(NormalizeProfileKey("BitBonsai") == "bitbonsai" &&
             NormalizeProfileKey(" bitbonsai ") == "bitbonsai" &&
             NormalizeProfileKey("Personal") == "personal" &&
             NormalizeProfileKey("Side  Project (2)") == "side-project-2",
         "a key is the name in lowercase");
  const std::string cafe = NormalizeProfileKey("Café");
  const std::string work = NormalizeProfileKey("仕事");
  const std::string play = NormalizeProfileKey("遊び");
  Expect(myarc::IsProfileKey(cafe) && cafe != NormalizeProfileKey("Caf") &&
             myarc::IsProfileKey(work) && myarc::IsProfileKey(play) &&
             work != play,
         "names outside ASCII keep keys of their own");
  Expect(myarc::IsProfileKey(NormalizeProfileKey(std::string(300, 'a'))) &&
             NormalizeProfileKey("???") == "default" &&
             NormalizeProfileKey("__global__") != myarc::kGlobalSyncKey,
         "every name gives a valid key");
  Expect(!myarc::IsProfileKey("") && !myarc::IsProfileKey("../x") &&
             !myarc::IsProfileKey("Work") &&
             !myarc::IsProfileKey(myarc::kGlobalSyncKey) &&
             !myarc::IsProfileKey(std::string(65, 'a')),
         "another device's key is checked");

  // The Mac and the Linux computer this was made for.
  auto mac = myarc::AssignProfileKeys({
      {.dir = "Default", .name = "Your Chromium", .generic_name = true,
       .first_space = "Personal"},
      {.dir = "Profile 1", .name = "Miro"},
      {.dir = "Profile 2", .name = "bitbonsai", .first_space = "Site"},
  });
  auto linux_pc = myarc::AssignProfileKeys({
      {.dir = "Default", .name = "Work"},
      {.dir = "Profile 1", .name = "BitBonsai", .first_space = "Personal"},
  });
  Expect(mac["Default"].key == "default" && !mac["Default"].from_space &&
             mac["Default"].name == "Personal" &&
             mac["Profile 1"].key == "miro" &&
             mac["Profile 2"].key == "bitbonsai" &&
             linux_pc["Default"].key == "default" &&
             linux_pc["Default"].name == "Work" &&
             linux_pc["Profile 1"].key == "bitbonsai",
         "the same Profile matches, whatever its directory or Spaces");

  for (const char* space : {"", "Personal", "Everyday", "Renamed"}) {
    auto fresh = myarc::AssignProfileKeys({
        {.dir = "Profile 1", .name = "Default"},
        {.dir = "Default", .name = "Your Chromium", .generic_name = true,
         .first_space = space, .remembered = "everyday"},
        {.dir = "Another", .name = "Person 2", .generic_name = true,
         .remembered = "default"},
    });
    Expect(fresh["Default"].key == "default" && !fresh["Default"].from_space &&
               fresh["Another"].key == "default-2" &&
               fresh["Profile 1"].key == "default-3",
           "the first Profile is always the default one");
  }

  auto clash = myarc::AssignProfileKeys({
      {.dir = "Default", .name = "Person 1", .generic_name = true,
       .first_space = "BitBonsai"},
      {.dir = "Profile 1", .name = "bitbonsai"},
      {.dir = "Profile 2", .name = "A B"},
      {.dir = "Profile 3", .name = "a-b"},
      {.dir = "Profile 4", .name = "Person 2", .generic_name = true},
  });
  Expect(clash["Profile 1"].key == "bitbonsai" &&
             clash["Default"].key == "default" &&
             clash["Profile 2"].key == "a-b" &&
             clash["Profile 3"].key == "a-b-2" &&
             clash["Profile 4"].key == "default-2",
         "keys are unique, and a Space never takes a Profile's");
  auto kept = myarc::AssignProfileKeys({
      {.dir = "Profile 1", .name = "Person 1", .generic_name = true,
       .first_space = "Renamed", .remembered = "personal"},
      {.dir = "Profile 2", .name = "Personal"},
      {.dir = "Profile 3", .name = "Person 2", .generic_name = true,
       .first_space = "Site"},
  });
  Expect(kept["Profile 1"].key == "personal" &&
             kept["Profile 2"].key == "personal-2" &&
             kept["Profile 3"].key == "site" && kept["Profile 3"].from_space,
         "a remembered key stays when the Space is renamed");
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
  client.PushSettings({.json = "{}"},
                      base::BindOnce([](std::string* out,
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
             status.devices[0].is_self && status.devices[0].is_main &&
             !status.devices[1].is_self && !status.devices[1].is_main &&
             status.devices[1].name == "x1" &&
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
    client.PushSettings({.profile_key = "__global__", .json = big});
  }
  Expect(WaitFor([&] { return recorder.settings.json == big; }) &&
             recorder.settings.profile_key == "__global__" &&
             recorder.settings.profile_name.empty() &&
             recorder.settings.replace_epoch == 0,
         "large documents go both ways");
  std::string push_error;
  client.PushSettings({.json = std::string(8 * 1024 * 1024, 'y')},
                      base::BindOnce(
                          [](std::string* out, const std::string& error) {
                            *out = error;
                          },
                          &push_error));
  Expect(push_error.find("too large") != std::string::npos,
         "a document past the limit is refused");
  client.PushWorkspace({.profile_key = "bitbonsai",
                        .profile_name = "BitBonsai",
                        .replace_epoch = 1735412000000,
                        .json = "{\"b\":1}"});
  Expect(WaitFor([&] { return recorder.workspace.json == "{\"b\":1}"; }) &&
             recorder.workspace.profile_key == "bitbonsai" &&
             recorder.workspace.profile_name == "BitBonsai" &&
             recorder.workspace.replace_epoch == 1735412000000 &&
             client.status().state == State::kError,
         "a line past the limit is skipped, and the next one read");

  client.PushWorkspace({.profile_key = "old-helper", .json = "{\"c\":1}"});
  Expect(WaitFor([&] { return recorder.workspace.json == "{\"c\":1}"; }) &&
             recorder.workspace.profile_key == "default" &&
             recorder.workspace.replace_epoch == 0,
         "a document without a Profile is the default one's");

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
    CheckKeys();
    RunChecks(self);
  }
  std::cout << (failed ? "FAILED" : "iroh_sync_client_check passed") << "\n";
  return failed ? 1 : 0;
}
