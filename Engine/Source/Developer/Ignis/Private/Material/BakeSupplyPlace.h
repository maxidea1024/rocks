#pragma once

#include "BakeMaterialBatch.h"
#include "BakeSupplyPoint.h"
#include "BakeSupplyQuad.h"

#include <Core/Containers/Span.h>

// 묶음의 칸이 놓인 자리다(Docs/Design/Ignis 14.9.3절 "지금 자리"). 부르는 쪽이 묶음마다
// BakeMaterialSupply::SetPlace로 준다. barycentrics·resultLanes와 함께 만든다(14.9.5절 "묶음
// 조립").
namespace rocks::bake_material {

// 격자 묶음의 한 변 quad 수와 quad 수다.
inline constexpr uint32 BakeMaterialQuadSide = BakeMaterialGridSide / BakeMaterialQuadLanes;
inline constexpr uint32 BakeMaterialQuads = BakeMaterialQuadSide * BakeMaterialQuadSide;

struct BakeSupplyPlace {
    // 격자 묶음의 quad 16개다(칸 (x, y)의 quad = (y / 2) × 4 + x / 2). 정점 묶음은 비운다.
    Span<const BakeSupplyQuad> quads;
    // 정점 묶음의 칸마다 정점 번호다(칸 수 이상, BakeMaterialLanes 이하). 격자 묶음은 비운다.
    Span<const uint32> vertices;
    // 점 묶음의 칸마다 자리다(칸 수 이상, BakeMaterialLanes 이하 — 인스턴스 공간뿐이다). 나머지
    // 묶음은 비운다.
    Span<const BakeSupplyPoint> points;
};

} // namespace rocks::bake_material
