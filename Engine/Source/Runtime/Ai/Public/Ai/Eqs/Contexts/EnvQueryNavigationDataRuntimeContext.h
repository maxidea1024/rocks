#pragma once

#include <Ai/Eqs/Contexts/EnvQueryRuntimeContext.h>
#include <Ai/Eqs/EnvQueryContextData.h>
#include <World/Navigation/NavAgentProperties.h>

namespace rocks {

// navmesh 고르기 값만 내는 context 실행 객체다(UE UEnvQueryContext_NavigationData::ProvideContext —
// Docs/Design/AiRuntime 12.3절). 값은 내지 않고 out.navigationData에 agent 값을 둔다.
//
// 사용 예(공장):
//   Result<UniquePtr<EnvQueryRuntimeContext>> MakeLargeAgentNavigation(Allocator& allocator)
//       noexcept {
//       NavAgentProperties agent;
//       agent.radius = 80.0f;
//       agent.height = 200.0f;
//       auto made = UniquePtr<EnvQueryNavigationDataRuntimeContext>::TryMake(allocator, agent);
//       ...
//   }
class ROCKS_AI_API EnvQueryNavigationDataRuntimeContext final : public EnvQueryRuntimeContext {
public:
    explicit EnvQueryNavigationDataRuntimeContext(const NavAgentProperties& agent) noexcept
        : agent_(agent) {
    }

    void ProvideContext(EnvQueryInstance& query, EnvQueryContextData& out) const noexcept override {
        (void)query;
        out.navigationData = agent_;
    }

private:
    NavAgentProperties agent_;
};

} // namespace rocks
