#pragma once

#include <Core/Containers/Span.h>
#include <PolyteBuild/PolyteClusterSet.h>

// cluster의 삼각형과 정점을 색인 창에 맞게 다시 줄세운다(Docs/Design/Polyte 3.2절, UE
// NaniteEncodeConstrain.cpp).
namespace rocks::polyte_build {

struct WindowOrder {
    // 새 정점마다의 원래 정점 번호다. 창을 벗어난 정점은 되풀이된다.
    uint8 vertices[PolyteClusterMaxTriangles * 3] = {};
    uint32 vertexCount = 0;
    // 새 차례의 삼각형마다 원래 삼각형 번호와 새 정점 번호 셋이다. 도는 방향은 그대로다.
    uint8 sources[PolyteClusterMaxTriangles] = {};
    uint16 corners[PolyteClusterMaxTriangles][3] = {};
    uint32 triangleCount = 0;
};

// chosen에 든 삼각형(원래 번호, 섹션이 같은 것끼리 모여 있어야 한다)을 줄세운다. 정점은 처음 쓰는
// 차례로 번호를 받고, 삼각형마다 (그때까지 가장 큰 번호 − 꼭짓점 번호) < 32가 된다. 섹션의 차례는
// 그대로다. 정점은 256개를 넘을 수 있다. 부르는 쪽이 나눈다.
ROCKS_POLYTEBUILD_API void OrderForWindow(Span<const uint8> triangles, Span<const uint16> sections,
                                          Span<const uint8> chosen, WindowOrder& out) noexcept;

} // namespace rocks::polyte_build
