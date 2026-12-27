#pragma once

namespace rocks {

// DynamicMesh::MergeEdges의 옵션이다.
struct MeshEdgeMergeOptions {
    // 두 모서리의 끝점을 짝지었을 때 엇갈린 짝보다 멀면 OrientationMismatch로 거부한다. 떨어져
    // 있는 두 모서리를 일부러 붙일 때 끈다.
    bool checkPositions = true;
};

} // namespace rocks
