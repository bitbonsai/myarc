#include "myarc/agent_profile.h"

namespace myarc {
namespace {

AgentWindowOpener g_opener = nullptr;
AgentWindowPresenter g_presenter = nullptr;

}  // namespace

bool IsAgentProfileDir(std::string_view dir) {
  return dir == kAgentProfileDir;
}

void SetAgentWindowOpener(AgentWindowOpener opener) {
  g_opener = opener;
}

AgentWindowOpener GetAgentWindowOpener() {
  return g_opener;
}

void SetAgentWindowPresenter(AgentWindowPresenter presenter) {
  g_presenter = presenter;
}

AgentWindowPresenter GetAgentWindowPresenter() {
  return g_presenter;
}

}  // namespace myarc
