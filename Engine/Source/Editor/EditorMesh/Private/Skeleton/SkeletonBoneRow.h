#pragma once

#include <Base/Types.h>

namespace rocks::editor {

// 본 Details의 행이다(Docs/Design/MeshEditor 17.13절 3). 변환 행은 ui::TransformRow의 차례다.
enum class SkeletonBoneRow : uint8 {
    Name,
    // 보일 묶음을 고르는 단추다.
    Shown,
    Bone,
    Reference,
    BoneLocation,
    BoneRotation,
    BoneScale,
    ReferenceLocation,
    ReferenceRotation,
    ReferenceScale,
};

inline constexpr uint32 SkeletonBoneRowCount = 10;

// 본 Details가 보이는 변환이다.
enum class SkeletonBoneTransform : uint8 {
    // 지금 자세다.
    Bone,
    // 메시의 기준 자세다. 고칠 수 없다.
    Reference,
};

inline constexpr uint32 SkeletonBoneTransformCount = 2;

} // namespace rocks::editor
