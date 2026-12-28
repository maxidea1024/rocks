#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Meta/Annotations.h>
#include <Object/AssetId.h>
#include <PoseRetargetAnimation/AnimationRetargetValuePin.h>
#include <PoseRetargetAnimation/RetargetSourceMode.h>

namespace rocks {

// Pose Retarget 노드의 속성이다(Docs/Design/PoseRetarget 5.3절 — UE
// FAnimNode_RetargetPoseFromMesh).
ROCKS_STRUCT()
struct AnimationPoseRetargetProperties {
    ROCKS_GENERATED_BODY()

    explicit AnimationPoseRetargetProperties(Allocator& allocator) noexcept
        : gameValues(allocator) {
    }

    // PoseRetarget 에셋의 id다. 고르지 않으면 컴파일 오류다. isActiveByDefault인 프로필을 켠다.
    ROCKS_PROPERTY(Edit, Category = "Pose Retarget", DisplayName = "Pose Retarget",
                   AllowedTypes = "rocks::PoseRetarget")
    AssetId retarget{};
    ROCKS_PROPERTY(Edit, Category = "Pose Retarget", DisplayName = "Source")
    RetargetSourceMode sourceMode = RetargetSourceMode::ParentMesh;
    // 핀으로 줄 게임 값이다. 상한은 MaxRetargetValuePins다.
    ROCKS_PROPERTY(Edit, Category = "Pose Retarget", DisplayName = "Game Value Pins",
                   MaxElements = 64)
    Array<AnimationRetargetValuePin> gameValues;
    // 참이면 Grounded 핀이 생긴다. 공중에 있는 동안 거짓을 주면 고정한 발이 땅을 따라가지 않는다.
    // 핀이 없으면 늘 땅에 있는 것이다.
    ROCKS_PROPERTY(Edit, Category = "Pose Retarget", DisplayName = "Grounded Pin")
    bool groundedPin = false;
    // 이 번호보다 먼 LOD에서는 옮기지 않는다. 기준 자세가 되거나, InputPose면 입력 그대로다. −1이면
    // 늘 옮긴다.
    ROCKS_PROPERTY(Edit, Category = "Pose Retarget", DisplayName = "Max LOD", Min = -1)
    int32 maxLod = -1;
    // 이 번호보다 먼 LOD에서는 IK를 풀지 않는다. −1이면 늘 푼다.
    ROCKS_PROPERTY(Edit, Category = "Pose Retarget", DisplayName = "IK Max LOD", Min = -1)
    int32 ikMaxLod = -1;
};

} // namespace rocks
