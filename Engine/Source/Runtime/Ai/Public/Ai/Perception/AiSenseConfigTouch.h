#pragma once

#include <Ai/Perception/AiSenseAffiliationFilter.h>
#include <Ai/Perception/AiSenseConfig.h>
#include <Meta/Annotations.h>

namespace rocks {

// touch 감각 설정이다(UE UAISenseConfig_Touch — Docs/Design/AiRuntime 9.13절, 모든 소속, 하늘색).
ROCKS_STRUCT()
struct ROCKS_AI_API AiSenseConfigTouch : public AiSenseConfig {
    ROCKS_GENERATED_BODY()

    AiSenseConfigTouch() noexcept {
        debugColor = Color(0, 255, 255);
        detectionByAffiliation.detectEnemies = true;
        detectionByAffiliation.detectNeutrals = true;
        detectionByAffiliation.detectFriendlies = true;
    }

    // 느낄 소속이다(UE DetectionByAffiliation — 기본 셋 다).
    ROCKS_PROPERTY(Edit, Category = "Sense", Help = "Affiliations this sense detects.")
    AiSenseAffiliationFilter detectionByAffiliation;
};

} // namespace rocks
