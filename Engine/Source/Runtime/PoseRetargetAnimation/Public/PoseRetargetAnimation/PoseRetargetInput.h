#pragma once

#include <Core/Containers/Span.h>
#include <Core/Math/Transform.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/TypeKey.h>
#include <Object/ObjectHandle.h>
#include <PoseRetarget/RetargetGameValue.h>
#include <PoseRetarget/RetargetTemplate.h>
#include <WorldIntegration/Components/SkeletalMeshPoseView.h>

namespace rocks {

// 게임이 Pose Retarget 노드에 주는 값이다(AnimationNodeInputs — Docs/Design/PoseRetarget 5.3절).
// 보통은 PoseRetargetComponent가 채운다. 가리키는 것은 평가가 끝날 때까지 살아 있어야 한다.
struct PoseRetargetInput {
    // sourceMode가 GivenMesh인 노드가 옮길 자세다. 원본이 없으면 hasSource가 거짓이다. 원본은
    // 있으나 메시를 읽는 중이면 source가 비어 있다.
    bool hasSource = false;
    SkeletalMeshPoseView source;

    // 노드의 에셋 대신 쓰는 사본이다. 비어 있으면 노드의 것이다. 같은 에셋에서 만든 사본끼리는
    // 바뀌어도 고정한 발이 그 자리에 있으므로, 어느 에셋의 것인지 함께 적는다.
    SharedPtr<const RetargetTemplate> retarget;
    ObjectHandle retargetAsset;

    // 이름이 같은 핀의 값을 이긴다.
    Span<const RetargetGameValue> gameValues = {};

    // 타고 있는 발판과 그 지금 자리다. 없으면 ground가 null이다. 움직인 만큼은 노드가 잰다.
    ObjectHandle ground;
    Transform3d groundToWorld = Transform3d::Identity();
};

} // namespace rocks

ROCKS_DECLARE_NATIVE_TYPE_KEY(rocks::PoseRetargetInput, ROCKS_POSERETARGETANIMATION_API)
