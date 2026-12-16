#pragma once

#include <Core/Result.h>

#include "ClothConvexBuilder.h"

namespace rocks {

struct CollisionConvex;
struct ConvexGeometry;

} // namespace rocks

namespace rocks::cloth_convex {

// 11.5.8절: convex 원소 하나의 UE 쿠킹 FConvex 면이다. 점(LoadConvexGeometry로 읽은 원소 공간
// 값)을 원소 transform으로 굽고(Mesh BakeConvexPoints — UE GetCookInfoConvex) float로 좁혀 Chaos
// convex 면을 만든다(UE FConvex(점, 0) — MakeClothConvexFaces). 원소 transform을 쓰지 못해 단위로
// 구우면 Warning을 남긴다. hull을 만들 수 없으면 out이 빈다(빌더가 Warning을 남긴다). physics asset
// 추출(11.5.8절)과 환경 convex 캐시(11.7.7절)가 같이 쓴다. 오류: 할당 실패.
Result<void> MakeClothConvexFromElement(const CollisionConvex& element,
                                        const ConvexGeometry& geometry,
                                        ClothConvexFaces& out) noexcept;

} // namespace rocks::cloth_convex
