#pragma once

#include "BakeMaterialBatch.h"
#include "BakeSupplyPoint.h"
#include "BakeSupplyQuad.h"

#include <Core/Containers/Span.h>

// 묶음의 칸이 놓인 자리다(Docs/Design/Ignis 14.9.3절 "지금 자리"). 부르는 쪽이 묶음마다
// BakeMaterialSupply::SetPlace로 준다. barycentrics·resultLanes와 함께 만든다(14.9.5절 "묶음
// 조립").
namespace rocks::bake_material {

// quad가 있는 묶음의 한 변 quad 수와 quad 수다.
inline constexpr uint32 BakeMaterialQuadSide = BakeMaterialGridSide / BakeMaterialQuadLanes;
inline constexpr uint32 BakeMaterialQuads = BakeMaterialQuadSide * BakeMaterialQuadSide;
// quad 하나의 칸 수다.
inline constexpr uint32 BakeMaterialQuadTexels = BakeMaterialQuadLanes * BakeMaterialQuadLanes;

// quad 번호와 그 안의 칸(0–3, 행 우선)의 칸 번호다.
inline uint32 BakeMaterialQuadLane(uint32 quad, uint32 texel) noexcept {
    const uint32 x =
        (quad % BakeMaterialQuadSide) * BakeMaterialQuadLanes + texel % BakeMaterialQuadLanes;
    const uint32 y =
        (quad / BakeMaterialQuadSide) * BakeMaterialQuadLanes + texel / BakeMaterialQuadLanes;
    return y * BakeMaterialGridSide + x;
}

struct BakeSupplyPlace {
    // 격자 묶음의 quad 16개다(칸 (x, y)의 quad = (y / 2) × 4 + x / 2). 정점 묶음은 비운다.
    Span<const BakeSupplyQuad> quads;
    // 정점 묶음의 칸마다 정점 번호다(칸 수 이상, BakeMaterialLanes 이하). 격자 묶음은 비운다.
    Span<const uint32> vertices;
    // 점 묶음의 칸마다 자리다(칸 수 이상, BakeMaterialLanes 이하 — 인스턴스 공간뿐이다). 나머지
    // 묶음은 비운다.
    Span<const BakeSupplyPoint> points;
    // PointQuad 묶음의 칸마다 자리다(늘 BakeMaterialLanes개 — 인스턴스 공간뿐이다). quad의 네 칸은
    // 삼각형과 앞뒤가 같아야 한다. 나머지 묶음은 비운다.
    Span<const BakeSupplyPoint> pointQuads;
};

} // namespace rocks::bake_material
