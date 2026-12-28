#pragma once

#include <Base/Types.h>
#include <Core/Math/Quaternion.h>
#include <Core/Math/Vector3.h>
#include <IkRig/FullBodyIkBone.h>

namespace rocks {

// SolveFullBodyIk가 움직이는 본 하나다.
struct FullBodyIkNode {
    // 부모 노드의 번호다. 0번 노드가 맨 위이고 −1이다. 부모가 늘 앞이다. 풀지 않는 본이 사이에
    // 있으면 건너뛴다.
    int32 parent = -1;
    Vec3d position;
    // 단위여야 한다.
    Quatd rotation;
    // settings.bone은 보지 않는다.
    FullBodyIkBone settings;
};

} // namespace rocks
