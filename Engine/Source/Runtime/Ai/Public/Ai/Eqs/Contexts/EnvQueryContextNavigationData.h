#pragma once

#include <Ai/Eqs/Contexts/EnvQueryContext.h>
#include <Meta/Annotations.h>

namespace rocks {

// navmesh를 고르는 context의 기반 표지다(UE UEnvQueryContext_NavigationData — Docs/Design/AiRuntime
// 12.3절). Rocks에는 navigation data Actor가 없어 값 대신 context 자료의 navigationData(agent 값)를
// 낸다. 쓰는 쪽은 이 표지의 파생 struct를 만들고, 그 agent 값으로
// EnvQueryNavigationDataRuntimeContext를 만드는 공장을 RegisterEnvQueryContext로 넣는다. 표지
// 자체는 표에 없어 바로 쓰면 template 만들기 오류다.
//
// 사용 예:
//   ROCKS_STRUCT() struct LargeAgentNavigation : EnvQueryContextNavigationData {
//       ROCKS_GENERATED_BODY()
//   };
//   test.navDataOverrideContext = TypeIdOf<LargeAgentNavigation>();
ROCKS_STRUCT()
struct ROCKS_AI_API EnvQueryContextNavigationData : public EnvQueryContext {
    ROCKS_GENERATED_BODY()
};

} // namespace rocks
