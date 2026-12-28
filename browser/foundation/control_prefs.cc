#include "myarc/control_prefs.h"

#include <atomic>
#include <cstdlib>
#include <string>

#include "base/command_line.h"
#include "base/files/file_path.h"
#include "base/files/file_util.h"
#include "base/logging.h"
#include "base/no_destructor.h"
#include "base/path_service.h"
#include "base/process/launch.h"
#include "base/strings/string_util.h"
#include "base/synchronization/lock.h"
#include "build/build_config.h"
#include "components/prefs/pref_registry_simple.h"
#include "components/prefs/pref_service.h"

#if BUILDFLAG(IS_MAC)
#include "base/apple/bundle_locations.h"
#endif

namespace myarc {
namespace {

// In-memory session-only toggle; resets to false on browser restart.
std::atomic<bool> g_control_auto_approve_session{false};

}  // namespace

void RegisterControlPrefs(PrefRegistrySimple& registry) {
  registry.RegisterBooleanPref(kControlEnabledPref, false);
  registry.RegisterBooleanPref(kControlEvalEnabledPref, false);
  registry.RegisterBooleanPref(kControlShowAgentOnAllowPref, true);
}

void EnableControl(PrefService* local_state) {
  if (local_state && local_state->FindPreference(kControlEnabledPref)) {
    local_state->SetBoolean(kControlEnabledPref, true);
  }
}

bool WasControlTurnedOff(const PrefService* local_state) {
  const PrefService::Preference* pref =
      local_state ? local_state->FindPreference(kControlEnabledPref) : nullptr;
  return pref && !pref->IsDefaultValue() &&
         !local_state->GetBoolean(kControlEnabledPref);
}

bool IsControlForcedOn() {
  return base::CommandLine::ForCurrentProcess()->HasSwitch(
      kEnableControlSwitch);
}

bool IsControlEnabled(const PrefService* local_state) {
  return IsControlForcedOn() ||
         (local_state && local_state->FindPreference(kControlEnabledPref) &&
          local_state->GetBoolean(kControlEnabledPref));
}

bool IsControlEvalForcedOn() {
  return base::CommandLine::ForCurrentProcess()->HasSwitch(
      kAllowControlEvalSwitch);
}

bool IsControlEvalEnabled(const PrefService* local_state) {
  return IsControlEvalForcedOn() ||
         (local_state &&
          local_state->FindPreference(kControlEvalEnabledPref) &&
          local_state->GetBoolean(kControlEvalEnabledPref));
}

bool IsControlAutoApproveForcedOn() {
  return base::CommandLine::ForCurrentProcess()->HasSwitch(
      kAutoApproveControlSwitch);
}

bool IsControlAutoApproveEnabled() {
  return IsControlAutoApproveForcedOn() ||
         g_control_auto_approve_session.load(std::memory_order_relaxed);
}

void SetControlAutoApproveForSession(bool enabled) {
  g_control_auto_approve_session.store(enabled, std::memory_order_relaxed);
}

bool ShouldShowAgentOnAllow(const PrefService* local_state) {
  if (!local_state ||
      !local_state->FindPreference(kControlShowAgentOnAllowPref)) {
    return true;
  }
  return local_state->GetBoolean(kControlShowAgentOnAllowPref);
}

void SetShowAgentOnAllow(PrefService* local_state, bool enabled) {
  if (local_state &&
      local_state->FindPreference(kControlShowAgentOnAllowPref)) {
    local_state->SetBoolean(kControlShowAgentOnAllowPref, enabled);
  }
}

namespace {

// Turning control on refreshes the skill while an install may still run, and
// both replace the same link and files.
base::Lock& InstallLock() {
  static base::NoDestructor<base::Lock> lock;
  return *lock;
}

base::FilePath HomeDirPath() {
  if (const char* home = std::getenv("HOME"); home && *home) {
    return base::FilePath(home);
  }
  return base::FilePath();
}

base::FilePath BundledMyarcCliPath() {
#if BUILDFLAG(IS_MAC)
  const base::FilePath helper =
      base::apple::OuterBundlePath().Append("Contents/Helpers/myarc");
  if (base::PathExists(helper)) {
    return helper;
  }
  const base::FilePath app_helper(
      "/Applications/myArc.app/Contents/Helpers/myarc");
  if (base::PathExists(app_helper)) {
    return app_helper;
  }
  return base::FilePath();
#else
  base::FilePath exe;
  if (base::PathService::Get(base::FILE_EXE, &exe)) {
    const base::FilePath bundled =
        exe.DirName().Append("helpers").Append("myarc");
    if (base::PathExists(bundled)) {
      return bundled;
    }
  }
  const base::FilePath opt_helper("/opt/myarc/helpers/myarc");
  if (base::PathExists(opt_helper)) {
    return opt_helper;
  }
  return base::FilePath();
#endif
}

// What ~/.local/bin/myarc points at. That folder usually comes before /usr/bin
// on PATH, so on Linux the link takes the launcher: it opens the browser on its
// own and passes CLI commands on to `cli`.
base::FilePath LinkedMyarcPath(const base::FilePath& cli) {
#if BUILDFLAG(IS_LINUX)
  // <app>/myarc, next to <app>/helpers/myarc.
  const base::FilePath launcher = cli.DirName().DirName().Append("myarc");
  if (base::PathExists(launcher)) {
    return launcher;
  }
#endif
  return cli;
}

}  // namespace

bool IsAgentSkillInstalled() {
  const base::FilePath home = HomeDirPath();
  if (home.empty()) {
    return false;
  }
  return base::PathExists(
             home.Append(".agents/skills/myarc-browser/SKILL.md")) ||
         base::PathExists(
             home.Append(".claude/skills/myarc-browser/SKILL.md")) ||
         base::PathExists(
             home.Append(".codex/skills/myarc-browser/SKILL.md")) ||
         base::PathExists(
             home.Append(".gemini/config/skills/myarc-browser/SKILL.md"));
}

std::string InstallCliAndAgentSkill() {
  base::AutoLock lock(InstallLock());
  const base::FilePath cli = BundledMyarcCliPath();
  if (cli.empty()) {
    return "Bundled myarc CLI not found in this app build";
  }

  // A failed link still installs the skill, and is reported after it.
  std::string link_error;
#if BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)
  const base::FilePath home = HomeDirPath();
  if (!home.empty()) {
    const base::FilePath bin_dir = home.Append(".local/bin");
    const base::FilePath link = bin_dir.Append("myarc");
    const base::FilePath target = LinkedMyarcPath(cli);
    if (!base::CreateDirectory(bin_dir)) {
      link_error = "Couldn't create ~/.local/bin";
    } else if (link != target) {
      if (base::IsLink(link) && !base::DeleteFile(link)) {
        link_error = "Couldn't replace the ~/.local/bin/myarc link";
      } else if (!base::PathExists(link) &&
                 !base::CreateSymbolicLink(target, link)) {
        link_error = "Couldn't create the ~/.local/bin/myarc link";
      }
    }
  }
#endif

  base::CommandLine cmd(cli);
  cmd.AppendArg("skill");
  cmd.AppendArg("install");
  std::string output;
  if (!base::GetAppOutputAndError(cmd, &output)) {
    std::string trimmed(base::TrimWhitespaceASCII(output, base::TRIM_ALL));
    return trimmed.empty() ? "myarc skill install failed" : trimmed;
  }
  return link_error;
}

AgentSetupResult InstallCliSkillAndMcp() {
  AgentSetupResult result;
  result.error = InstallCliAndAgentSkill();
  const base::FilePath cli = BundledMyarcCliPath();
  if (cli.empty()) {
    return result;
  }
  base::CommandLine cmd(cli);
  cmd.AppendArg("mcp");
  cmd.AppendArg("install");
  std::string output;
  result.mcp_ok = base::GetAppOutputAndError(cmd, &output);
  LOG_IF(WARNING, !result.mcp_ok)
      << "myarc mcp install didn't register with every tool; run it in a "
         "terminal for details";
  return result;
}

void RefreshAgentSkillIfInstalled() {
  if (!IsAgentSkillInstalled()) {
    return;
  }
  InstallCliAndAgentSkill();
}

}  // namespace myarc
