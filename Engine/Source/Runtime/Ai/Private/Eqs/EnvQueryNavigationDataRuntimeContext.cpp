#include <Ai/Eqs/Contexts/EnvQueryNavigationDataRuntimeContext.h>

#include <Ai/Eqs/EnvQueryContextData.h>

namespace rocks {

EnvQueryNavigationDataRuntimeContext::EnvQueryNavigationDataRuntimeContext(
    const NavAgentProperties& agent) noexcept
    : agent_(agent) {
}

void EnvQueryNavigationDataRuntimeContext::ProvideContext(EnvQueryInstance& query,
                                                          EnvQueryContextData& out) const noexcept {
    (void)query;
    out.navigationData = agent_;
}

} // namespace rocks
