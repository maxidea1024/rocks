#pragma once

#include <Base/Types.h>
#include <Core/Math/Transform.h>
#include <Core/Text/Name.h>

namespace rocks {

// 메시의 본이나 소켓 하나다(ControlRigBones::Create의 인자).
struct ControlRigBone {
    Name name;
    // 목록에서의 번호다. 앞의 본만 가리킨다. 없으면 −1이다.
    int32 parent = -1;
    // 부모 기준의 기준 자세다.
    Transform3d local;
    bool isSocket = false;
};

} // namespace rocks
