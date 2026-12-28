#pragma once

#include <Core/Text/Name.h>
#include <Meta/Annotations.h>
#include <PoseRetarget/FloorFootSettings.h>

namespace rocks {

// 사슬 하나의 발을 바닥에 맞추는 설정이다(Docs/Design/PoseRetarget 4.2절 — UE
// FFloorConstraintChainSettings).
ROCKS_STRUCT()
struct FloorGoalSettings {
    ROCKS_GENERATED_BODY()

    // 대상 사슬의 이름이다.
    ROCKS_PROPERTY(Edit, Category = "Chain") Name chain;
    ROCKS_PROPERTY(Edit, Category = "Chain", DisplayName = "Enabled") bool isEnabled = false;
    // 전체 세기에 곱한다(0–1).
    ROCKS_PROPERTY(Edit, Category = "Chain", Min = 0, Max = 1, EnableIf = "isEnabled")
    float alpha = 1.0f;
    // 리타깃 pose에서 두 발목의 높이가 다른 만큼을 지키는 정도다(0–1). 0이면 원본의 높이다.
    ROCKS_PROPERTY(Edit, Category = "Chain", Min = 0, Max = 1, EnableIf = "isEnabled")
    float maintainHeightOffset = 0.0f;

    // 발바닥이 바닥을 뚫지 않게 발을 올린다.
    ROCKS_PROPERTY(Edit, Category = "Foot", EnableIf = "isEnabled") bool usesFoot = false;
    ROCKS_PROPERTY(Edit, Category = "Foot", EnableIf = "usesFoot") FloorFootSettings foot;

    // 발가락을 굽히는 세기다(0–1).
    ROCKS_PROPERTY(Edit, Category = "Toes", Min = 0, Max = 1, EnableIf = "isEnabled")
    float toeAlpha = 1.0f;
    // 발가락의 각이 느리게 바뀔 때 남기는 진동수다(Hz). 작을수록 부드럽고 늦다.
    ROCKS_PROPERTY(Edit, Category = "Toes", Min = 0, Units = "Hertz", EnableIf = "isEnabled")
    float toeCutoffFrequency = 8.0f;
    // 각이 빨리 바뀔 때 진동수를 올리는 정도다. 클수록 빠르게 따라간다.
    ROCKS_PROPERTY(Edit, Category = "Toes", Min = 0, EnableIf = "isEnabled")
    float toeResponsiveness = 0.02f;
    // 각이 바뀌는 속도를 거르는 진동수다(Hz).
    ROCKS_PROPERTY(Edit, Category = "Toes", Min = 0, Units = "Hertz", EnableIf = "isEnabled")
    float toeVelocityCutoffFrequency = 1.0f;
};

} // namespace rocks
