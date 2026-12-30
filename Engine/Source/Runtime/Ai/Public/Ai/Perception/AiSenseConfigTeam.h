#pragma once

#include <Ai/Perception/AiSenseConfig.h>
#include <Meta/Annotations.h>

namespace rocks {

// team 감각 설정이다(UE UAISenseConfig_Team — Docs/Design/AiRuntime 9.13절, 파란색). 공통 값만
// 쓴다.
ROCKS_STRUCT()
struct ROCKS_AI_API AiSenseConfigTeam : public AiSenseConfig {
    ROCKS_GENERATED_BODY()

    AiSenseConfigTeam() noexcept {
        debugColor = Color(0, 0, 255);
    }
};

} // namespace rocks
