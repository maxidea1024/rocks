#pragma once

#include <Base/Types.h>
#include <ControlRig/RigChildMotion.h>
#include <ControlRig/RigControlValue.h>
#include <ControlRig/RigPoseKind.h>
#include <ControlRig/RigSpace.h>
#include <Core/Math/Transform.h>

namespace rocks {

class RigHierarchy;

namespace detail {

// 요소가 자기 부모에서 갖는 값이다. 컨트롤이면 control만 쓴다. 각도가 한 바퀴를 넘은 것까지 남는다.
struct ControlRigElementValue {
    Transform3d local;
    RigControlValue control;

    friend bool operator==(const ControlRigElementValue& left,
                           const ControlRigElementValue& right) noexcept {
        return left.local.rotation == right.local.rotation &&
               left.local.translation == right.local.translation &&
               left.local.scale == right.local.scale && left.control == right.control;
    }
};

// element의 Current를 읽는다. 커브가 아니어야 한다.
ControlRigElementValue ReadRigElement(const RigHierarchy& rig, uint32 element) noexcept;
// 자식은 따라간다.
void WriteRigElement(RigHierarchy& rig, uint32 element,
                     const ControlRigElementValue& value) noexcept;

// 위치와 크기는 직선으로, 회전은 짧은 쪽으로 섞는다. weight가 1이면 target 그대로다.
Transform3d BlendRigTransforms(const Transform3d& base, const Transform3d& target,
                               float weight) noexcept;

// 0에서 1 밖의 가중을 끊는다. 수가 아니면 0이다.
ROCKS_CONTROLRIGANIMATION_API float RigLinkWeight(float weight) noexcept;

struct RigElementMove {
    Transform3d target;
    RigSpace space = RigSpace::Global;
    // 0에서 1이다. 1보다 작으면 부모 기준의 지금 자리와 섞는다.
    float weight = 1.0f;
    RigPoseKind pose = RigPoseKind::Current;
    RigChildMotion children = RigChildMotion::Follow;
};

// 거짓이면 바꾸지 않았다: 유한하지 않거나 회전의 길이가 0이다.
bool MoveRigElement(RigHierarchy& rig, uint32 element, const RigElementMove& move) noexcept;

} // namespace detail
} // namespace rocks
