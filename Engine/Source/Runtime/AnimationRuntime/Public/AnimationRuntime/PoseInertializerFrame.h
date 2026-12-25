#pragma once

#include <Core/Math/Transform.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class PoseSkeleton;
class RequiredBones;

// PoseInertializer가 읽는 한 프레임의 상태다. 포인터는 부르는 동안만 살아 있으면 된다.
struct PoseInertializerFrame {
    // null이 아니다.
    const PoseSkeleton* bones = nullptr;
    // 이번에 계산한 본이다. null이 아니다.
    const RequiredBones* required = nullptr;
    Transform componentToWorld = Transform::Identity();
    // 컴포넌트의 Actor가 붙어 있는 Actor를 구별하는 값이다. 붙어 있지 않으면 비어 있다.
    ObjectHandle attachParent;
    // root 본이 한 프레임에 이보다 멀리(cm) 옮겨지면 텔레포트로 본다. 0 이하면 보지 않는다.
    float teleportDistance = 0.0f;
};

} // namespace rocks
