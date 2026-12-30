#pragma once

#include <Ai/Eqs/Contexts/EnvQueryContext.h>
#include <Meta/Annotations.h>

namespace rocks {

// 지금 시험하는 item 자신을 뜻하는 표지 context다(UE UEnvQueryContext_Item — Docs/Design/AiRuntime
// 11.5절). 값을 계산하지 않고, 시험이 item마다 item 위치·회전을 쓴다(IsContextPerItem).
//
// 사용 예:
//   dot.lineB.lineTo = TypeIdOf<EnvQueryContextItem>();
ROCKS_STRUCT()
struct ROCKS_AI_API EnvQueryContextItem : public EnvQueryContext {
    ROCKS_GENERATED_BODY()
};

} // namespace rocks
