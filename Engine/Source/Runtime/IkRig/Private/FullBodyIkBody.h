#pragma once

#include <Base/Types.h>
#include <Core/Math/Quaternion.h>
#include <Core/Math/Vector3.h>

namespace rocks {

// 막대 하나의 지금 자리다. 막대는 본과 풀 자식들의 가운데에 있고 본과 함께 돈다.
struct FullBodyIkBody {
    // 풀 자식의 수다. 막대가 없는 목표의 본도 센다.
    uint32 childCount = 0;
    // 켜진 목표와 맨 위 본 사이에 있다. 아니면 풀지 않고 부모를 따라간다.
    bool isUsed = false;
    // 자식이 여럿이거나, 맨 위 본이거나, 목표의 본이다. 목표의 사슬이 여기서 끝난다.
    bool endsChain = false;
    bool isInChain = false;
    // 사슬만 따로 풀 때 붙들어 둔다.
    bool isHeld = false;
    Vec3d position = Vec3d::Zero();
    Quatd rotation;
    Quatd inputRotation;
    Vec3d inputBonePosition = Vec3d::Zero();
    // 막대의 축에서 본 본의 자리다. 부모와 만나는 관절이기도 하다.
    Vec3d boneOffset = Vec3d::Zero();
    // 부모 막대의 축에서 본 관절의 자리다.
    Vec3d offsetInParent = Vec3d::Zero();
    // 입력 pose에서 풀 부모까지의 거리다.
    double length = 0.0;
    double inverseMass = 0.0;
};

} // namespace rocks
