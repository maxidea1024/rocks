#pragma once

#include <Ai/Eqs/Contexts/EnvQueryContext.h>
#include <Meta/Annotations.h>

namespace rocks {

// 질의 주인 context다(UE UEnvQueryContext_Querier — Docs/Design/AiRuntime 11.5절). 주인 handle이
// Actor면 그 Actor 하나, 아니면 null Actor 하나다. 생성기·시험 context의 기본값이다.
//
// 사용 예:
//   test.distanceTo = TypeIdOf<EnvQueryContextQuerier>();
ROCKS_STRUCT()
struct ROCKS_AI_API EnvQueryContextQuerier : public EnvQueryContext {
    ROCKS_GENERATED_BODY()
};

} // namespace rocks
