#pragma once

#include "BakeMaterialBatch.h"

#include <Core/Math/Vector2.h>

// 재질 공간 캔버스의 삼각형이다(Docs/Design/Ignis 14.9.2절 "정점 단계" — UE 내보내기 캔버스와 같은
// UV 0–1 사각형). T0 = (0, 0)·(1, 0)·(1, 1), T1 = (0, 0)·(1, 1)·(0, 1)이고 대각선은 (0, 0)–(1,
// 1)이다. 공급의 꼭짓점 값과 표면 데이터 생성의 덮기(IG4a5)가 이 상수를 함께 쓴다.
namespace rocks::bake_material {

inline constexpr uint32 BakeCanvasTriangles = 2;

inline constexpr Vec2 BakeCanvasUvs[BakeCanvasTriangles][BakeMaterialCorners] = {
    {Vec2(0.0f, 0.0f), Vec2(1.0f, 0.0f), Vec2(1.0f, 1.0f)},
    {Vec2(0.0f, 0.0f), Vec2(1.0f, 1.0f), Vec2(0.0f, 1.0f)}};

} // namespace rocks::bake_material
