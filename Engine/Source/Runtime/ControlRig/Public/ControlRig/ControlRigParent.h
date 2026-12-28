#pragma once

#include <ControlRig/RigElementKind.h>
#include <Core/Math/Vector3.h>
#include <Core/Text/Name.h>
#include <Meta/Annotations.h>

namespace rocks {

// 요소가 따르는 부모 하나다(Docs/Design/ControlRig 2.3절).
ROCKS_STRUCT()
struct ControlRigParent {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY(Edit, Category = "Parent") RigElementKind kind = RigElementKind::Bone;
    ROCKS_PROPERTY(Edit, Category = "Parent") Name name;
    // 이동, 회전, 크기를 따르는 정도다. 본과 채널은 부모를 그대로 따르므로 보지 않는다.
    ROCKS_PROPERTY(Edit, Category = "Parent") Vec3d weight = Vec3d::One();
};

} // namespace rocks
