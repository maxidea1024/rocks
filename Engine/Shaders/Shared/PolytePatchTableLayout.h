// 변위 patch의 나누기 표가 든 버퍼의 배치다(Docs/Design/Polyte 13.5절). C++는 Renderer/PolytePatchTable이
// 채운다.
#pragma once

#include "ShaderStaticAssert.h"

#if defined(ROCKS_SHADER_MODEL_MAJOR)
#define ROCKS_POLYTE_PATCH_TABLE_CONSTANT static const uint
#else
#include <Base/Types.h>
namespace rocks::polyte_layout {
#define ROCKS_POLYTE_PATCH_TABLE_CONSTANT inline constexpr rocks::uint32
#endif

// 표가 담는 가장 큰 factor다. patch 표, 바로 그리는 표의 차례다.
ROCKS_POLYTE_PATCH_TABLE_CONSTANT PolytePatchTableFactor = 14u;
ROCKS_POLYTE_PATCH_TABLE_CONSTANT PolyteImmediatePatchFactor = 8u;
// patch 표의 한 조합에 드는 가장 많은 꼭짓점과 삼각형, 바로 그리는 표의 가장 많은 항목이다.
ROCKS_POLYTE_PATCH_TABLE_CONSTANT PolytePatchTableMaxVertices = 120u;
ROCKS_POLYTE_PATCH_TABLE_CONSTANT PolytePatchTableMaxTriangles = 196u;
ROCKS_POLYTE_PATCH_TABLE_CONSTANT PolyteImmediatePatchMaxTriangles = 66u;
// 바로 그리는 표에서 항목 i의 나머지 두 꼭짓점은 i보다 많아야 이만큼 앞의 항목이 낸 것이다.
ROCKS_POLYTE_PATCH_TABLE_CONSTANT PolyteImmediatePatchWindow = 31u;

// 조합의 번호: factor를 큰 것부터 x, y, z라 하면 (x − 1) | (y − 1) << 4 | (z − 1) << 8이다.
ROCKS_POLYTE_PATCH_TABLE_CONSTANT PolytePatternFactorBits = 4u;
ROCKS_POLYTE_PATCH_TABLE_CONSTANT PolytePatternCount = 4096u;
// 조합마다 word 둘이다: 자료가 시작하는 word, 꼭짓점의 수 | 삼각형의 수 << 16. 없는 조합은 둘 다 0이다.
// patch 표의 것 다음에 바로 그리는 표의 것이 있고, 그 뒤가 자료다.
ROCKS_POLYTE_PATCH_TABLE_CONSTANT PolytePatternWords = 2u;
ROCKS_POLYTE_PATCH_TABLE_CONSTANT PolytePatternTriangleShift = 16u;
ROCKS_POLYTE_PATCH_TABLE_CONSTANT PolytePatternVertexMask = 0xffffu;
ROCKS_POLYTE_PATCH_TABLE_CONSTANT PolyteImmediatePatternStart = 8192u;
ROCKS_POLYTE_PATCH_TABLE_CONSTANT PolytePatternDataStart = 16384u;

// 자료: 꼭짓점마다 무게중심 좌표(x | y << 16, PolyteTessellationLayout.h의 PolytePatchUnit), 그다음 삼각형마다
// 꼭짓점 번호 셋(10 bit씩)이다.
ROCKS_POLYTE_PATCH_TABLE_CONSTANT PolytePatternIndexBits = 10u;
ROCKS_POLYTE_PATCH_TABLE_CONSTANT PolytePatternIndexMask = 1023u;

ROCKS_SHADER_STATIC_ASSERT(PolytePatternCount == 1u << (PolytePatternFactorBits * 3u),
                           "a pattern number holds three factors");
ROCKS_SHADER_STATIC_ASSERT(PolytePatchTableFactor <= 1u << PolytePatternFactorBits,
                           "a factor fits in its bits");
ROCKS_SHADER_STATIC_ASSERT(PolyteImmediatePatternStart == PolytePatternCount * PolytePatternWords,
                           "the immediate patterns follow the patch patterns");
ROCKS_SHADER_STATIC_ASSERT(PolytePatternDataStart == PolyteImmediatePatternStart * 2u,
                           "the data follows both pattern lists");
ROCKS_SHADER_STATIC_ASSERT(PolytePatchTableMaxTriangles ==
                               PolytePatchTableFactor * PolytePatchTableFactor,
                           "no pattern has more triangles than the regular grid");

#undef ROCKS_POLYTE_PATCH_TABLE_CONSTANT
#if !defined(ROCKS_SHADER_MODEL_MAJOR)
} // namespace rocks::polyte_layout
#endif
