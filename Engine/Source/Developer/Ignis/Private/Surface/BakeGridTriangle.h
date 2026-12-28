#pragma once

#include "BakeGridGeometry.h"

#include <Base/Types.h>
#include <Core/Math/Vector2.h>

namespace rocks::bake_surface {

// 격자 texel 하나의 고정소수점 단위 수다(D3D 부분 픽셀 8 bit — 결정 IGD59).
inline constexpr int64 BakeGridSubtexels = 256;

// 격자에 놓은 삼각형이다(Docs/Design/Ignis 14.9.9절 "격자 덮기"). 꼭짓점은 1/256 texel 정수이고 변
// 함수는 정확한 int64다. 변 i는 꼭짓점 i의 맞은편이다(값 ÷ 넓이 = 꼭짓점 i의 무게중심).
struct BakeGridTriangle {
    int64 x[3] = {};
    int64 y[3] = {};
    // 넓이의 두 배다(부호 있음 — 0이 아니다).
    int64 area = 0;
};

// geometry의 삼각형 triangle을 한 변 side인 격자에 놓는다. 넓이 0, 유한하지 않은 UV, 절댓값이 2^20
// texel을 넘는 꼭짓점이면 거짓이다(아무 texel도 덮지 않는다). 꼭짓점 번호는 uvs 안이어야 한다.
ROCKS_IGNIS_API bool MakeBakeGridTriangle(const BakeGridGeometry& geometry, uint32 triangle,
                                          uint32 side, BakeGridTriangle& out) noexcept;

// 점 (px, py)(1/256 texel)의 변 edge 값이다. 넓이와 같은 부호면 변 안쪽이다.
int64 BakeGridEdge(const BakeGridTriangle& triangle, uint32 edge, int64 px, int64 py) noexcept;

// 점 position(texel)의 무게중심 (b1, b2)다. 삼각형 밖이면 외삽한 값이다. 결정적 부동소수 환경에서
// 부른다.
ROCKS_IGNIS_API Vec2 BakeGridBarycentrics(const BakeGridTriangle& triangle,
                                          const Vec2d& position) noexcept;

// position(texel)에서 가장 가까운 삼각형 위의 점(texel)이다. 안에 있으면 그대로다. 결정적 부동소수
// 환경에서 부른다.
ROCKS_IGNIS_API Vec2d ClosestBakeGridPoint(const BakeGridTriangle& triangle,
                                           const Vec2d& position) noexcept;

} // namespace rocks::bake_surface
