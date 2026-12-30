#pragma once

#include <Ai/Perception/AiSenseAffiliationFilter.h>
#include <Ai/Perception/AiSenseConfig.h>
#include <Meta/Annotations.h>

namespace rocks {

// hearing 감각 설정이다(UE UAISenseConfig_Hearing — Docs/Design/AiRuntime 9.13절, 기본은 UE
// BaseGame.ini: 범위 768, 적만, 노란색).
ROCKS_STRUCT()
struct ROCKS_AI_API AiSenseConfigHearing : public AiSenseConfig {
    ROCKS_GENERATED_BODY()

    // UE BaseGame.ini HearingRange(cm)다.
    static constexpr float DefaultHearingRange = 768.0f;

    AiSenseConfigHearing() noexcept {
        debugColor = Color(255, 255, 0);
        detectionByAffiliation.detectEnemies = true;
    }

    // 듣는 거리를 글과 도형으로 쓴다.
    void DescribeTo(StringView sense, const AiPerceptionComponent& perception,
                    GameplayDebuggerReport& out) const noexcept;

    // 듣는 거리(cm)다(UE HearingRange — 소리 loudness를 곱한다).
    ROCKS_PROPERTY(Edit, Category = "Sense", Units = "Centimeters",
                   Help = "Hearing range in cm, scaled by the noise loudness.")
    float hearingRange = DefaultHearingRange;
    // 들을 소속이다(UE DetectionByAffiliation).
    ROCKS_PROPERTY(Edit, Category = "Sense", Help = "Affiliations this sense detects.")
    AiSenseAffiliationFilter detectionByAffiliation;
};

} // namespace rocks
