// Polyte 변위 tessellation의 격자 한도와 버퍼의 배치다(Docs/Design/Polyte 9.3–9.4절). 셰이더는
// Polyte/PolyteTessellation.rsh와 Polyte/PolyteTessellate.rsf, C++는
// Renderer/PolyteTessellationReference와 Renderer/PolyteTessellateGpu다.
#pragma once

#include "ShaderStaticAssert.h"

#if defined(ROCKS_SHADER_MODEL_MAJOR)
#define ROCKS_POLYTE_TESSELLATION_CONSTANT static const uint
#else
#include <Base/Types.h>
namespace rocks::polyte_layout {
#define ROCKS_POLYTE_TESSELLATION_CONSTANT inline constexpr rocks::uint32
#endif

// patch 꼭짓점의 무게중심 좌표는 합이 이 값인 정수 셋이다. word 하나에 x | y << 16으로 담고 z는
// 나머지다. 이웃한 삼각형이 반올림에서 갈리지 않으려면 짝수여야 한다.
ROCKS_POLYTE_TESSELLATION_CONSTANT PolytePatchUnit = 32768u;
ROCKS_POLYTE_TESSELLATION_CONSTANT PolytePatchPlaceShift = 16u;
// 한 patch가 변 하나를 나누는 가장 큰 수와 그때의 작은 삼각형 수다.
ROCKS_POLYTE_TESSELLATION_CONSTANT PolytePatchMaxFactor = 8u;
ROCKS_POLYTE_TESSELLATION_CONSTANT PolytePatchMaxTriangles = 64u;
// 바탕 삼각형의 patch를 다시 나누는 횟수와, 그래서 변 하나에 줄 수 있는 가장 큰 factor다.
ROCKS_POLYTE_TESSELLATION_CONSTANT PolytePatchSplits = 3u;
ROCKS_POLYTE_TESSELLATION_CONSTANT PolyteMaxEdgeFactor = 4096u;

// ---- 버퍼 polyteTessellation ----
// 차례로 카운터, 줄마다의 상태(PolyteShadingLayout.h의 PolyteBinState), cluster 목록, 나눌 patch,
// 완성 patch, 작은 삼각형이다. 뒤 넷의 시작 word는 root 상수가 준다.
//
// 카운터: 넣으려 한 cluster와 나눌 patch, 이번에 나눌 구간, 넣으려 한 완성 patch와 작은 삼각형의
// 수(용량을 넘을 수 있다), 완성 patch가 시작하는 word다(그리는 셰이더는 root 상수를 받지 않는다).
// 그 뒤는 본 patch 모두의 작은 삼각형 수(자리가 없어 버린 patch도 센다)와, 넘쳐서 다시 나눌 때
// factor에 곱하는 배율(float의 bit)이다. 배율이 0이면 다시 나누지 않는다.
ROCKS_POLYTE_TESSELLATION_CONSTANT PolyteTessellationClusters = 0u;
ROCKS_POLYTE_TESSELLATION_CONSTANT PolyteTessellationPending = 1u;
ROCKS_POLYTE_TESSELLATION_CONSTANT PolyteTessellationLevelBegin = 2u;
ROCKS_POLYTE_TESSELLATION_CONSTANT PolyteTessellationLevelEnd = 3u;
ROCKS_POLYTE_TESSELLATION_CONSTANT PolyteTessellationPatches = 4u;
ROCKS_POLYTE_TESSELLATION_CONSTANT PolyteTessellationTriangles = 5u;
ROCKS_POLYTE_TESSELLATION_CONSTANT PolyteTessellationPatchStart = 6u;
ROCKS_POLYTE_TESSELLATION_CONSTANT PolyteTessellationWanted = 7u;
ROCKS_POLYTE_TESSELLATION_CONSTANT PolyteTessellationRefit = 8u;
ROCKS_POLYTE_TESSELLATION_CONSTANT PolyteTessellationHeaderWords = 12u;
// 나눌 patch: 바탕 삼각형(visibility의 아래 word와 같은 꼴), 꼭짓점 셋이다.
ROCKS_POLYTE_TESSELLATION_CONSTANT PolytePendingPatchWords = 4u;
// 완성 patch: 위의 넷과, 줄 번호 | factor 셋(4 bit씩)이다.
ROCKS_POLYTE_TESSELLATION_CONSTANT PolytePatchWords = 5u;
ROCKS_POLYTE_TESSELLATION_CONSTANT PolytePatchRowBits = 20u;
ROCKS_POLYTE_TESSELLATION_CONSTANT PolytePatchMaxRows = 1u << 20u;
ROCKS_POLYTE_TESSELLATION_CONSTANT PolytePatchFactorBits = 4u;
ROCKS_POLYTE_TESSELLATION_CONSTANT PolytePatchFactorMask = 15u;
// 작은 삼각형: patch 안 번호(6 bit) | 완성 patch의 번호다.
ROCKS_POLYTE_TESSELLATION_CONSTANT PolyteMicroPatchShift = 6u;
ROCKS_POLYTE_TESSELLATION_CONSTANT PolyteMicroTriangleMask = 63u;
// 완성 patch마다 작은 삼각형이 많아야 64개라, 이보다 크면 목록에 든 것만 세도 32 bit를 넘을 수
// 있다. PolyteTessellationWanted는 버린 patch도 세므로 이보다 작아도 넘을 수 있지만, 그때는 patch의
// 수가 이미 용량을 넘는다.
ROCKS_POLYTE_TESSELLATION_CONSTANT PolyteMaxPatches = 1u << 25u;

// ---- 표 polyteDisplacement: 줄마다 float4 둘 ----
// 변위 값(PolyteDisplacementRow)과, (factor 배율, 가까운 평면(cm), 그림자면 1, 0)이다.
ROCKS_POLYTE_TESSELLATION_CONSTANT PolyteDisplacementFloat4Count = 2u;

// ---- PolyteTessellateArgsCompute가 만드는 인자(root 상수 polyteTessellationLimits.z) ----
ROCKS_POLYTE_TESSELLATION_CONSTANT PolyteTessellationArgsTriangles = 0u;
ROCKS_POLYTE_TESSELLATION_CONSTANT PolyteTessellationArgsSplit = 1u;
ROCKS_POLYTE_TESSELLATION_CONSTANT PolyteTessellationArgsList = 2u;
// 넘쳤으면 카운터를 비우고 줄을 지울 인자를, 아니면 0을 적는다. 다음 것은 다시 나눌 때만 0이
// 아니다.
ROCKS_POLYTE_TESSELLATION_CONSTANT PolyteTessellationArgsRefit = 3u;
ROCKS_POLYTE_TESSELLATION_CONSTANT PolyteTessellationArgsRefitTriangles = 4u;
// CS들의 그룹 하나가 맡는 thread 수다. 나누는 CS는 그룹 하나가 patch 하나를 맡는다.
ROCKS_POLYTE_TESSELLATION_CONSTANT PolyteTessellationGroupSize = 64u;

ROCKS_SHADER_STATIC_ASSERT(PolytePatchUnit % 2u == 0u,
                           "both sides of an edge must round ties alike");
ROCKS_SHADER_STATIC_ASSERT(PolytePatchUnit < (1u << PolytePatchPlaceShift),
                           "a corner packs into one word");
ROCKS_SHADER_STATIC_ASSERT(PolytePatchMaxTriangles == PolytePatchMaxFactor * PolytePatchMaxFactor,
                           "a uniform grid has the square of its factor triangles");
ROCKS_SHADER_STATIC_ASSERT(PolyteMaxEdgeFactor == PolytePatchMaxFactor * PolytePatchMaxFactor *
                                                      PolytePatchMaxFactor * PolytePatchMaxFactor,
                           "every split and the last grid multiply the factor");
ROCKS_SHADER_STATIC_ASSERT(PolytePatchRowBits + PolytePatchFactorBits * 3u == 32u,
                           "the row and the three factors fill one word");
ROCKS_SHADER_STATIC_ASSERT(PolytePatchMaxFactor <= PolytePatchFactorMask,
                           "a factor fits in its bits");
ROCKS_SHADER_STATIC_ASSERT(PolytePatchMaxTriangles == PolyteMicroTriangleMask + 1u,
                           "a triangle of the largest patch fits in its bits");
ROCKS_SHADER_STATIC_ASSERT(PolyteTessellationGroupSize == PolytePatchMaxTriangles,
                           "one group handles every triangle of one patch");

#undef ROCKS_POLYTE_TESSELLATION_CONSTANT
#if !defined(ROCKS_SHADER_MODEL_MAJOR)
} // namespace rocks::polyte_layout
#endif
