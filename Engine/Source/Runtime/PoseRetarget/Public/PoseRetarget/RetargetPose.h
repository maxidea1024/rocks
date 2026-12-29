#pragma once

#include <Core/Containers/Array.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/Allocator.h>
#include <Core/Text/Name.h>
#include <Meta/Annotations.h>
#include <PoseRetarget/RetargetBoneRotation.h>

namespace rocks {

// 두 뼈대를 같은 자세로 보이게 하는 pose다(Docs/Design/PoseRetarget 2.2절 — UE FIKRetargetPose).
// 메시의 기준 pose와 다른 것만 적는다. 원본의 기준 pose가 T자이고 대상이 A자이면, 대상의 팔을 들어
// 올린 회전을 적는다.
ROCKS_STRUCT()
struct RetargetPose {
    ROCKS_GENERATED_BODY()

    explicit RetargetPose(Allocator& allocator) noexcept : rotations(allocator) {
    }

    ROCKS_PROPERTY(Edit, Category = "Retarget Pose") Name name;
    // 골반을 메시 공간에서 옮긴 거리다(cm).
    ROCKS_PROPERTY(Edit, Category = "Retarget Pose", Units = "Centimeters")
    Vec3 pelvisOffset = Vec3::Zero();
    // 메시에 없는 본은 쓰지 않는다. 본이 더 많은 메시에서 만든 pose를 함께 쓰기 때문이다.
    ROCKS_PROPERTY(Edit, Category = "Retarget Pose") Array<RetargetBoneRotation> rotations;
};

} // namespace rocks
