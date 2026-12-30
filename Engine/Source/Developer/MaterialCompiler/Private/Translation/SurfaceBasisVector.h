#pragma once

#include <Base/Types.h>

namespace rocks::material::detail {

// 번역기가 스스로 넣는 표면 기저 값의 종류다(Docs/Design/MaterialSystem 6.9절 "표면 노멀 입력"
// 개정 149 — LoweringContext::SurfaceVertexBasis). 정점 노멀·정점 tangent다.
enum class SurfaceBasisVector : uint8 {
    Normal = 0,
    Tangent = 1
};

} // namespace rocks::material::detail
