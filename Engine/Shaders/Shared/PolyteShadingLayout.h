// Polyte 셰이딩 bin, 머티리얼 깊이, 타일 목록의 배치다(Docs/Design/Polyte 6.2절).
#pragma once

#if defined(ROCKS_SHADER_MODEL_MAJOR)
#define ROCKS_POLYTE_SHADING_CONSTANT static const uint
#else
#include <Base/Types.h>
namespace rocks::polyte_layout {
#define ROCKS_POLYTE_SHADING_CONSTANT inline constexpr rocks::uint32
#endif

// ---- 섹션 상태 word의 위 16 bit ----
// 0은 "셰이딩하지 않음"이다.
ROCKS_POLYTE_SHADING_CONSTANT PolyteSectionBinShift = 16u;
ROCKS_POLYTE_SHADING_CONSTANT PolyteShadingBinLimit = 1u << 16u;
// 머티리얼 깊이는 bin 번호 / PolyteShadingBinLimit이다. float에 정확히 담긴다.

// ---- 타일 ----
// 한 변의 픽셀 수와, 타일 하나를 그리는 정점 수(삼각형 둘)다.
ROCKS_POLYTE_SHADING_CONSTANT PolyteShadingTileSize = 8u;
ROCKS_POLYTE_SHADING_CONSTANT PolyteShadingTilePixels = 64u;
ROCKS_POLYTE_SHADING_CONSTANT PolyteShadingTileVertices = 6u;
// 타일 목록의 원소는 타일 x | y << 16이다.
ROCKS_POLYTE_SHADING_CONSTANT PolyteShadingTileShift = 16u;

// ---- bin 상태(PolyteBinState): bin마다 word 셋 ----
// 타일 수, 목록의 시작, 지금까지 적은 수다. bin 0의 시작 자리는 나눠 준 목록의 끝이다.
ROCKS_POLYTE_SHADING_CONSTANT PolyteBinStateWords = 3u;
ROCKS_POLYTE_SHADING_CONSTANT PolyteBinStateCount = 0u;
ROCKS_POLYTE_SHADING_CONSTANT PolyteBinStateStart = 1u;
ROCKS_POLYTE_SHADING_CONSTANT PolyteBinStateWritten = 2u;

// ---- 간접 인자(PolyteBinArguments): bin마다 DrawIndirectArguments 하나 ----
ROCKS_POLYTE_SHADING_CONSTANT PolyteBinArgumentWords = 4u;
ROCKS_POLYTE_SHADING_CONSTANT PolyteBinArgsGroupSize = 64u;

// ---- 머티리얼 래스터의 cluster 목록(5.7.2절) ----
// bin 상태 뒤에 목록이 이어진다. 그룹 하나가 맡는 cluster 수다.
ROCKS_POLYTE_SHADING_CONSTANT PolyteMaterialClusterGroupSize = 64u;
// 칸 수에 더하는 플래그다: 고정 기능 섹션도 자기 bin의 칸에 넣는다(5.8.4절).
ROCKS_POLYTE_SHADING_CONSTANT PolyteListEveryBin = 1u << 31u;
// voxel을 가진 메시가 있다(10.6.5절). 보통은 view의 마지막 칸이 voxel이고, PolyteListEveryBin이면
// 자기 bin의 칸에 삼각형과 섞여 든다.
ROCKS_POLYTE_SHADING_CONSTANT PolyteListVoxels = 1u << 30u;
// 모든 view가 줄을 함께 쓴다: 줄 번호가 칸 번호다. 가상 그림자는 어느 view든 풀 하나에 그리므로
// view마다 나누지 않는다(VirtualShadows 5.4절).
ROCKS_POLYTE_SHADING_CONSTANT PolyteListSharedRows = 1u << 29u;
// 줄이 두 배다: 앞쪽 절반은 하드웨어, 뒤쪽 절반(절반 + bin)은 compute가 그리는 삼각형 묶음의
// 목록이다 (13.7.1절, Shared/PolyteMaterialRasterLayout.h). 변위 섹션이 뒤쪽에 든다.
ROCKS_POLYTE_SHADING_CONSTANT PolyteListComputeRows = 1u << 28u;
// 칸 수와 함께 쓰는 플래그 전부다.
ROCKS_POLYTE_SHADING_CONSTANT PolyteListFlags =
    PolyteListEveryBin | PolyteListVoxels | PolyteListSharedRows | PolyteListComputeRows;

// ---- bin의 플래그(PolyteBinFlags) ----
ROCKS_POLYTE_SHADING_CONSTANT PolyteBinReceivesDecals = 1u;

#undef ROCKS_POLYTE_SHADING_CONSTANT
#if !defined(ROCKS_SHADER_MODEL_MAJOR)
} // namespace rocks::polyte_layout
#endif
