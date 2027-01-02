#pragma once

#include <Base/Types.h>

namespace rocks {

// 메시에서 고를 수 있는 요소다(Docs/Design/MeshModeling 7.2절).
enum class MeshElementKind : uint8 {
    Vertex,
    Edge,
    Triangle
};

} // namespace rocks
