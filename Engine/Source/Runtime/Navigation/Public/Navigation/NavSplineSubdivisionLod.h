#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// spline modifier가 spline을 직선 조각으로 펼 때의 세밀도다(Docs/Design/EngineRuntime 42.4.3절 —
// UE ESubdivisionLOD). 조절점이 직선에서 벗어날 수 있는 거리(cm)가 Low 500, Medium 250, High 100,
// Ultra 10이다 — 세밀할수록 조각(area modifier)이 많다.
ROCKS_ENUM()
enum class NavSplineSubdivisionLod : uint8 {
    Low,
    Medium,
    High,
    Ultra
};

} // namespace rocks
