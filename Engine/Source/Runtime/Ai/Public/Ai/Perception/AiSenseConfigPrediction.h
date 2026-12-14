#pragma once

#include <Ai/Perception/AiSenseConfig.h>
#include <Meta/Annotations.h>

namespace rocks {

// prediction 감각 설정이다(UE UAISenseConfig_Prediction — Docs/Design/AiRuntime 9.13절, 회색). 공통
// 값만 쓴다.
ROCKS_STRUCT()
struct ROCKS_AI_API AiSenseConfigPrediction : public AiSenseConfig {
    ROCKS_GENERATED_BODY()

    // UE FColorList::Grey다.
    static constexpr uint8 GreyLevel = 192;

    AiSenseConfigPrediction() noexcept {
        debugColor = Color(GreyLevel, GreyLevel, GreyLevel);
    }
};

} // namespace rocks
