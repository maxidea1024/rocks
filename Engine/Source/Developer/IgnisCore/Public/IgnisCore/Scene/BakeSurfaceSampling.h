#pragma once

#include <Base/Types.h>

namespace rocks {

// 인스턴스 표면의 값이 놓인 방식이다(Docs/Design/Ignis 14.9.5절 "인스턴스 공간"). 파일에
// 저장하므로 값은 바꾸지 않는다.
// - Grid: 라이트맵 UV의 정사각 격자다(라이트맵 할당이 있는 인스턴스). SampleBakeSurfaceClamp로
//   읽는다. 재질 공간 표면도 격자이고 SampleBakeSurfaceWrap으로 읽는다.
// - Vertex: 메시 정점마다 값 하나다(할당이 없는 인스턴스). SampleBakeSurfaceVertices로 읽는다.
enum class BakeSurfaceSampling : uint8 {
    Grid = 0,
    Vertex = 1
};

} // namespace rocks
