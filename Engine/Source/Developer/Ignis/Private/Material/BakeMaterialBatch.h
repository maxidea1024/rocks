#pragma once

#include <Base/Types.h>

// 해석기 묶음이다(Docs/Design/Ignis 14.9.2절 "묶음"). 표본점 64개를 한 번에 평가한다.
namespace rocks::bake_material {

// 묶음 하나의 칸 수다(격자 8 × 8 tile 또는 정점 64개).
inline constexpr uint32 BakeMaterialLanes = 64;

enum class BakeMaterialBatchKind : uint8 {
    // 격자 8 × 8 tile이다(2 × 2 quad 16개 — GPU 픽셀 quad 배치, 칸 배치는 IG4a2b 미분이 정한다).
    Grid = 0,
    // 정점 묶음이다(quad가 없다 — 미분 0, IGN021).
    Vertex = 1
};

struct BakeMaterialBatch {
    BakeMaterialBatchKind kind = BakeMaterialBatchKind::Grid;
    // 평가하는 칸 수다(1–64). 격자는 늘 64다(격자 밖 helper 칸도 평가한다). 정점 묶음의 마지막
    // 묶음만 더 적을 수 있다.
    uint32 laneCount = BakeMaterialLanes;
};

} // namespace rocks::bake_material
