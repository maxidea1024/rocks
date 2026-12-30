#pragma once

#include <Base/Types.h>

namespace rocks {

// DynamicMesh::Append가 붙인 요소의 시작 번호다. 붙은 번호는 원래 번호에 이 값을 더한 것이다.
struct MeshAppendOffsets {
    uint32 vertex = 0;
    uint32 edge = 0;
    uint32 triangle = 0;
};

} // namespace rocks
