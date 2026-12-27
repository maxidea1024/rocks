#pragma once

#include <Base/Types.h>

namespace rocks {

// CheckMesh가 보는 규칙이다(Docs/Design/DynamicMesh 5.3.1절). 괄호는 MeshCheckIssue::element가
// 가리키는 요소다.
enum class MeshCheckRule : uint8 {
    None,
    // 삼각형이 없는 정점이나 같은 정점 둘을 쓴다(삼각형).
    TriangleVertices,
    // 삼각형의 모서리가 없거나, 다른 두 정점을 잇거나, 이 삼각형을 가리키지 않는다(삼각형).
    TriangleEdges,
    // 모서리의 정점이 없거나 작은 번호가 먼저가 아니다(모서리).
    EdgeVertices,
    // 모서리의 삼각형이 없거나 둘이 같거나 이 모서리를 쓰지 않는다(모서리).
    EdgeTriangles,
    // 정점의 모서리 고리가 끊겼거나 앞뒤와 개수가 맞지 않는다(정점).
    EdgeRing,
    // 정점에 적힌 삼각형 수가 실제와 다르다(정점).
    TriangleCount,
    // 같은 두 정점을 잇는 모서리가 둘이다(모서리).
    DuplicateEdge,
    // 위치가 유한하지 않다(정점).
    Position,
    // 코너 값 층에서 원소 셋이 모두 있거나 없지 않거나, 다른 정점의 원소를 쓰거나, 지운 삼각형에
    // 값이 남았다(삼각형).
    LayerCorners,
    // 원소에 적힌 삼각형 수가 실제와 다르거나, 쓰지 않는 원소에 정점이 남았다(원소).
    LayerElements,
    // allowBowties를 껐는데 두 부채꼴이 나눠 쓰는 정점이 있다(정점).
    Bowtie,
    // allowOppositeOrientation을 껐는데 두 삼각형의 도는 방향이 다르다(모서리).
    Orientation
};

} // namespace rocks
