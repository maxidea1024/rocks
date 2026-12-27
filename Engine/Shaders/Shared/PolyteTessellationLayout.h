// Polyte 변위 tessellation의 격자 한도다(Docs/Design/Polyte 9.3절). 셰이더는 Polyte/PolyteTessellation.rsh, C++는
// Renderer/PolyteTessellationReference다.
#pragma once

#include "ShaderStaticAssert.h"

#if defined(ROCKS_SHADER_MODEL_MAJOR)
#define ROCKS_POLYTE_TESSELLATION_CONSTANT static const uint
#else
#include <Base/Types.h>
namespace rocks::polyte_layout {
#define ROCKS_POLYTE_TESSELLATION_CONSTANT inline constexpr rocks::uint32
#endif

// patch 꼭짓점의 무게중심 좌표는 합이 이 값인 정수 셋이다. word 하나에 x | y << 16으로 담고 z는 나머지다. 이웃한 삼각형이
// 반올림에서 갈리지 않으려면 짝수여야 한다.
ROCKS_POLYTE_TESSELLATION_CONSTANT PolytePatchUnit = 32768u;
ROCKS_POLYTE_TESSELLATION_CONSTANT PolytePatchPlaceShift = 16u;
// 한 patch가 변 하나를 나누는 가장 큰 수와 그때의 작은 삼각형 수다.
ROCKS_POLYTE_TESSELLATION_CONSTANT PolytePatchMaxFactor = 8u;
ROCKS_POLYTE_TESSELLATION_CONSTANT PolytePatchMaxTriangles = 64u;
// 바탕 삼각형의 patch를 다시 나누는 횟수와, 그래서 변 하나에 줄 수 있는 가장 큰 factor다.
ROCKS_POLYTE_TESSELLATION_CONSTANT PolytePatchSplits = 3u;
ROCKS_POLYTE_TESSELLATION_CONSTANT PolyteMaxEdgeFactor = 4096u;

ROCKS_SHADER_STATIC_ASSERT(PolytePatchUnit % 2u == 0u, "both sides of an edge must round ties alike");
ROCKS_SHADER_STATIC_ASSERT(PolytePatchUnit < (1u << PolytePatchPlaceShift), "a corner packs into one word");
ROCKS_SHADER_STATIC_ASSERT(PolytePatchMaxTriangles == PolytePatchMaxFactor * PolytePatchMaxFactor,
                           "a uniform grid has the square of its factor triangles");
ROCKS_SHADER_STATIC_ASSERT(PolyteMaxEdgeFactor == PolytePatchMaxFactor * PolytePatchMaxFactor * PolytePatchMaxFactor *
                                                      PolytePatchMaxFactor,
                           "every split and the last grid multiply the factor");

#undef ROCKS_POLYTE_TESSELLATION_CONSTANT
#if !defined(ROCKS_SHADER_MODEL_MAJOR)
} // namespace rocks::polyte_layout
#endif
