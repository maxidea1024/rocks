#pragma once

#include <Core/TypeKey.h>
#include <Object/ObjectHandle.h>
#include <WorldIntegration/Components/SkeletalMeshPoseView.h>

namespace rocks {

// 메시가 붙어 있는 스켈레탈 메시의 자세다(AnimationNodeInputs — Docs/Design/PoseRetarget 5.3절).
// 부착 부모를 거슬러 올라가 처음 만나는 것이다. 컴포넌트를 더하지 않아도 스켈레탈 메시가 스스로
// 준다. 이번 프레임의 자세다.
//
//   const auto* parent = context.Options().inputs.Find<ParentMeshPoseInput>();
//   if (parent == nullptr) { ... }                 // 붙어 있는 메시가 없다
//   else if (!parent->pose.IsReady()) { ... }      // 메시를 읽는 중이다
struct ParentMeshPoseInput {
    ObjectHandle mesh;
    SkeletalMeshPoseView pose;
};

} // namespace rocks

ROCKS_DECLARE_NATIVE_TYPE_KEY(rocks::ParentMeshPoseInput, ROCKS_WORLDINTEGRATION_API)
