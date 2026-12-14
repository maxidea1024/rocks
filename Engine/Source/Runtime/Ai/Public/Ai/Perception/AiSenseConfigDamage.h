#pragma once

#include <Ai/Perception/AiSenseConfig.h>
#include <Meta/Annotations.h>

namespace rocks {

// damage 감각 설정이다(UE UAISenseConfig_Damage — Docs/Design/AiRuntime 9.13절, 빨간색). 공통 값만
// 쓴다.
ROCKS_STRUCT()
struct ROCKS_AI_API AiSenseConfigDamage : public AiSenseConfig {
    ROCKS_GENERATED_BODY()

    AiSenseConfigDamage() noexcept {
        debugColor = Color(255, 0, 0);
    }
};

} // namespace rocks
