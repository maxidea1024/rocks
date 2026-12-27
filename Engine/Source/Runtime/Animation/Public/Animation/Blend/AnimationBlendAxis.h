#pragma once

#include <Animation/Blend/AnimationBlendSmoothing.h>
#include <Base/Compiler.h>
#include <Core/Text/Name.h>
#include <Meta/Annotations.h>

namespace rocks {

// 애니메이션 블렌드의 입력 축 하나다(UE FBlendParameter·FInterpolationParameter —
// Docs/Design/AnimationBlend 3.1절).
ROCKS_STRUCT()
struct AnimationBlendAxis {
    ROCKS_GENERATED_BODY()

    // 편집기가 보이는 이름이다(예: "Speed"). 비어 있어도 된다.
    ROCKS_PROPERTY(Edit, Category = "Blend Parameter") Name name;
    // 입력 범위다(유한, min < max).
    ROCKS_PROPERTY(Edit, Category = "Blend Parameter", DisplayName = "Minimum Axis Value")
    float min = 0.0f;
    ROCKS_PROPERTY(Edit, Category = "Blend Parameter", DisplayName = "Maximum Axis Value")
    float max = 100.0f;
    // 범위를 나누는 수다(1 이상). 편집기의 눈금이고, AnimationBlend::useGrid면 재생도 쓴다.
    ROCKS_PROPERTY(Edit, Category = "Blend Parameter", Min = 1) uint32 gridDivisions = 4;
    // 편집기가 표본을 눈금에 붙이는지다.
#if ROCKS_WITH_EDITOR_DATA
    ROCKS_PROPERTY(EditorOnly, Edit, Category = "Blend Parameter", DisplayName = "Snap to Grid")
    bool snapToGrid = false;
#endif
    // 참이면 범위를 넘은 입력이 반대쪽에서 이어진다(각도). 거짓이면 범위로 자른다.
    ROCKS_PROPERTY(Edit, Category = "Blend Parameter") bool wrapInput = false;
    ROCKS_PROPERTY(Edit, Category = "Smoothing", DisplayName = "Smoothing Type",
                   EnableIf = "smoothingTime > 0")
    AnimationBlendSmoothing smoothing = AnimationBlendSmoothing::Spring;
    // 완화 시간(초 — 유한, 0 이상)이다. 0이면 완화하지 않는다.
    ROCKS_PROPERTY(Edit, Category = "Smoothing", Min = 0) float smoothingTime = 0.0f;
    // Spring의 감쇠 비율이다(유한, 0 이상). 1보다 작으면 목표를 지나쳤다 돌아온다.
    ROCKS_PROPERTY(Edit, Category = "Smoothing", Min = 0,
                   EnableIf = "smoothingTime > 0 && smoothing == AnimationBlendSmoothing::Spring")
    float dampingRatio = 1.0f;
    // 완화한 값이 1초에 바뀔 수 있는 양이다(축 값, 유한, 0 이상). 0이면 제한하지 않는다.
    // Exponential과 Spring만 쓴다.
    ROCKS_PROPERTY(Edit, Category = "Smoothing", Min = 0,
                   EnableIf = "smoothingTime > 0 && (smoothing == "
                              "AnimationBlendSmoothing::Exponential || smoothing == "
                              "AnimationBlendSmoothing::Spring)")
    float maxSpeed = 0.0f;
};

} // namespace rocks
