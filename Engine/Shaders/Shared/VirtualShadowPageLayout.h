// 가상 그림자의 페이지 관리 버퍼의 배치다(Docs/Design/VirtualShadows 3장). C++와 셰이더가 함께
// 쓴다. 자리는 모두 uint(4 byte) 단위다.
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

// 맵, 뷰, 버퍼 자리가 없다는 뜻이다.
ROCKS_VIRTUAL_SHADOW_CONSTANT VirtualShadowNone = ~0u;

// ---- 맵 자료(2.4절): 맵마다 64칸 ----
ROCKS_VIRTUAL_SHADOW_CONSTANT VirtualShadowMapWords = 64u;
// 원점에서 잰 위치 → clip(행 벡터 × 행렬, 행부터 16칸)과, 카메라에서 잰 원점(3칸)이다.
ROCKS_VIRTUAL_SHADOW_CONSTANT VirtualShadowMapClipRows = 0u;
ROCKS_VIRTUAL_SHADOW_CONSTANT VirtualShadowMapOrigin = 16u;
ROCKS_VIRTUAL_SHADOW_CONSTANT VirtualShadowMapFlags = 19u;
// 표, 플래그 피라미드, 받는 곳 mask 피라미드의 시작 자리와 가장 또렷한 mip이다.
ROCKS_VIRTUAL_SHADOW_CONSTANT VirtualShadowMapTable = 20u;
ROCKS_VIRTUAL_SHADOW_CONSTANT VirtualShadowMapPageFlags = 21u;
ROCKS_VIRTUAL_SHADOW_CONSTANT VirtualShadowMapMask = 22u;
ROCKS_VIRTUAL_SHADOW_CONSTANT VirtualShadowMapFirstMip = 23u;
// clipmap의 다음 단계로 가는 페이지 이동(int 둘)과 그 뒤에 남은 단계 수다.
ROCKS_VIRTUAL_SHADOW_CONSTANT VirtualShadowMapNext = 24u;
ROCKS_VIRTUAL_SHADOW_CONSTANT VirtualShadowMapStepsLeft = 26u;
// 단계 고르기의 치우침(float)과 clipmap 단계(int)다.
ROCKS_VIRTUAL_SHADOW_CONSTANT VirtualShadowMapBias = 27u;
ROCKS_VIRTUAL_SHADOW_CONSTANT VirtualShadowMapLevel = 28u;
// 이 맵을 쓰는 화면이다. 지역 광원의 맵은 VirtualShadowNone(모든 화면)이다.
ROCKS_VIRTUAL_SHADOW_CONSTANT VirtualShadowMapView = 29u;
// mip 0의 texel 하나가 덮는 폭(float, cm)이다. 원근은 광원에서의 깊이 1 cm마다의 값이다.
ROCKS_VIRTUAL_SHADOW_CONSTANT VirtualShadowMapTexelSize = 30u;
// 화소 하나가 켜는 받는 곳 mask의 반지름(float, texel)이다. 이 화면의 화소가 그 자리에서 읽는
// 범위를 모두 덮는다(10.10절).
ROCKS_VIRTUAL_SHADOW_CONSTANT VirtualShadowMapMaskRadius = 31u;
// 이 화면의 화소 하나의 폭과, 읽는 점을 법선 쪽으로 미는 거리(float, cm)다. 원근 화면은 앞의 것이
// 화면 깊이 1 cm, 뒤의 것이 카메라 거리 1 cm마다의 값이다. 모든 맵이 같은 값을 갖는다.
ROCKS_VIRTUAL_SHADOW_CONSTANT VirtualShadowMapPixelSize = 32u;
ROCKS_VIRTUAL_SHADOW_CONSTANT VirtualShadowMapNormalBias = 33u;
// 끄는 거리의 제곱이 이보다 작은 물체는 이 맵에 WPO 없이 그린다(float, cm² — 9.7절). 0이면 맵으로
// 정하지 않고 카메라까지의 거리로 끈다.
ROCKS_VIRTUAL_SHADOW_CONSTANT VirtualShadowMapWorldOffsetRange = 34u;
// 빛이 지나는 표면의 화소가 켜는 반지름(float, texel)이다. 광선을 더 넓게 쏜다.
// VirtualShadowMapMaskRadius보다 작지 않다.
ROCKS_VIRTUAL_SHADOW_CONSTANT VirtualShadowMapThickMaskRadius = 35u;

// 맵의 플래그다.
ROCKS_VIRTUAL_SHADOW_CONSTANT VirtualShadowMapClipmap = 1u << 0u;
// 정적 층을 쓴다. 없으면 모든 물체를 동적 층에 바로 그린다(4.2절).
ROCKS_VIRTUAL_SHADOW_CONSTANT VirtualShadowMapStaticLayer = 1u << 1u;
// 화면 화소로 페이지를 요청하지 않는다. 거친 페이지만 둔다(광선 추적 광원 — 3.4절).
ROCKS_VIRTUAL_SHADOW_CONSTANT VirtualShadowMapCoarseOnly = 1u << 2u;
// 이 화면이 직교 투영이다.
ROCKS_VIRTUAL_SHADOW_CONSTANT VirtualShadowMapOrthographicView = 1u << 3u;
// 물체의 변화를 미루는 아주 작은 광원이다. 낡음(VirtualShadowDynamicStale)을 보지 않고, 두 층은
// 함께만 유효하다(13.4절).
ROCKS_VIRTUAL_SHADOW_CONSTANT VirtualShadowMapFrozen = 1u << 4u;

// ---- 표의 묶음: 64칸은 한 맵의 것이다 ----
ROCKS_VIRTUAL_SHADOW_CONSTANT VirtualShadowBlockCells = 64u;

// ---- 요청: 표와 같은 자리다 ----
ROCKS_VIRTUAL_SHADOW_CONSTANT VirtualShadowRequested = 1u << 0u;
// 화소가 직접 읽는다. 없으면 거친 페이지다.
ROCKS_VIRTUAL_SHADOW_CONSTANT VirtualShadowRequestDetail = 1u << 1u;

// ---- CPU가 적는 표시의 항목: 4칸 ----
// 맵 번호, mip(0) | 플래그(8), 그 mip의 처음 칸 x(0) y(16), 끝 칸(포함) x(0) y(16)이다. 칸은 받는
// 곳 mask의 것(페이지의 8분의 1)이다. 플래그가 0이면 페이지를 요청하지 않고 칸만 켠다.
ROCKS_VIRTUAL_SHADOW_CONSTANT VirtualShadowMarkWords = 4u;

// ---- CPU가 적는 무효화의 항목(9.3절): 9칸 ----
// 첫 맵 번호, 그 맵부터 센 맵의 mask, 플래그, 상자의 중심(맵 자료의 카메라에서 잰 float 셋, cm),
// 반폭(float 셋)이다.
ROCKS_VIRTUAL_SHADOW_CONSTANT VirtualShadowInvalidationWords = 9u;
ROCKS_VIRTUAL_SHADOW_CONSTANT VirtualShadowInvalidationFirstMap = 0u;
ROCKS_VIRTUAL_SHADOW_CONSTANT VirtualShadowInvalidationCenter = 3u;
ROCKS_VIRTUAL_SHADOW_CONSTANT VirtualShadowInvalidationExtent = 6u;
// 정적 층에도 닿는다. 상자를 보지 않고 맵 전체를 버린다.
ROCKS_VIRTUAL_SHADOW_CONSTANT VirtualShadowInvalidationStatic = 1u << 0u;
ROCKS_VIRTUAL_SHADOW_CONSTANT VirtualShadowInvalidationWholeMap = 1u << 1u;
// 상자의 사각형을 담는 피라미드의 단은 한 변이 이만큼의 칸 안이다.
ROCKS_VIRTUAL_SHADOW_CONSTANT VirtualShadowInvalidationCells = 8u;

// ---- 플래그 버퍼: 맵마다의 페이지 사각형, 플래그 피라미드, mask 피라미드의 차례다 ----
// 맵마다 mip 8 × 둘(그릴 페이지, 할당된 페이지) × 4칸이다. 칸은 (128 − x0, 128 − y0, x1 + 1, y1 +
// 1)이고 0이면 비어 있다. 0으로 지우고 큰 값을 남기면 되게 한 것이다.
ROCKS_VIRTUAL_SHADOW_CONSTANT VirtualShadowRectWords = 4u;
ROCKS_VIRTUAL_SHADOW_CONSTANT VirtualShadowRectKinds = 2u;
ROCKS_VIRTUAL_SHADOW_CONSTANT VirtualShadowRectDraw = 0u;
ROCKS_VIRTUAL_SHADOW_CONSTANT VirtualShadowRectAllocated = 1u;
ROCKS_VIRTUAL_SHADOW_CONSTANT VirtualShadowMapRectWords = 64u;

// ---- 페이지 기록(3.3절): 풀의 페이지마다 8칸 ----
ROCKS_VIRTUAL_SHADOW_CONSTANT VirtualShadowRecordWords = 8u;
// 맵 번호다. 빈 페이지는 VirtualShadowNone이다.
ROCKS_VIRTUAL_SHADOW_CONSTANT VirtualShadowRecordMap = 0u;
// 가상 페이지 x(0) y(8), mip(16), 플래그(20)다.
ROCKS_VIRTUAL_SHADOW_CONSTANT VirtualShadowRecordState = 1u;
// 마지막으로 요청된 실행, 마지막으로 그린 프레임이다.
ROCKS_VIRTUAL_SHADOW_CONSTANT VirtualShadowRecordRequested = 2u;
ROCKS_VIRTUAL_SHADOW_CONSTANT VirtualShadowRecordDrawn = 3u;
// 정적 층에 VirtualShadowStaticLodPending을 적을 때까지 올라온 Polyte page의 번호다(9.6절).
ROCKS_VIRTUAL_SHADOW_CONSTANT VirtualShadowRecordStaticLodPage = 4u;
// 정적 층을 마지막으로 그린 프레임이다. 방향광은 읽는 층을 매 프레임 다시 그리므로
// VirtualShadowRecordDrawn으로는 모른다.
ROCKS_VIRTUAL_SHADOW_CONSTANT VirtualShadowRecordStaticDrawn = 5u;
// VirtualShadowDynamicLodPending의 번호다.
ROCKS_VIRTUAL_SHADOW_CONSTANT VirtualShadowRecordDynamicLodPage = 6u;
// 페이지의 HZB의 상태(VirtualShadowHzb*)다.
ROCKS_VIRTUAL_SHADOW_CONSTANT VirtualShadowRecordHzb = 7u;

ROCKS_VIRTUAL_SHADOW_CONSTANT VirtualShadowRecordPageYShift = 8u;
ROCKS_VIRTUAL_SHADOW_CONSTANT VirtualShadowRecordMipShift = 16u;
// 층의 내용을 믿을 수 있다.
ROCKS_VIRTUAL_SHADOW_CONSTANT VirtualShadowStaticValid = 1u << 20u;
ROCKS_VIRTUAL_SHADOW_CONSTANT VirtualShadowDynamicValid = 1u << 21u;
// 초기화한 뒤 아무것도 그리지 않았다. 동적 층은 "정적 층의 복사 그대로"라는 뜻이다.
ROCKS_VIRTUAL_SHADOW_CONSTANT VirtualShadowStaticClean = 1u << 22u;
ROCKS_VIRTUAL_SHADOW_CONSTANT VirtualShadowDynamicClean = 1u << 23u;
// 화소가 직접 읽는 페이지로 그렸다. 아니면 작은 물체가 빠져 있다.
ROCKS_VIRTUAL_SHADOW_CONSTANT VirtualShadowDrawnDetail = 1u << 24u;
// 정적 층에 page가 덜 올라와 성기게 그린 Polyte가 있다.
ROCKS_VIRTUAL_SHADOW_CONSTANT VirtualShadowStaticLodPending = 1u << 25u;
// 마지막 요청이 거친 페이지였다.
ROCKS_VIRTUAL_SHADOW_CONSTANT VirtualShadowCoarseRequest = 1u << 26u;
// 읽는 층의 움직이는 물체가 낡았다(9.4절). 그 페이지를 요청하는 화면의 다음 실행이 DynamicValid를
// 끄는 것으로 바꾼다.
ROCKS_VIRTUAL_SHADOW_CONSTANT VirtualShadowDynamicStale = 1u << 27u;
// 이번 실행의 무리(아래)다.
ROCKS_VIRTUAL_SHADOW_CONSTANT VirtualShadowGroupShift = 28u;
ROCKS_VIRTUAL_SHADOW_CONSTANT VirtualShadowGroupMask = 3u << 28u;
// 동적 층에 그린 물체의 VirtualShadowStaticLodPending이다.
ROCKS_VIRTUAL_SHADOW_CONSTANT VirtualShadowDynamicLodPending = 1u << 30u;

// 페이지의 HZB의 상태다(11.2절). 원본은 HZB를 만드는 층이다: 맵이 정적 층을 쓰면 정적 층, 아니면
// 동적 층이다. HZB가 원본의 지금 내용보다 가깝지 않다. 이것으로 가려진 것은 버려도 된다.
ROCKS_VIRTUAL_SHADOW_CONSTANT VirtualShadowHzbReady = 1u << 0u;
// 원본을 지웠고, HZB에는 지우기 전의 것이 남아 있다. 짐작에만 쓴다.
ROCKS_VIRTUAL_SHADOW_CONSTANT VirtualShadowHzbPrevious = 1u << 1u;
// HZB를 만든 뒤 Polyte가 원본에 그렸다.
ROCKS_VIRTUAL_SHADOW_CONSTANT VirtualShadowHzbChanged = 1u << 2u;

// 페이지의 무리다. 앞의 둘이 새 요청에 줄 수 있는 페이지다.
ROCKS_VIRTUAL_SHADOW_CONSTANT VirtualShadowGroupEmpty = 0u;
ROCKS_VIRTUAL_SHADOW_CONSTANT VirtualShadowGroupAvailable = 1u;
ROCKS_VIRTUAL_SHADOW_CONSTANT VirtualShadowGroupUsed = 2u;
ROCKS_VIRTUAL_SHADOW_CONSTANT VirtualShadowGroupCount = 3u;

// ---- 넘친 목록 때문에 다시 그릴 범위(9.6절): 프레임을 넘어 산다 ----
// 이 프레임에 넘친 목록이 있다. 다음 프레임의 VirtualShadowPlanRedrawCompute가 읽고 끈다.
ROCKS_VIRTUAL_SHADOW_CONSTANT VirtualShadowRedrawNoted = 0u;
// 마지막으로 정한 프레임이다. Noted는 이 프레임의 것이다.
ROCKS_VIRTUAL_SHADOW_CONSTANT VirtualShadowRedrawFrame = 1u;
// 이 프레임들(양 끝을 포함한다)에 그린 층을 믿지 않는다.
ROCKS_VIRTUAL_SHADOW_CONSTANT VirtualShadowRedrawFirst = 2u;
ROCKS_VIRTUAL_SHADOW_CONSTANT VirtualShadowRedrawLast = 3u;
// 이 바퀴에서 또 넘쳤는가와, 처음 그런 프레임이다.
ROCKS_VIRTUAL_SHADOW_CONSTANT VirtualShadowRedrawAgain = 4u;
ROCKS_VIRTUAL_SHADOW_CONSTANT VirtualShadowRedrawNext = 5u;
// 창의 길이(0이면 다시 그릴 것이 없다), 이 바퀴에 남은 페이지 수, 다음 창의 첫 페이지다.
ROCKS_VIRTUAL_SHADOW_CONSTANT VirtualShadowRedrawLength = 6u;
ROCKS_VIRTUAL_SHADOW_CONSTANT VirtualShadowRedrawLeft = 7u;
ROCKS_VIRTUAL_SHADOW_CONSTANT VirtualShadowRedrawCursor = 8u;
// 이번 프레임의 창이다: 첫 페이지와 페이지 수. 풀의 끝에서 처음으로 이어진다.
ROCKS_VIRTUAL_SHADOW_CONSTANT VirtualShadowRedrawStart = 9u;
ROCKS_VIRTUAL_SHADOW_CONSTANT VirtualShadowRedrawCount = 10u;
// 창이 자랄 수 있는 길이와, 바로 앞에서 창을 늘렸는가다. 늘린 창에서 또 넘치면 그 절반을 넘지
// 않는다. 그러지 않으면 용량이 모자란 장면에서 늘렸다 줄이기를 되풀이하며 끝나지 않는다.
ROCKS_VIRTUAL_SHADOW_CONSTANT VirtualShadowRedrawCeiling = 11u;
ROCKS_VIRTUAL_SHADOW_CONSTANT VirtualShadowRedrawGrew = 12u;
ROCKS_VIRTUAL_SHADOW_CONSTANT VirtualShadowRedrawWords = 16u;
// 창의 길이의 범위다.
ROCKS_VIRTUAL_SHADOW_CONSTANT VirtualShadowRedrawMinPages = 16u;
ROCKS_VIRTUAL_SHADOW_CONSTANT VirtualShadowRedrawMaxPages = 256u;
// VirtualShadowNoteOverflowCompute가 한 번에 보는 수의 개수다.
ROCKS_VIRTUAL_SHADOW_CONSTANT VirtualShadowOverflowLists = 8u;

// ---- 성기게 그린 Polyte를 다시 그리는 차례(9.6절) ----
// 프레임마다 풀의 이 몫만, 적어도 이만큼의 페이지를 본다.
ROCKS_VIRTUAL_SHADOW_CONSTANT VirtualShadowLodTurns = 32u;
ROCKS_VIRTUAL_SHADOW_CONSTANT VirtualShadowLodMinPages = 64u;
// 새로 올라온 page가 없어도 그린 지 이만큼의 프레임이 지나면 다시 그린다. page의 요청은 그릴 때만
// 나간다.
ROCKS_VIRTUAL_SHADOW_CONSTANT VirtualShadowLodRetryFrames = 64u;
// 이번에 볼 페이지를 셰이더에 주는 word다: 첫 페이지(0), 페이지 수(16).
ROCKS_VIRTUAL_SHADOW_CONSTANT VirtualShadowLodWindowCountShift = 16u;

// ---- 거친 페이지의 차례(9.4절) ----
// 이 단계부터 거친 페이지의 낡은 동적 층을 프레임마다 두 단계씩만 다시 그린다.
ROCKS_VIRTUAL_SHADOW_CONSTANT VirtualShadowFirstTurnLevel = 17u;
ROCKS_VIRTUAL_SHADOW_CONSTANT VirtualShadowTurnLevels = 2u;
ROCKS_VIRTUAL_SHADOW_CONSTANT VirtualShadowTurnCount = 3u;

// ---- 페이지의 차례: 시작 자리 한 칸 뒤에 페이지 번호가 이어진다 ----
ROCKS_VIRTUAL_SHADOW_CONSTANT VirtualShadowOrderHead = 0u;
ROCKS_VIRTUAL_SHADOW_CONSTANT VirtualShadowOrderPages = 1u;

// ---- 지난 맵 번호를 지금 번호로 옮기는 표: 4칸 ----
// 지금의 맵 번호(없으면 VirtualShadowNone — 페이지를 놓는다)와 페이지 이동(int 둘)이다.
ROCKS_VIRTUAL_SHADOW_CONSTANT VirtualShadowRemapWords = 4u;

// ---- 상태 ----
// 초기화의 간접 dispatch 인자(타일 수, 페이지 수, 1)가 앞에 있다.
ROCKS_VIRTUAL_SHADOW_CONSTANT VirtualShadowStateArguments = 0u;
ROCKS_VIRTUAL_SHADOW_CONSTANT VirtualShadowStateInitPages = 1u;
// 새 요청에 줄 수 있는 페이지 수, 표에 없던 요청 수, 그 가운데 받지 못한 수다.
ROCKS_VIRTUAL_SHADOW_CONSTANT VirtualShadowStateFree = 4u;
ROCKS_VIRTUAL_SHADOW_CONSTANT VirtualShadowStateNew = 5u;
ROCKS_VIRTUAL_SHADOW_CONSTANT VirtualShadowStateFailed = 6u;
ROCKS_VIRTUAL_SHADOW_CONSTANT VirtualShadowStateWords = 8u;

// ---- 초기화할 페이지의 목록: 페이지 번호(0) | 방법(24) ----
ROCKS_VIRTUAL_SHADOW_CONSTANT VirtualShadowInitModeShift = 24u;
ROCKS_VIRTUAL_SHADOW_CONSTANT VirtualShadowInitBoth = 0u;
ROCKS_VIRTUAL_SHADOW_CONSTANT VirtualShadowInitDynamic = 1u;
ROCKS_VIRTUAL_SHADOW_CONSTANT VirtualShadowInitCopyStatic = 2u;
// 초기화의 thread group 하나가 맡는 타일의 한 변(texel)과 페이지마다의 타일 수다.
ROCKS_VIRTUAL_SHADOW_CONSTANT VirtualShadowInitTileTexels = 32u;
ROCKS_VIRTUAL_SHADOW_CONSTANT VirtualShadowInitTiles = 16u;

// ---- 막는 물체의 HZB(11.1절): 풀의 가로세로 절반인 텍스처다 ----
// 페이지 하나가 mip 0에서 차지하는 한 변(texel)과 mip 수다. 가장 성긴 mip에서 페이지는 4 × 4
// texel이다.
ROCKS_VIRTUAL_SHADOW_CONSTANT VirtualShadowHzbPageTexels = 64u;
ROCKS_VIRTUAL_SHADOW_CONSTANT VirtualShadowHzbMips = 5u;
// 만들 페이지의 목록의 항목이다: 페이지 번호(0) | 원본의 층(24).
ROCKS_VIRTUAL_SHADOW_CONSTANT VirtualShadowHzbLayerShift = 24u;
// 만드는 thread group 하나가 맡는 원본 타일의 한 변(texel)과 페이지마다의 타일 수다.
ROCKS_VIRTUAL_SHADOW_CONSTANT VirtualShadowHzbTileTexels = 32u;
ROCKS_VIRTUAL_SHADOW_CONSTANT VirtualShadowHzbTiles = 16u;
// 간접 dispatch 인자(타일 수, 페이지 수, 1)가 있는 버퍼의 크기다.
ROCKS_VIRTUAL_SHADOW_CONSTANT VirtualShadowHzbStateWords = 4u;

ROCKS_SHADER_STATIC_ASSERT(VirtualShadowHzbPageTexels * 2u == VirtualShadowPageTexels &&
                               (VirtualShadowHzbTileTexels >> VirtualShadowHzbMips) == 1u,
                           "one tile must make one texel of the coarsest HZB mip");
ROCKS_SHADER_STATIC_ASSERT(VirtualShadowHzbTiles * VirtualShadowHzbTileTexels *
                                   VirtualShadowHzbTileTexels ==
                               VirtualShadowPageTexels * VirtualShadowPageTexels,
                           "the HZB tiles must cover the page");
ROCKS_SHADER_STATIC_ASSERT(VirtualShadowMapRectWords == VirtualShadowMipCount *
                                                            VirtualShadowRectKinds *
                                                            VirtualShadowRectWords,
                           "the page rectangles must cover each mip and kind");
ROCKS_SHADER_STATIC_ASSERT(VirtualShadowInitTiles * VirtualShadowInitTileTexels *
                                   VirtualShadowInitTileTexels ==
                               VirtualShadowPageTexels * VirtualShadowPageTexels,
                           "the tiles must cover the page");

#undef ROCKS_VIRTUAL_SHADOW_CONSTANT
#if !defined(ROCKS_SHADER_MODEL_MAJOR)
} // namespace rocks::render::virtual_shadow_layout
#endif
