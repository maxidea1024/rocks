#pragma once

#include <Core/Math/Vector3.h>
#include <Core/Text/StringView.h>

namespace rocks {

// 거울에 비출 본 하나다(Docs/Design/MeshModeling 7.5절). name은 쓰는 동안 살아 있어야 한다.
struct MeshMirrorBone {
    StringView name{};
    // 기준 자세에서 메시 공간의 자리다.
    Vec3d position{};
};

} // namespace rocks
