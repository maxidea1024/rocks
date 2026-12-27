#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Text/Name.h>
#include <IkRig/FullBodyIkBone.h>
#include <IkRig/FullBodyIkGoal.h>
#include <IkRig/FullBodyIkRootBehavior.h>
#include <IkRig/FullBodyIkRootPrePull.h>

namespace rocks {

// 전신 솔버의 설정이다(Docs/Design/IkRig 4.1절 — UE FIKRigFBIKSettings).
struct FullBodyIkSettings {
    explicit FullBodyIkSettings(Allocator& allocator) noexcept
        : goals(allocator), bones(allocator) {
    }

    // 풀 범위의 맨 위 본이다. 보통 골반이다. 그 위의 본은 움직이지 않는다.
    Name rootBone;
    // 되풀이하는 수다(0–1000). 비용이 이 수에 비례한다. 0이면 풀기 전의 준비(PrePull, 선호 각도,
    // 끌기)만 한 모양이라 본이 늘어난 채로 남는다. 선호 각도를 맞춰 볼 때 쓴다.
    int32 iterations = 20;
    // 전체를 풀기 전에 목표의 사슬만 따로 푸는 수다(0–1000). chainDepth를 적은 목표가 있을 때만
    // 돈다.
    int32 subIterations = 0;
    // 크면 관절이 뻣뻣해지고 되풀이가 더 필요하다(0–100). 보통 10까지 쓴다. 0에 가까우면 떨리거나
    // 튀기 쉽다.
    float massMultiplier = 1.0f;
    // 참이면 본 사이가 벌어져도 된다.
    bool allowsStretch = false;
    FullBodyIkRootBehavior rootBehavior = FullBodyIkRootBehavior::PrePull;
    // rootBehavior가 PrePull일 때만 쓴다.
    FullBodyIkRootPrePull rootPrePull;
    // 목표마다의 pullChainAlpha에 곱한다(0–1).
    float pullChainAlpha = 1.0f;
    // 한 번에 도는 가장 큰 각도다(0–45도). 떨리거나 튀면 줄인다.
    float maxAngle = 30.0f;
    // 고칠 양에 곱한다(1–2). 크면 빨리 모이지만 떨릴 수 있다.
    float overRelaxation = 1.3f;
    Array<FullBodyIkGoal> goals;
    // 적지 않은 본은 기본 설정이다.
    Array<FullBodyIkBone> bones;
};

} // namespace rocks
