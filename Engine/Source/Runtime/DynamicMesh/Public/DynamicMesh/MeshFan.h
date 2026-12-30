#pragma once

#include <Base/Types.h>

namespace rocks {

// 한 정점 둘레에서 모서리로 이어진 삼각형 묶음이다(DynamicMesh::VertexFans).
struct MeshFan {
    // 삼각형 배열의 시작 위치와 개수다.
    uint32 first = 0;
    uint32 count = 0;
    // 마지막 삼각형이 첫 삼각형과 이어진다.
    bool closed = false;
};

} // namespace rocks
