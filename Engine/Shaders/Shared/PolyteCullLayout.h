// Polyte culling의 버퍼 배치다(Docs/Design/Polyte 5.4절). 채우는 쪽과 읽는 쪽은
// Renderer/PolyteCullGpu와 Polyte/Polyte*Cull.rsf다.
#pragma once

#include "ShaderStaticAssert.h"

#if defined(ROCKS_SHADER_MODEL_MAJOR)
#define ROCKS_POLYTE_CULL_CONSTANT static const uint
#else
#include <Base/Types.h>
namespace rocks::polyte_layout {
#define ROCKS_POLYTE_CULL_CONSTANT inline constexpr rocks::uint32
#endif

// ---- 단계(root 상수 polyteControl.x) ----
// 가림을 보지 않고 모두 고른다. 보류 목록도 없다.
ROCKS_POLYTE_CULL_CONSTANT PolyteCullAll = 0u;
// 이전 HZB로 보고 가려진 것을 보류한다.
ROCKS_POLYTE_CULL_CONSTANT PolyteCullMain = 1u;
// 보류한 것을 현재 HZB로 다시 본다.
ROCKS_POLYTE_CULL_CONSTANT PolyteCullPost = 2u;

// ---- view 표(PolyteCullViews): view마다 float4 스물하나 ----
// 행렬 넷은 translated world → clip의 행이다.
ROCKS_POLYTE_CULL_CONSTANT PolyteViewClip = 0u;
ROCKS_POLYTE_CULL_CONSTANT PolyteViewPreviousClip = 4u;
// 카메라 위치의 상위와 하위(xyz)다. w는 차례로 가까운 평면(cm), 소프트웨어와 하드웨어의 배율(1 cm의
// 거리에 있는 1 cm의 픽셀 수 ÷ 한계 픽셀 수), 가상 그림자의 맵 번호 × 8 + mip(정수값 float)이다.
ROCKS_POLYTE_CULL_CONSTANT PolyteViewCameraHigh = 8u;
ROCKS_POLYTE_CULL_CONSTANT PolyteViewCameraLow = 9u;
ROCKS_POLYTE_CULL_CONSTANT PolyteViewPreviousCameraHigh = 10u;
ROCKS_POLYTE_CULL_CONSTANT PolyteViewPreviousCameraLow = 11u;
// 보는 방향(xyz)과 플래그(정수값 float)다.
ROCKS_POLYTE_CULL_CONSTANT PolyteViewForward = 12u;
// 화면 크기(xy)와 HZB의 크기(zw), 이전 프레임의 같은 값이다.
ROCKS_POLYTE_CULL_CONSTANT PolyteViewSizes = 13u;
ROCKS_POLYTE_CULL_CONSTANT PolyteViewPreviousSizes = 14u;
// 투영의 M22·M32(xy)와 이전 프레임의 값(zw)이다.
ROCKS_POLYTE_CULL_CONSTANT PolyteViewProjection = 15u;
// HZB의 mip 수, 이전 HZB의 mip 수, 그리기 거리를 재는 카메라 수(0이면 재지 않는다), voxel이 가리는
// 잡음의 프레임이다.
ROCKS_POLYTE_CULL_CONSTANT PolyteViewMips = 16u;
// 그 프레임이 처음으로 돌아가는 수다. 셰이딩도 같은 프레임을
// 쓴다(BasePass/MeshPassPolyteVoxel.rsh).
ROCKS_POLYTE_CULL_CONSTANT PolyteNoiseFrameCount = 1024u;
// 그 카메라들의 위치다(현재 카메라에 상대적인 world, xyz).
ROCKS_POLYTE_CULL_CONSTANT PolyteViewCullCameras = 17u;
ROCKS_POLYTE_CULL_CONSTANT PolyteViewCullCameraLimit = 4u;
ROCKS_POLYTE_CULL_CONSTANT PolyteViewFloat4Count = 21u;
// 플래그: 직교 투영, 가까운 평면으로 자르지 않는다(직교만), 이전 HZB가 있다.
ROCKS_POLYTE_CULL_CONSTANT PolyteViewOrtho = 1u;
ROCKS_POLYTE_CULL_CONSTANT PolyteViewNoNearClip = 2u;
ROCKS_POLYTE_CULL_CONSTANT PolyteViewOcclusion = 4u;
// 장면을 보는 view다(그 page 요청이 먼저다).
ROCKS_POLYTE_CULL_CONSTANT PolyteViewPrimary = 8u;

// ---- 후보와 목록의 항목 ----
// 인스턴스 후보와 보류한 인스턴스: GPU Scene 행 | 플래그, view 번호다.
ROCKS_POLYTE_CULL_CONSTANT PolyteCandidateWords = 2u;
ROCKS_POLYTE_CULL_CONSTANT PolyteRowMask = 0xFFFFFFu;
// 행이 차지하는 아래 bit다. 위는 플래그다.
ROCKS_POLYTE_CULL_CONSTANT PolyteRowBits = 24u;
// 화면 밖과 가림을 보지 않는다.
ROCKS_POLYTE_CULL_CONSTANT PolyteAlwaysVisible = 1u << 31u;
// velocity를 쓴다. culling은 보지 않고 보이는 목록까지 그대로 넘긴다.
ROCKS_POLYTE_CULL_CONSTANT PolyteWritesVelocity = 1u << 30u;
// 모든 섹션을 양면으로 그린다(그림자만 — RenderInstanceCastShadowTwoSided). 이것도 그대로 넘긴다.
ROCKS_POLYTE_CULL_CONSTANT PolyteDrawsTwoSided = 1u << 29u;
// 움직이지 않는 물체라 가상 그림자의 정적 층에 그린다(Docs/Design/VirtualShadows 4.1절).
ROCKS_POLYTE_CULL_CONSTANT PolyteDrawsStatic = 1u << 28u;
// 변환이 그대로여도 모양이 늘 바뀐다. 덮는 가상 그림자 페이지를 다음 프레임에 다시
// 그린다(Docs/Design/VirtualShadows 9.4절).
ROCKS_POLYTE_CULL_CONSTANT PolyteDeforms = 1u << 27u;
// 끄는 거리가 있는 WPO만으로 변한다. 맵에 따라 위의 둘 가운데 하나만 맞으므로, 인스턴스 culling이
// 맵마다 고르고 이 bit를 끈다(Docs/Design/VirtualShadows 9.7절).
ROCKS_POLYTE_CULL_CONSTANT PolyteOffsetByDistance = 1u << 26u;
// 그림자를 그린다. 섹션 상태의 PolyteSectionNoShadow가 선 섹션을 뺀다(PolyteDrawCluster.rsh).
// 보이는 목록까지 그대로 넘긴다.
ROCKS_POLYTE_CULL_CONSTANT PolyteDrawsShadow = 1u << 25u;
// 보이는 목록에만 있다: 변위가 모두 사라지고 WPO도 꺼진 cluster라 제자리의 삼각형을 고정 기능으로
// 그린다(5.7.4절, 9.4.2절).
ROCKS_POLYTE_CULL_CONSTANT PolyteDrawsFlat = 1u << 24u;
// 가상 그림자의 후보는 인스턴스의 구간이다(InstanceRunLayout.h, Docs/Design/VirtualShadows 14.9절).
// 구간의 payload는 광원의 첫 view(0–11)와 위의 플래그(12–19)이고, mask는 그릴 맵(지역 광원은 면,
// 방향광은 단계)이다. 맵마다 view가 mip의 수만큼 이어져 있다.
ROCKS_POLYTE_CULL_CONSTANT PolyteMapRunViewBits = 12u;
ROCKS_POLYTE_CULL_CONSTANT PolyteViewMapScale = 8u;
// 노드, cluster 후보, 보이는 cluster: GPU Scene 행 | 플래그, 가리키는 것, view 번호(0) | 붙임 번호
// + 1(12) | 플래그다. 붙임은 조립 메시의 부품 하나를 놓은 자리이고(11장), 바탕 메시나 위 단계의
// 것이면 0이다.
ROCKS_POLYTE_CULL_CONSTANT PolyteItemWords = 3u;
// 노드 항목이 가리키는 것: 노드 번호 | 볼 자식의 bit(28)다. cluster 항목은 cluster 자리다.
ROCKS_POLYTE_CULL_CONSTANT PolyteItemNodeMask = (1u << 28u) - 1u;
ROCKS_POLYTE_CULL_CONSTANT PolyteItemChildShift = 28u;
ROCKS_POLYTE_CULL_CONSTANT PolyteItemAllChildren = 15u;
ROCKS_POLYTE_CULL_CONSTANT PolyteMaxCullViews = 4096u;
ROCKS_POLYTE_CULL_CONSTANT PolyteItemViewMask = PolyteMaxCullViews - 1u;
ROCKS_POLYTE_CULL_CONSTANT PolyteItemAttachmentShift = 12u;
ROCKS_POLYTE_CULL_CONSTANT PolyteItemAttachmentMask = 65535u;
// 보이는 cluster를 하드웨어로 그린다.
ROCKS_POLYTE_CULL_CONSTANT PolyteItemHardware = 1u << 31u;
// 하드웨어로 그릴 voxel cluster의 목록(Docs/Design/Polyte 10.6.2절)이다. 보이는 cluster 목록 뒤에
// 이어지며 항목은 그 목록의 번호다. voxel을 가진 메시가 없으면 자리가 없다.
ROCKS_POLYTE_CULL_CONSTANT PolyteVoxelDrawWords = 1u;
// 가상 그림자의 페이지 창이다. 보이는 목록과 voxel 목록(늘 자리가 있다) 뒤에 보이는 목록의 번호
// 차례로 이어진다. 첫 word는 처음 페이지 x(0) y(7), 페이지 수 − 1의 가로(14) 세로(16), 층(18),
// mip(20)이고 둘째는 맵 번호다.
ROCKS_POLYTE_CULL_CONSTANT PolyteWindowWords = 2u;
ROCKS_POLYTE_CULL_CONSTANT PolyteWindowPageYShift = 7u;
ROCKS_POLYTE_CULL_CONSTANT PolyteWindowPageMask = 127u;
ROCKS_POLYTE_CULL_CONSTANT PolyteWindowWidthShift = 14u;
ROCKS_POLYTE_CULL_CONSTANT PolyteWindowHeightShift = 16u;
ROCKS_POLYTE_CULL_CONSTANT PolyteWindowSizeMask = 3u;
ROCKS_POLYTE_CULL_CONSTANT PolyteWindowLayerShift = 18u;
ROCKS_POLYTE_CULL_CONSTANT PolyteWindowMipShift = 20u;
ROCKS_POLYTE_CULL_CONSTANT PolyteWindowMipMask = 7u;
// 창을 그리는 셰이더가 정점에서 픽셀로 넘기는 word에서 버리는 쪽(PolyteCullSide.rsh)의 자리다.
ROCKS_POLYTE_CULL_CONSTANT PolyteWindowSideShift = 24u;

// ---- 카운터(PolyteState): uint 칸 ----
// 세 목록의 양 끝에 넣으려 한 항목의 합이다. 용량을 넘을 수 있다.
ROCKS_POLYTE_CULL_CONSTANT PolyteStateNodes = 0u;
ROCKS_POLYTE_CULL_CONSTANT PolyteStateClusters = 1u;
ROCKS_POLYTE_CULL_CONSTANT PolyteStateVisible = 2u;
// 목록의 앞(소프트웨어)과 뒤(하드웨어)에 넣은 보이는 cluster 수, Post가 시작할 때의 두 값이다.
ROCKS_POLYTE_CULL_CONSTANT PolyteStateSoftware = 3u;
ROCKS_POLYTE_CULL_CONSTANT PolyteStateHardware = 4u;
ROCKS_POLYTE_CULL_CONSTANT PolyteStateMainSoftware = 5u;
ROCKS_POLYTE_CULL_CONSTANT PolyteStateMainHardware = 6u;
// Main이 보류한 인스턴스 수다.
ROCKS_POLYTE_CULL_CONSTANT PolyteStatePostInstances = 7u;
// 목록의 앞(Main)과 뒤(Post)에 넣은 항목 수다.
ROCKS_POLYTE_CULL_CONSTANT PolyteStateMainNodes = 8u;
ROCKS_POLYTE_CULL_CONSTANT PolyteStatePostNodes = 9u;
ROCKS_POLYTE_CULL_CONSTANT PolyteStateMainClusters = 10u;
ROCKS_POLYTE_CULL_CONSTANT PolyteStatePostClusters = 11u;
// 지금 보는 노드의 구간이다.
ROCKS_POLYTE_CULL_CONSTANT PolyteStateLevelBegin = 12u;
ROCKS_POLYTE_CULL_CONSTANT PolyteStateLevelEnd = 13u;
// 뿌리 노드를 넣은 인스턴스 수다.
ROCKS_POLYTE_CULL_CONSTANT PolyteStateInstances = 14u;
// 머티리얼 래스터의 목록 하나에 넣으려 한 항목 수다(Main과 Post 가운데 큰 값). 용량을 넘을 수 있다.
ROCKS_POLYTE_CULL_CONSTANT PolyteStateMaterialClusters = 15u;
// 보이는 목록에 든 cluster의 삼각형 수다(소프트웨어, 하드웨어 — 통계, voxel cluster는 0). 2^32를
// 넘으면 처음으로 돌아간다.
ROCKS_POLYTE_CULL_CONSTANT PolyteStateSoftwareTriangles = 16u;
ROCKS_POLYTE_CULL_CONSTANT PolyteStateHardwareTriangles = 17u;
// 변위 tessellation의 patch 목록(나눌 것과 완성한 것 가운데 큰 값)과 작은 삼각형 목록에 넣으려 한
// 수다(Main과 Post 가운데 큰 값 — 9.4절). 용량을 넘을 수 있다.
ROCKS_POLYTE_CULL_CONSTANT PolyteStatePatches = 18u;
ROCKS_POLYTE_CULL_CONSTANT PolyteStateMicroTriangles = 19u;
// 하드웨어로 그릴 voxel cluster의 목록에 넣은 수와 Post가 시작할 때의 값이다.
ROCKS_POLYTE_CULL_CONSTANT PolyteStateHardwareVoxels = 20u;
ROCKS_POLYTE_CULL_CONSTANT PolyteStateMainHardwareVoxels = 21u;
// 보이는 목록에 든 voxel cluster와 그 brick의 수다(소프트웨어와 하드웨어, 통계).
ROCKS_POLYTE_CULL_CONSTANT PolyteStateVoxelClusters = 22u;
ROCKS_POLYTE_CULL_CONSTANT PolyteStateBricks = 23u;
// 가상 그림자에서 막는 물체에 가려져 버린 (인스턴스, 맵, mip), 노드, cluster의 수다(통계 —
// Docs/Design/VirtualShadows 11장). 다른 view에서는 0이다. 버린 것의 아래는 세지 않는다.
ROCKS_POLYTE_CULL_CONSTANT PolyteStateHiddenInstances = 24u;
ROCKS_POLYTE_CULL_CONSTANT PolyteStateHiddenNodes = 25u;
ROCKS_POLYTE_CULL_CONSTANT PolyteStateHiddenClusters = 26u;
// 더 성기게 다시 나눠도 목록에 들지 않아 빠진 변위 patch가 있으면 1이다(9.4.1절).
ROCKS_POLYTE_CULL_CONSTANT PolyteStateDicingLost = 27u;
// render.polyte.dicing_statistics를 켰을 때만 센다(9.4.3절): 본 작은 삼각형, 이번 프레임의 HZB에
// 가려진 patch와 그 작은 삼각형, 가려지지 않았고 넓이가 있지만 픽셀의 중심을 덮지 않는 작은
// 삼각형, 가려졌든 아니든 patch 안에서 넓이가 0인 작은 삼각형의 수다.
ROCKS_POLYTE_CULL_CONSTANT PolyteStateDicedTriangles = 28u;
ROCKS_POLYTE_CULL_CONSTANT PolyteStateHiddenPatches = 29u;
ROCKS_POLYTE_CULL_CONSTANT PolyteStateHiddenMicroTriangles = 30u;
ROCKS_POLYTE_CULL_CONSTANT PolyteStateEmptyMicroTriangles = 31u;
ROCKS_POLYTE_CULL_CONSTANT PolyteStateFlatMicroTriangles = 32u;
// 가장 큰 factor가 1, 2, 3–4, 5–8인 patch의 수가 차례로 있다.
ROCKS_POLYTE_CULL_CONSTANT PolyteStatePatchSizes = 33u;
ROCKS_POLYTE_CULL_CONSTANT PolytePatchSizeCount = 4u;
// compute로 그린 변위 표면의 수다(Main과 Post 가운데 큰 값 — 13.4절): 대기열에 넣으려 한 patch,
// 완성한 patch, cluster 래스터가 바로 그린 작은 삼각형, 너무 커서 픽셀을 잃은 작은 삼각형, 여섯 번
// 나눠도 커서 버린 patch다. 대기열에 넣으려 한 수는 용량(PolytePatchQueueCapacity)을 넘을 수 있다.
ROCKS_POLYTE_CULL_CONSTANT PolyteStateQueuedPatches = 37u;
ROCKS_POLYTE_CULL_CONSTANT PolyteStateFinishedPatches = 38u;
ROCKS_POLYTE_CULL_CONSTANT PolyteStateImmediateTriangles = 39u;
ROCKS_POLYTE_CULL_CONSTANT PolyteStateDroppedTriangles = 40u;
ROCKS_POLYTE_CULL_CONSTANT PolyteStateUnfinishedPatches = 41u;
ROCKS_POLYTE_CULL_CONSTANT PolyteStateWords = 42u;

// ---- PolyteCullArgsCompute가 만드는 인자(root 상수 polyteControl.z) ----
ROCKS_POLYTE_CULL_CONSTANT PolyteArgsPostInstances = 0u;
ROCKS_POLYTE_CULL_CONSTANT PolyteArgsNodes = 1u;
ROCKS_POLYTE_CULL_CONSTANT PolyteArgsClusters = 2u;

// CS 셋의 그룹 하나가 맡는 thread 수다.
ROCKS_POLYTE_CULL_CONSTANT PolyteCullGroupSize = 64u;

ROCKS_SHADER_STATIC_ASSERT(PolyteViewFloat4Count ==
                               PolyteViewCullCameras + PolyteViewCullCameraLimit,
                           "the distance cameras are the last rows of a view");
ROCKS_SHADER_STATIC_ASSERT(PolyteMaxCullViews == 1u << PolyteItemAttachmentShift,
                           "the attachment follows the view number in an item");
ROCKS_SHADER_STATIC_ASSERT(((PolyteItemAttachmentMask << PolyteItemAttachmentShift) &
                            PolyteItemHardware) == 0u,
                           "the attachment must not reach the item flags");
ROCKS_SHADER_STATIC_ASSERT(PolyteStatePatchSizes + PolytePatchSizeCount == PolyteStateQueuedPatches,
                           "every counter needs a place in the state buffer");

#undef ROCKS_POLYTE_CULL_CONSTANT
#if !defined(ROCKS_SHADER_MODEL_MAJOR)
} // namespace rocks::polyte_layout
#endif
