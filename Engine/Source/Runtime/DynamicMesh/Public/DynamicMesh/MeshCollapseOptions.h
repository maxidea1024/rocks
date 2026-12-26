#pragma once

namespace rocks {

// 기본으로 막는 접기를 여는 값이다(UE FCollapseEdgeOptions — Docs/Design/DynamicMesh 5.4절).
struct MeshCollapseOptions {
    // 모서리가 삼각형 구멍의 한 변일 때 접어서 구멍을 메운다.
    bool allowHoleCollapse = false;
    // 두 끝이 모두 경계에 닿는 안쪽 모서리를 접는다. 메시가 한 정점에서만 이어질 수 있다.
    bool allowBoundaryBridge = false;
    // 접으면 두 삼각형이 앞뒤로 포개지는 것을 받아들인다. 사면체와 한 면이 뚫린 사면체다.
    bool allowTetrahedronCollapse = false;
};

} // namespace rocks
