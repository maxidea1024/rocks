#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// 스크립트 생성기가 만드는 item의 종류다(UE UEnvQueryGenerator_BlueprintBase::GeneratedItemType —
// Docs/Design/AiRuntime 14.15절).
ROCKS_ENUM()
enum class EnvQueryScriptItemType : uint8 {
    // Actor다(EnvQueryItemTypeActor).
    Actor,
    // 위치다(EnvQueryItemTypePoint).
    Point
};

} // namespace rocks
