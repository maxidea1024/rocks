#pragma once

#include "BakeSupplyPoint.h"

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Vector2.h>
#include <Core/Math/Vector3.h>

namespace rocks::bake_material {

struct BakeSupplyInstance;
struct BakeSupplyMesh;

// 광선이 소스 면에 맞은 점과 그 quad의 간격이다(Docs/Design/Ignis 14.9.12절 "표본점과 mip").
struct BakePointQuadHit {
    // 메시 안의 삼각형 번호다.
    uint32 triangle = 0;
    bool isFront = true;
    // 맞은 점의 무게중심 (b1, b2)다.
    Vec2d barycentric;
    // 맞은 점이 놓일 칸이다(quad 안의 번호 0–3, 행 우선).
    uint32 texel = 0;
    // 표본 사이의 world 간격(cm)이다: 오른쪽 칸까지와 아래 칸까지다.
    Vec3d stepX;
    Vec3d stepY;
    // 맞은 점의 표본 격자 자리다. 이웃 칸은 1씩 떨어진다.
    Vec2d position;
};

// hit에서 quad(0–15)의 네 칸을 만든다. 나머지 세 칸은 간격만큼 떨어진 점을 그 삼각형의 평면에
// 수직으로 내린 자리다: 스치는 각도에서도 간격이 표본 간격을 넘지 않는다. 삼각형 밖을 외삽할 수
// 있고, 넓이가 0인 삼각형은 네 칸이 같은 자리다(미분 0).
//
// 사용 예:
//   BakeSupplyPoint points[BakeMaterialLanes];
//   float barycentrics[BakeMaterialLanes * BakeMaterialBarycentrics];
//   for (uint32 quad = 0; quad < BakeMaterialQuads; ++quad) {
//       PlaceBakePointQuad(mesh, instance, hits[quad], quad, points, barycentrics);
//   }
// points는 BakeMaterialLanes개, barycentrics는 그 두 배다. hit.triangle은 메시 안이어야 한다.
ROCKS_IGNIS_API void PlaceBakePointQuad(const BakeSupplyMesh& mesh,
                                        const BakeSupplyInstance& instance,
                                        const BakePointQuadHit& hit, uint32 quad,
                                        Span<BakeSupplyPoint> points,
                                        Span<float> barycentrics) noexcept;

} // namespace rocks::bake_material
