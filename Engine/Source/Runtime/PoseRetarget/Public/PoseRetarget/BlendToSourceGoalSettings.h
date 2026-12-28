#pragma once

#include <Core/Math/Vector3.h>
#include <Core/Text/Name.h>
#include <Meta/Annotations.h>

namespace rocks {

// 사슬 하나의 목표를 원본으로 섞는 설정이다(Docs/Design/PoseRetarget 4.2절 — UE
// FIKRetargetBlendToSourceChainSettings).
ROCKS_STRUCT()
struct BlendToSourceGoalSettings {
    ROCKS_GENERATED_BODY()

    // 대상 사슬의 이름이다.
    ROCKS_PROPERTY(Edit, Category = "Chain") Name chain;
    // 이 사슬의 세기다(0–1). 0이면 건드리지 않는다.
    ROCKS_PROPERTY(Edit, Category = "Blend To Source", Min = 0, Max = 1)
    float blendToSource = 0.0f;
    ROCKS_PROPERTY(Edit, Category = "Blend To Source", Min = 0, Max = 1,
                   EnableIf = "blendToSource != 0")
    float translationAlpha = 1.0f;
    // 두 리타깃 pose의 차이를 고친 원본의 회전으로 섞는다.
    ROCKS_PROPERTY(Edit, Category = "Blend To Source", Min = 0, Max = 1,
                   EnableIf = "blendToSource != 0")
    float rotationAlpha = 0.0f;
    // 위치를 섞는 정도에 축마다 곱한다(0–1).
    ROCKS_PROPERTY(Edit, Category = "Blend To Source", Min = 0, Max = 1,
                   EnableIf = "blendToSource != 0")
    Vec3 translationWeights = Vec3::One();
    // 골반을 설정으로 옮긴 거리를 원본의 자리에 이만큼 더한다(0–1).
    ROCKS_PROPERTY(Edit, Category = "Blend To Source", Min = 0, Max = 1,
                   EnableIf = "blendToSource != 0")
    float pelvisOffsetAlpha = 0.0f;
};

} // namespace rocks
