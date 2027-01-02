#pragma once

#include <Base/Types.h>
#include <Core/Math/Vector3.h>

namespace rocks {

// 스킨을 묶을 본 하나다(Docs/Design/MeshModeling 5.3절 — UE SkinBinding::FBonePoseInfo). 번호는
// 메시의 본 계층에서의 번호다.
struct MeshBindBone {
    // 기준 자세에서 본의 자리다. 메시와 같은 좌표다.
    Vec3d position{};
    // 부모 본의 번호다. 루트는 음수이고, 나머지는 제 번호보다 작다.
    int32 parent = -1;
};

} // namespace rocks
