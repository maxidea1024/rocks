// 가상 그림자에 보통 메시를 그리는 목록의 배치다(Docs/Design/VirtualShadows 5.5절). C++와 셰이더가
// 함께 쓴다. 자리는 모두 uint(4 byte) 단위다.
#pragma once

#include "ShaderStaticAssert.h"
#include "VirtualShadowLayout.h"

#if defined(ROCKS_SHADER_MODEL_MAJOR)
#define ROCKS_VIRTUAL_SHADOW_CONSTANT static const uint
#else
#include <Base/Types.h>
namespace rocks::render::virtual_shadow_layout {
#define ROCKS_VIRTUAL_SHADOW_CONSTANT inline constexpr rocks::uint32
#endif

// ---- CPU가 올리는 입력: 인스턴스 구간의 묶음, 구간(둘 다 InstanceRunLayout.h), 갈래, 그리기 목록,
// 광원, 카메라, 그리기의 틀이 차례로 이어진다(14.3절) ----
// 갈래: 플래그(PolyteCullLayout.h의 후보와 같다. GPU Scene 행의 자리는 0이다), 광원 번호, 그리기
// 목록에서의 시작과 수다. 구간의 payload가 갈래의 번호이고 mask가 맵 mask다.
ROCKS_VIRTUAL_SHADOW_CONSTANT VirtualShadowMeshGroupWords = 4u;
ROCKS_VIRTUAL_SHADOW_CONSTANT VirtualShadowMeshGroupFlags = 0u;
ROCKS_VIRTUAL_SHADOW_CONSTANT VirtualShadowMeshGroupLight = 1u;
ROCKS_VIRTUAL_SHADOW_CONSTANT VirtualShadowMeshGroupFirstDraw = 2u;
ROCKS_VIRTUAL_SHADOW_CONSTANT VirtualShadowMeshGroupDrawCount = 3u;
// 광원: 첫 맵 번호, 그리기 거리를 재는 카메라의 시작과 수(0이면 재지 않는다)다.
ROCKS_VIRTUAL_SHADOW_CONSTANT VirtualShadowMeshLightWords = 3u;
// 카메라: 화면 카메라에서 잰 위치(float 셋, cm)다.
ROCKS_VIRTUAL_SHADOW_CONSTANT VirtualShadowMeshCameraWords = 3u;
// 그리기의 틀: 인덱스 수, 첫 인덱스, 항목 하나의 인스턴스 수(입자만 1이 아니다)다.
ROCKS_VIRTUAL_SHADOW_CONSTANT VirtualShadowMeshTemplateWords = 3u;

// ---- (그리기, 창 크기) 자리: 그리기 번호 × 3 + 창 크기(작은 것부터)다 ----
ROCKS_VIRTUAL_SHADOW_CONSTANT VirtualShadowMeshWindowSizes = 3u;
// 그 자리를 싣는 MeshDraw.drawFlags의 시작 bit다. 아래 bit는 MeshDrawFlag*다.
ROCKS_VIRTUAL_SHADOW_CONSTANT VirtualShadowMeshDrawShift = 9u;

// ---- 창의 첫 word: 처음 페이지 x(0) y(7), 폭과 높이 − 1(14, 19), 층(24), mip(25). 둘째 word는 맵
// 번호다 ----
ROCKS_VIRTUAL_SHADOW_CONSTANT VirtualShadowMeshWindowPageYShift = 7u;
ROCKS_VIRTUAL_SHADOW_CONSTANT VirtualShadowMeshWindowPageMask = 127u;
ROCKS_VIRTUAL_SHADOW_CONSTANT VirtualShadowMeshWindowWidthShift = 14u;
ROCKS_VIRTUAL_SHADOW_CONSTANT VirtualShadowMeshWindowHeightShift = 19u;
ROCKS_VIRTUAL_SHADOW_CONSTANT VirtualShadowMeshWindowSizeMask = 31u;
ROCKS_VIRTUAL_SHADOW_CONSTANT VirtualShadowMeshWindowLayerShift = 24u;
ROCKS_VIRTUAL_SHADOW_CONSTANT VirtualShadowMeshWindowMipShift = 25u;
ROCKS_VIRTUAL_SHADOW_CONSTANT VirtualShadowMeshWindowMipMask = 7u;

// ---- 지형의 깊이를 광원에서 멀어지는 쪽으로 미는 거리(cm)다(UE LandscapeProxy.h의
// NonNaniteVirtualShadowMapConstantDepthBias) ----
ROCKS_VIRTUAL_SHADOW_CONSTANT VirtualShadowTerrainPush = 150u;

// ---- 고른 항목(정렬하기 전): 자리, GPU Scene 행, 창의 word 둘 ----
ROCKS_VIRTUAL_SHADOW_CONSTANT VirtualShadowMeshItemWords = 4u;

// ---- 상태: 넣으려 한 항목의 수(용량을 넘을 수 있다), 가려져 버린 (후보, 맵, mip)의 수 ----
ROCKS_VIRTUAL_SHADOW_CONSTANT VirtualShadowMeshStateItems = 0u;
ROCKS_VIRTUAL_SHADOW_CONSTANT VirtualShadowMeshStateHidden = 1u;
ROCKS_VIRTUAL_SHADOW_CONSTANT VirtualShadowMeshStateWords = 4u;

// ---- 통계 판의 한 줄: 상태의 앞 두 칸이다 ----
ROCKS_VIRTUAL_SHADOW_CONSTANT VirtualShadowMeshStatWords = 2u;

// ---- 간접 인자: 정렬의 dispatch 인자(3칸과 빈칸) 뒤에 자리마다 그리기 인자가 이어진다 ----
ROCKS_VIRTUAL_SHADOW_CONSTANT VirtualShadowMeshSortArguments = 0u;
ROCKS_VIRTUAL_SHADOW_CONSTANT VirtualShadowMeshDrawArguments = 4u;
ROCKS_VIRTUAL_SHADOW_CONSTANT VirtualShadowMeshDrawArgumentWords = 5u;

// ---- 인스턴스 버퍼: 자리마다의 머리 뒤에 자리의 차례로 항목이 이어진다 ----
// 머리: 그 자리의 첫 항목이 있는 칸, 항목 하나의 인스턴스 수다.
ROCKS_VIRTUAL_SHADOW_CONSTANT VirtualShadowMeshHeadWords = 2u;
// 항목: GPU Scene 행, 창의 word 둘이다.
ROCKS_VIRTUAL_SHADOW_CONSTANT VirtualShadowMeshInstanceWords = 3u;

ROCKS_SHADER_STATIC_ASSERT(VirtualShadowMeshWindowPageMask == VirtualShadowMapPages - 1u,
                           "a window must reach every page of a map");
ROCKS_SHADER_STATIC_ASSERT(VirtualShadowMeshWindowSizeMask == VirtualShadowLargeWindowPages - 1u,
                           "a window must hold the largest window size");
ROCKS_SHADER_STATIC_ASSERT(VirtualShadowMeshWindowMipMask == VirtualShadowMipCount - 1u,
                           "a window must reach every mip");

#undef ROCKS_VIRTUAL_SHADOW_CONSTANT
#if !defined(ROCKS_SHADER_MODEL_MAJOR)
} // namespace rocks::render::virtual_shadow_layout
#endif
