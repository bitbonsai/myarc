#ifndef MYARC_CONTROL_PREFS_H_
#define MYARC_CONTROL_PREFS_H_

#include <string>

class PrefRegistrySimple;
class PrefService;

namespace myarc {

// Local State pref behind Settings > Advanced > "Allow agents to control
// myArc". Off by default; the browser serves the control endpoint for
// `myarc` and its MCP server only while it is on.
inline constexpr char kControlEnabledPref[] = "myarc.control.enabled";

// Developer override: turns browser control on for this run whatever the
// pref says. The Settings switch shows on and can't be changed then.
inline constexpr char kEnableControlSwitch[] = "myarc-enable-control";

// Local State pref behind Settings > Advanced > Agent Control >
// "Allow JavaScript evaluation in Agent Space". Off by default; never
// bypassable from a client CLI flag.
inline constexpr char kControlEvalEnabledPref[] = "myarc.control.eval_enabled";

// Browser launch override: turns Agent Space JS eval on for this run whatever
// the pref says.
inline constexpr char kAllowControlEvalSwitch[] = "myarc-allow-control-eval";

// Browser launch override: automatically approves incoming control client
// handshakes for this run without prompting interactively.
inline constexpr char kAutoApproveControlSwitch[] =
    "myarc-auto-approve-control";

// Local State pref remembering whether clicking Allow on the Agent Control
// approval prompt switches immediately to the Agent Space window. Defaults to
// true so first-time users see what the agent is doing.
inline constexpr char kControlShowAgentOnAllowPref[] =
    "myarc.control.show_agent_on_allow";

void RegisterControlPrefs(PrefRegistrySimple& registry);

// Turns on "Allow agents to control myArc". Only for a user's own request:
// Let's go with Set up CLI & MCP checked, or Install in Settings. `local_state`
// may be null.
void EnableControl(PrefService* local_state);

// True when the user turned the switch off themselves, rather than never
// having touched it. `local_state` may be null.
bool WasControlTurnedOff(const PrefService* local_state);

// True when --myarc-enable-control was passed.
bool IsControlForcedOn();

// True when the pref is on or the switch was passed. `local_state` may be
// null.
bool IsControlEnabled(const PrefService* local_state);

// True when --myarc-allow-control-eval was passed.
bool IsControlEvalForcedOn();

// True when the eval pref is on or --myarc-allow-control-eval was passed.
// `local_state` may be null.
bool IsControlEvalEnabled(const PrefService* local_state);

// True when --myarc-auto-approve-control was passed.
bool IsControlAutoApproveForcedOn();

// Session-only (in-memory, never persisted to Local State): true when
// --myarc-auto-approve-control was passed or enabled for the current session
// in Settings > Advanced > Agent Control.
bool IsControlAutoApproveEnabled();

// Sets the in-memory session-only auto-approve flag. Resets to false on
// restart unless --myarc-auto-approve-control is passed.
void SetControlAutoApproveForSession(bool enabled);

// True when clicking Allow on the Agent Control approval prompt should bring
// the Agent Space window to the front.
bool ShouldShowAgentOnAllow(const PrefService* local_state);
void SetShowAgentOnAllow(PrefService* local_state, bool enabled);

// True when ~/.agents/skills/myarc-browser/SKILL.md is present. May block.
bool IsAgentSkillInstalled();

// Links ~/.local/bin/myarc (macOS and Linux) and runs `<bundled myarc> skill install`.
// Returns an empty string on success or a human-readable error. May block.
std::string InstallCliAndAgentSkill();

// What InstallCliSkillAndMcp() did.
struct AgentSetupResult {
  // Why the CLI or the skill wasn't installed; empty on success.
  std::string error;
  // False when `myarc mcp install` couldn't register with every detected
  // tool, for example one whose myarc entry isn't stdio. Finding no tool at
  // all is fine.
  bool mcp_ok = true;
};

// InstallCliAndAgentSkill(), then `<bundled myarc> mcp install`, which
// registers `myarc mcp` with the tools it finds. A tool that can't be
// registered never fails the rest. May block.
AgentSetupResult InstallCliSkillAndMcp();

// If the user has already installed ~/.agents/skills/myarc-browser/SKILL.md,
// refreshes it with this build's embedded skill so updates stay in sync.
// May block.
void RefreshAgentSkillIfInstalled();

}  // namespace myarc

#endif  // MYARC_CONTROL_PREFS_H_
