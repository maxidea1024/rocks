#pragma once

namespace rocks {

// NavMesh::AppendDebugGeometry가 꺼낼 칸이다. 끈 칸은 계산하지 않는다.
struct NavDebugGeometryOptions {
    bool triangles = true;
    bool polyEdges = true;
    bool boundaryEdges = true;
    bool links = true;
    bool polygons = true;
};

} // namespace rocks
