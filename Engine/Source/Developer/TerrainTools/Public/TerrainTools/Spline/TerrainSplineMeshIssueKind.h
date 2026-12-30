#pragma once

#include <Base/Types.h>

namespace rocks {

// spline의 메시를 제대로 놓지 못한 까닭이다(TerrainSplineMeshIssue).
enum class TerrainSplineMeshIssueKind : uint8 {
    // 메시를 읽지 못했다. 그 segment에는 전에 만든 메시를 그대로 두었다.
    UnreadableMesh,
    // 메시가 앞 축이나 옆 축으로 납작해 길이나 폭에 맞출 수 없다. 이 메시를 빼고 놓았다.
    FlatMesh,
    // 놓을 자리가 유한하지 않다. 그 segment에는 전에 만든 메시를 그대로 두었다.
    BadPlacement,
};

} // namespace rocks
