#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Meta/Annotations.h>
#include <PoseRetarget/PlantBlendMethod.h>
#include <PoseRetarget/SpeedPlantGoalSettings.h>

namespace rocks {

// 원본의 발이 멈춘 동안 목표를 그 자리에 붙드는 step의 설정이다(Docs/Design/PoseRetarget 4.2절 —
// UE FIKRetargetSpeedPlantingOpSettings).
ROCKS_STRUCT()
struct SpeedPlantGoalStepSettings {
    ROCKS_GENERATED_BODY()

    explicit SpeedPlantGoalStepSettings(Allocator& allocator) noexcept : chains(allocator) {
    }

    // 전체 세기다(0–1). 0이면 아무것도 하지 않는다.
    ROCKS_PROPERTY(Edit, Category = "Goals", Min = 0, Max = 1) float alpha = 1.0f;
    // 커브의 속도가 이보다 느리면 고정한다(cm/s).
    ROCKS_PROPERTY(Edit, Category = "Plant", Min = 0, Units = "CentimetersPerSecond")
    float speedThreshold = 15.0f;
    // 고정한 자리에서 목표가 이보다 멀어지면 푼다(cm). 0이면 거리를 보지 않는다. 클립은 서 있는데
    // 캐릭터만 움직일 때 발이 몸에서 떨어져 나가지 않게 한다.
    ROCKS_PROPERTY(Edit, Category = "Plant", Min = 0, Units = "Centimeters")
    float unplantDistance = 35.0f;
    // 고정한 뒤로 목표가 위에서 보아 이보다 많이 돌면 푼다(도). 0이면 각을 보지 않는다.
    ROCKS_PROPERTY(Edit, Category = "Plant", Min = 0, Max = 180, Units = "Degrees")
    float unplantAngle = 45.0f;

    ROCKS_PROPERTY(Edit, Category = "Blend")
    PlantBlendMethod blendMethod = PlantBlendMethod::Spring;
    // 스프링이 목표를 따라잡는 빠르기다(Hz). 클수록 빠르다.
    ROCKS_PROPERTY(Edit, Category = "Blend", Min = 0.1, Units = "Hertz",
                   EnableIf = "blendMethod == PlantBlendMethod::Spring")
    float springStrength = 3.0f;
    // 따라잡을 때 낼 수 있는 가장 빠른 속도다(cm/s).
    ROCKS_PROPERTY(Edit, Category = "Blend", Min = 0, Units = "CentimetersPerSecond",
                   EnableIf = "blendMethod == PlantBlendMethod::MoveTowards")
    float maxBlendSpeed = 900.0f;
    // 그 속도까지 걸리는 시간이다(ms).
    ROCKS_PROPERTY(Edit, Category = "Blend", Min = 1, Units = "Milliseconds",
                   EnableIf = "blendMethod == PlantBlendMethod::MoveTowards")
    float timeToMaxSpeedMs = 200.0f;
    // 가까워지면서 속도를 줄이는 정도다. 1은 아주 부드럽고 20은 날카롭다.
    ROCKS_PROPERTY(Edit, Category = "Blend", Min = 0.001,
                   EnableIf = "blendMethod == PlantBlendMethod::MoveTowards")
    float arrivalSpeedGain = 10.0f;

    // 같은 사슬을 두 번 적으면 앞의 것을 쓴다.
    ROCKS_PROPERTY(Edit, Category = "Chains") Array<SpeedPlantGoalSettings> chains;
};

} // namespace rocks
