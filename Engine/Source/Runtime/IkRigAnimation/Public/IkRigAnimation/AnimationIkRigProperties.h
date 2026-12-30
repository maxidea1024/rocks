#pragma once

#include <AnimationGraph/Nodes/AnimationWeightInput.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <IkRigAnimation/AnimationIkGoalPins.h>
#include <Meta/Annotations.h>
#include <Object/AssetId.h>

namespace rocks {

// IK Rig 노드의 속성이다(Docs/Design/IkRig 5.2절 — UE FAnimNode_IKRig).
ROCKS_STRUCT()
struct AnimationIkRigProperties {
    ROCKS_GENERATED_BODY()

    explicit AnimationIkRigProperties(Allocator& allocator) noexcept : goals(allocator) {
    }

    // IkRig 에셋의 id다. 고르지 않으면 컴파일 오류다.
    ROCKS_PROPERTY(Edit, Category = "IK Rig", DisplayName = "IK Rig", AllowedTypes = "rocks::IkRig")
    AssetId rig{};
    // 핀으로 줄 목표다. 게임이 IkRigComponent로 준 목표가 이긴다. 상한은 MaxIkGoalPins다.
    ROCKS_PROPERTY(Edit, Category = "IK Rig", DisplayName = "Goal Pins", MaxElements = 60)
    Array<AnimationIkGoalPins> goals;
    // 0이면 입력 그대로, 1이면 푼 결과다.
    ROCKS_PROPERTY(Edit, Category = "IK Rig") AnimationWeightInput weight;
    // 참이면 입력 자세 대신 기준 자세에서 푼다. 입력 핀이 없어진다.
    ROCKS_PROPERTY(Edit, Category = "IK Rig", DisplayName = "Start From Reference Pose")
    bool startsFromReferencePose = false;
    // 이 번호보다 먼 LOD에서는 풀지 않는다. −1이면 늘 푼다.
    ROCKS_PROPERTY(Edit, Category = "IK Rig", DisplayName = "Max LOD", Min = -1)
    int32 maxLod = -1;
};

} // namespace rocks
