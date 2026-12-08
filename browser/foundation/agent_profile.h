#ifndef MYARC_AGENT_PROFILE_H_
#define MYARC_AGENT_PROFILE_H_

#include <string_view>

class BrowserWindowInterface;
class Profile;

namespace myarc {

// The dedicated Profile that browser control works in. Its own directory
// gives agents a cookie jar, logins, storage and cache apart from every user
// Profile, so signing in for an agent never touches Personal or Work. Its
// workspace holds the one agent Space, which every window lists in its
// footer. User Profile lists, pickers and menus leave it out.
inline constexpr char kAgentProfileDir[] = "Agent Profile";
inline constexpr char16_t kAgentProfileName[] = u"Agent";

// Whether `dir`, a Profile directory's base name, is the Agent Profile's.
bool IsAgentProfileDir(std::string_view dir);

// Returns the Agent Profile's window in `from`'s window group, opening one
// ordered out when there is none, so the user's window stays on screen.
// Null when no window can open. BrowserView sets it, since this target can't
// depend on it.
using AgentWindowOpener = BrowserWindowInterface* (*)(BrowserWindowInterface&
                                                          from,
                                                      Profile& agent);
void SetAgentWindowOpener(AgentWindowOpener opener);
AgentWindowOpener GetAgentWindowOpener();

// Shows `agent`'s sidebar, expanding it when it was collapsed, and brings its
// window to the front, also when the window was ordered out. Returns false when
// the window can't come forward. BrowserView sets it, for the same reason as
// the opener above.
using AgentWindowPresenter = bool (*)(BrowserWindowInterface& agent);
void SetAgentWindowPresenter(AgentWindowPresenter presenter);
AgentWindowPresenter GetAgentWindowPresenter();

}  // namespace myarc

#endif  // MYARC_AGENT_PROFILE_H_
