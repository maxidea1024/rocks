#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Text/Name.h>
#include <IkRig/FullBodyIkBone.h>
#include <IkRig/FullBodyIkGoal.h>
#include <IkRig/FullBodyIkRootBehavior.h>
#include <IkRig/FullBodyIkRootPrePull.h>
#include <Meta/Annotations.h>

namespace rocks {

// Full Body IK 노드의 속성이다(Docs/Design/ControlRig 13.8절). 뜻과 기본값은 IK Rig의 전신 솔버의
// 설정(FullBodyIkSettings)과 같다.
ROCKS_STRUCT()
struct RigFullBodyIkProperties {
    ROCKS_GENERATED_BODY()

    explicit RigFullBodyIkProperties(Allocator& allocator) noexcept
        : goals(allocator), bones(allocator), excludedBones(allocator) {
    }

    // 되풀이하는 수다. 비용이 이 수에 비례한다.
    ROCKS_PROPERTY(Edit, Category = "Full Body", Min = 0, Max = 1000) int32 iterations = 20;
    // 전체를 풀기 전에 목표의 사슬만 따로 푸는 수다. Chain Depth를 적은 목표가 있을 때만 돈다.
    ROCKS_PROPERTY(Edit, Category = "Full Body", Min = 0, Max = 1000) int32 subIterations = 0;
    // 크면 관절이 뻣뻣해지고 되풀이가 더 필요하다.
    ROCKS_PROPERTY(Edit, Category = "Full Body", Min = 0, Max = 100) float massMultiplier = 1.0f;
    // 참이면 본 사이가 벌어져도 된다.
    ROCKS_PROPERTY(Edit, Category = "Full Body") bool allowsStretch = false;
    ROCKS_PROPERTY(Edit, Category = "Full Body")
    FullBodyIkRootBehavior rootBehavior = FullBodyIkRootBehavior::PrePull;
    // rootBehavior가 PrePull일 때만 쓴다.
    ROCKS_PROPERTY(Edit, Category = "Full Body",
                   EnableIf = "rootBehavior == FullBodyIkRootBehavior::PrePull")
    FullBodyIkRootPrePull rootPrePull;
    // 목표마다의 pullChainAlpha에 곱한다.
    ROCKS_PROPERTY(Edit, Category = "Full Body", Min = 0, Max = 1) float pullChainAlpha = 1.0f;
    // 한 번에 도는 가장 큰 각도다. 떨리거나 튀면 줄인다.
    ROCKS_PROPERTY(Edit, Category = "Full Body", Min = 0, Max = 45, Units = "Degrees")
    float maxAngle = 30.0f;
    // 고칠 양에 곱한다. 크면 빨리 모이지만 떨릴 수 있다.
    ROCKS_PROPERTY(Edit, Category = "Full Body", Min = 1, Max = 2) float overRelaxation = 1.3f;
    // 목표마다의 설정이다. goal에 Items의 본 이름을 적는다. 적지 않은 본은 기본 설정이다.
    ROCKS_PROPERTY(Edit, Category = "Full Body", MaxElements = 256) Array<FullBodyIkGoal> goals;
    // 본마다의 설정이다. 적지 않은 본은 기본 설정이다.
    ROCKS_PROPERTY(Edit, Category = "Full Body", MaxElements = 1024) Array<FullBodyIkBone> bones;
    // 스스로 움직이지 않고 부모를 따라가는 본이다. 비틀림 본처럼 사슬 사이에 있지만 굽지 않을 것을
    // 적는다. Root는 뺄 수 없다.
    ROCKS_PROPERTY(Edit, Category = "Full Body", MaxElements = 1024) Array<Name> excludedBones;
};

} // namespace rocks
