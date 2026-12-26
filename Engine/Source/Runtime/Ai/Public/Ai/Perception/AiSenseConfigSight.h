#pragma once

#include <Ai/AiTypes.h>
#include <Ai/Perception/AiSenseAffiliationFilter.h>
#include <Ai/Perception/AiSenseConfig.h>
#include <Meta/Annotations.h>

namespace rocks {

// sight 감각 설정이다(UE UAISenseConfig_Sight — Docs/Design/AiRuntime 9.14절, 기본은 UE
// BaseGame.ini: 반경 3000·놓치는 반경 3500·반각 90도·적만·자동 성공 끔, 초록색).
//
// 사용 예:
//   AiSenseConfigSight sight;
//   sight.sightRadius = 2000.0f;
//   sight.peripheralVisionAngleDegrees = 60.0f;
//   (void)perception.ConfigureSense(sight);
ROCKS_STRUCT()
struct ROCKS_AI_API AiSenseConfigSight : public AiSenseConfig {
    ROCKS_GENERATED_BODY()

    // UE BaseGame.ini 기본값이다.
    static constexpr float DefaultSightRadius = 3000.0f;
    static constexpr float DefaultLoseSightRadius = 3500.0f;
    static constexpr float DefaultPeripheralVisionAngleDegrees = 90.0f;

    AiSenseConfigSight() noexcept {
        debugColor = Color(0, 255, 0);
        detectionByAffiliation.detectEnemies = true;
    }

    // 두 거리와 시야각을 글과 도형으로 쓴다.
    void DescribeTo(StringView sense, const AiPerceptionComponent& perception,
                    GameplayDebuggerReport& out) const noexcept;

    // 처음 알아챌 거리(cm)다(UE SightRadius).
    ROCKS_PROPERTY(Edit, Category = "Sense", Units = "Centimeters",
                   Help = "Maximum distance to notice a target.")
    float sightRadius = DefaultSightRadius;
    // 이미 본 대상을 계속 볼 거리(cm)다(UE LoseSightRadius).
    ROCKS_PROPERTY(Edit, Category = "Sense", Units = "Centimeters",
                   Help = "Maximum distance to keep seeing a target already seen.")
    float loseSightRadius = DefaultLoseSightRadius;
    // 앞 방향에서 옆으로 보는 반각(도, 0–180)이다(UE PeripheralVisionAngleDegrees).
    ROCKS_PROPERTY(Edit, Category = "Sense", Units = "Degrees",
                   Help = "Half angle of the vision cone in degrees, measured from forward.")
    float peripheralVisionAngleDegrees = DefaultPeripheralVisionAngleDegrees;
    // 볼 소속이다(UE DetectionByAffiliation).
    ROCKS_PROPERTY(Edit, Category = "Sense", Help = "Affiliations this sense detects.")
    AiSenseAffiliationFilter detectionByAffiliation;
    // 마지막 본 위치에서 이 거리 안이면 trace 없이 본다(UE AutoSuccessRangeFromLastSeenLocation —
    // 음수면 끔).
    ROCKS_PROPERTY(Edit, Category = "Sense", Units = "Centimeters",
                   Help = "Targets within this range of their last seen location stay visible. "
                          "Negative disables it.")
    float autoSuccessRangeFromLastSeenLocation = AiInvalidRange;
    // 원뿔 꼭짓점을 뒤로 미는 거리(cm)다(UE PointOfViewBackwardOffset).
    ROCKS_PROPERTY(Edit, Category = "Sense", Units = "Centimeters",
                   Help = "Moves the cone apex backward for close peripheral awareness.")
    float pointOfViewBackwardOffset = 0.0f;
    // 꼭짓점에서 이 거리 안은 보지 않는다(cm — UE NearClippingRadius).
    ROCKS_PROPERTY(Edit, Category = "Sense", Units = "Centimeters",
                   Help = "Near clipping distance from the moved cone apex.")
    float nearClippingRadius = 0.0f;
};

} // namespace rocks
