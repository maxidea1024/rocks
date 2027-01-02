// Polyte page와 계층 노드의 배치다(Docs/Design/Polyte 3.2–3.4절). 채우는 쪽은 PolyteBuild의
// 인코더, 읽는 쪽은 셰이더와 PolyteData의 C++ 디코더다. 모든 자리는 uint(word) 단위이고 실수는 그
// bit를 적는다. 배치를 바꾸면 PolyteLayoutVersion을 올린다.
#pragma once

#include "ShaderStaticAssert.h"

#if defined(ROCKS_SHADER_MODEL_MAJOR)
#define ROCKS_POLYTE_CONSTANT static const uint
#else
#include <Base/Types.h>
namespace rocks::polyte_layout {
#define ROCKS_POLYTE_CONSTANT inline constexpr rocks::uint32
#endif

ROCKS_POLYTE_CONSTANT PolyteLayoutVersion = 5u;

// ---- 한도 ----
// 정점 번호와 삼각형 번호는 cluster 안에서 센다.
ROCKS_POLYTE_CONSTANT PolyteLayoutMaxTriangles = 128u;
ROCKS_POLYTE_CONSTANT PolyteLayoutMaxVertices = 256u;
ROCKS_POLYTE_CONSTANT PolyteLayoutMaxUvChannels = 8u;
// voxel cluster 하나의 brick과 voxel 수, 축마다의 brick 자리의 폭이다(10.4절).
ROCKS_POLYTE_CONSTANT PolyteLayoutMaxBricks = 128u;
ROCKS_POLYTE_CONSTANT PolyteLayoutMaxVoxels = 1024u;
ROCKS_POLYTE_CONSTANT PolyteLayoutMaxBrickPlace = 65535u;
// 위치는 축마다 이 bit 수 이하다(셋을 더해 uint 둘에 든다).
ROCKS_POLYTE_CONSTANT PolyteLayoutMaxPositionBits = 21u;
ROCKS_POLYTE_CONSTANT PolyteLayoutMaxNormalBits = 15u;
ROCKS_POLYTE_CONSTANT PolyteLayoutMaxTangentBits = 12u;
// 정점마다의 영향 수, cluster와 노드 칸이 적는 본의 수, 본 번호와 가중치의 bit 수다(스킨 메시
// — 8.3절).
ROCKS_POLYTE_CONSTANT PolyteLayoutMaxInfluences = 8u;
ROCKS_POLYTE_CONSTANT PolyteLayoutMaxBones = 16u;
ROCKS_POLYTE_CONSTANT PolyteLayoutMaxBoneIndexBits = 16u;
ROCKS_POLYTE_CONSTANT PolyteLayoutMinBoneWeightBits = 4u;
ROCKS_POLYTE_CONSTANT PolyteLayoutMaxBoneWeightBits = 16u;

// ---- page: 머리, cluster 머리 배열, 그 뒤에 cluster마다의 자료 ----
// 루트 page와 스트리밍 page의 크기(word)다. 32 KiB와 128 KiB다.
ROCKS_POLYTE_CONSTANT PolyteRootPageWords = 8192u;
ROCKS_POLYTE_CONSTANT PolyteStreamingPageWords = 32768u;
// 머리: cluster 수, 배치 버전, 0, 0이다.
ROCKS_POLYTE_CONSTANT PolytePageClusterCount = 0u;
ROCKS_POLYTE_CONSTANT PolytePageVersion = 1u;
ROCKS_POLYTE_CONSTANT PolytePageHeaderWords = 4u;

// ---- cluster 머리: uint4 일곱 ----
ROCKS_POLYTE_CONSTANT PolyteClusterWords = 28u;
// page 처음부터 센 word 자리는 모두 15 bit다.
ROCKS_POLYTE_CONSTANT PolyteOffsetMask = 32767u;
// 0: 위치 자리(0) | 정점 수 − 1(15) | UV 채널 수(23) | tangent 있음(27) | voxel cluster(28) |
// 법선의 흩어짐 있음(29) | 가림 있음(30) voxel cluster(28)는 정점 대신 voxel, 삼각형 대신 brick을
// 담는다: 위치 자리는 brick 자료의 자리이고 정점 수는 0, 1의 삼각형 수는 brick 수, 1의 색인 자리는
// voxel 수, 4–6은 brick 자리의 최솟값(voxel 칸), 7의 위치 bit 수와 정밀도는 0, 10–11의 구간은
// brick을 센다.
ROCKS_POLYTE_CONSTANT PolyteClusterVertexWord = 0u;
ROCKS_POLYTE_CONSTANT PolyteVertexCountShift = 15u;
ROCKS_POLYTE_CONSTANT PolyteVertexCountMask = 255u;
ROCKS_POLYTE_CONSTANT PolyteUvChannelsShift = 23u;
ROCKS_POLYTE_CONSTANT PolyteUvChannelsMask = 15u;
ROCKS_POLYTE_CONSTANT PolyteHasTangents = 1u << 27u;
ROCKS_POLYTE_CONSTANT PolyteVoxels = 1u << 28u;
ROCKS_POLYTE_CONSTANT PolyteVoxelRoughness = 1u << 29u;
ROCKS_POLYTE_CONSTANT PolyteVoxelCoverage = 1u << 30u;
// 1: 색인 자리(0) | 삼각형 수 − 1(15) | 단계(22) | 본의 수(27, 스킨 자료가 있는데 0이면 본이 너무
// 많다)
ROCKS_POLYTE_CONSTANT PolyteClusterTriangleWord = 1u;
ROCKS_POLYTE_CONSTANT PolyteTriangleCountShift = 15u;
ROCKS_POLYTE_CONSTANT PolyteTriangleCountMask = 127u;
ROCKS_POLYTE_CONSTANT PolyteLevelShift = 22u;
ROCKS_POLYTE_CONSTANT PolyteLevelMask = 31u;
ROCKS_POLYTE_CONSTANT PolyteBoneCountShift = 27u;
// 2: 속성 자리(0) | 정점마다의 속성 bit 수(15)
ROCKS_POLYTE_CONSTANT PolyteClusterAttributeWord = 2u;
ROCKS_POLYTE_CONSTANT PolyteAttributeBitsShift = 15u;
ROCKS_POLYTE_CONSTANT PolyteAttributeBitsMask = 511u;
// 3: 플래그(0–1) | 스킨 자료의 자리(2) | 정점마다의 영향 수(17, 0이면 스킨 자료가 없다) | 본 번호의
// bit 수(21) | 가중치의 bit 수(26, 영향이 하나뿐이면 0)다. 플래그는 실행할 때 PolyteLeaves 표의
// bit가 대신한다(아래 "GPU 표").
ROCKS_POLYTE_CONSTANT PolyteClusterFlagsWord = 3u;
// 더 자세한 cluster가 메시에 없다.
ROCKS_POLYTE_CONSTANT PolyteClusterFinest = 1u;
// 더 자세한 cluster가 지금 올라와 있지 않다. 쿠킹 값은 늘 선 상태다.
ROCKS_POLYTE_CONSTANT PolyteClusterStreamedLeaf = 2u;
ROCKS_POLYTE_CONSTANT PolyteSkinPlaceShift = 2u;
ROCKS_POLYTE_CONSTANT PolyteInfluenceCountShift = 17u;
ROCKS_POLYTE_CONSTANT PolyteInfluenceCountMask = 15u;
ROCKS_POLYTE_CONSTANT PolyteBoneIndexBitsShift = 21u;
ROCKS_POLYTE_CONSTANT PolyteBoneWeightBitsShift = 26u;
ROCKS_POLYTE_CONSTANT PolyteBoneBitsMask = 31u;
// 4–6: 위치 격자의 cluster 최솟값(int)이다.
ROCKS_POLYTE_CONSTANT PolyteClusterPositionMin = 4u;
// 7: 위치 bit 수(축마다 5) | 격자 정밀도 + 20(15) | 법선 bit 수(21) | tangent 각 bit 수(25)
ROCKS_POLYTE_CONSTANT PolyteClusterPrecisionWord = 7u;
ROCKS_POLYTE_CONSTANT PolytePositionBitsMask = 31u;
ROCKS_POLYTE_CONSTANT PolytePositionBitsShift = 5u;
ROCKS_POLYTE_CONSTANT PolytePrecisionShift = 15u;
ROCKS_POLYTE_CONSTANT PolytePrecisionMask = 63u;
ROCKS_POLYTE_CONSTANT PolytePrecisionBias = 20u;
ROCKS_POLYTE_CONSTANT PolyteNormalBitsShift = 21u;
ROCKS_POLYTE_CONSTANT PolyteTangentBitsShift = 25u;
ROCKS_POLYTE_CONSTANT PolyteDirectionBitsMask = 15u;
// 8: 색 최솟값(RGBA 8 bit씩)이다.
ROCKS_POLYTE_CONSTANT PolyteClusterColorMin = 8u;
// 9: 색 차이의 bit 수(RGBA 4 bit씩) | UV 범위 자리(16)
ROCKS_POLYTE_CONSTANT PolyteClusterColorUvWord = 9u;
ROCKS_POLYTE_CONSTANT PolyteColorBitsMask = 15u;
ROCKS_POLYTE_CONSTANT PolyteColorBitsShift = 4u;
ROCKS_POLYTE_CONSTANT PolyteUvInfoShift = 16u;
// 10–11: 섹션 구간이다. 셋 이하이고 번호가 PolyteInlineSectionMask 이하이면
//   10 = 섹션 셋(10 bit씩), 11 = 첫째와 둘째의 삼각형 수(8 bit씩, 나머지는 셋째)
// 이고 아니면
//   10 = PolyteSectionTable | 구간 수(16) | 표 자리(0)
// 다. 표는 구간마다 uint 하나: 섹션(0) | 첫 삼각형(16) | 삼각형 수(24)다.
ROCKS_POLYTE_CONSTANT PolyteClusterSectionWord = 10u;
ROCKS_POLYTE_CONSTANT PolyteClusterSectionLengthWord = 11u;
ROCKS_POLYTE_CONSTANT PolyteInlineSections = 3u;
ROCKS_POLYTE_CONSTANT PolyteInlineSectionShift = 10u;
ROCKS_POLYTE_CONSTANT PolyteInlineSectionMask = 1023u;
ROCKS_POLYTE_CONSTANT PolyteInlineLengthShift = 8u;
ROCKS_POLYTE_CONSTANT PolyteInlineLengthMask = 255u;
ROCKS_POLYTE_CONSTANT PolyteSectionTable = 1u << 31u;
ROCKS_POLYTE_CONSTANT PolyteSectionCountShift = 16u;
ROCKS_POLYTE_CONSTANT PolyteSectionCountMask = 255u;
ROCKS_POLYTE_CONSTANT PolyteSectionNumberMask = 65535u;
ROCKS_POLYTE_CONSTANT PolyteSectionFirstShift = 16u;
ROCKS_POLYTE_CONSTANT PolyteSectionLengthShift = 24u;
ROCKS_POLYTE_CONSTANT PolyteSectionTriangleMask = 255u;
// 12–15: LOD 구(가운데 xyz, 반지름 w)다.
ROCKS_POLYTE_CONSTANT PolyteClusterLodSphere = 12u;
// 16–18: 상자 가운데, 19: LOD 오차 half(0) | 가장 긴 모서리 half(16)다.
ROCKS_POLYTE_CONSTANT PolyteClusterBoxCenter = 16u;
ROCKS_POLYTE_CONSTANT PolyteClusterErrorWord = 19u;
// 20–22: 상자 반 크기, 23: 이 cluster를 자식으로 가진 묶음 번호다(표시용).
ROCKS_POLYTE_CONSTANT PolyteClusterBoxExtent = 20u;
ROCKS_POLYTE_CONSTANT PolyteClusterGroupWord = 23u;
// 24–27: 삼각형 묶음이다(13.4.1절, voxel cluster는 0). 섹션 구간마다 묶음의 수(4 bit씩)를 적고, 그
// 뒤에 구간의 차례로 묶음마다의 삼각형 수 − 1(5 bit씩)을 이어 적는다. 구간이 PolyteInlineSections
// 이하면 여기에 바로 적고 묶음의 수는 늘 그만큼의 칸을 쓴다. 더 많으면 24에 같은 것을 적은 표의
// 자리만 있고 묶음의 수는 구간만큼의 칸을 쓴다. 섹션 구간의 표(PolyteSectionTable)와는 따로다.
ROCKS_POLYTE_CONSTANT PolyteClusterBatchWord = 24u;
ROCKS_POLYTE_CONSTANT PolyteClusterBatchWords = 4u;
ROCKS_POLYTE_CONSTANT PolyteBatchCountBits = 4u;
ROCKS_POLYTE_CONSTANT PolyteBatchTriangleBits = 5u;
// 묶음 하나의 삼각형과 서로 다른 정점의 상한이다. 셰이더의 그룹이 thread마다 하나씩 맡는다.
ROCKS_POLYTE_CONSTANT PolyteBatchMaxTriangles = 32u;
ROCKS_POLYTE_CONSTANT PolyteBatchMaxVertices = 32u;
// 삼각형이 정점 셋씩을 새로 쓸 때 묶음 하나에 드는 수다. 이보다 적은 묶음은 구간의 마지막뿐이다.
ROCKS_POLYTE_CONSTANT PolyteBatchMinFullTriangles = 10u;

// ---- cluster 자료 ----
// 삼각형: 가장 작은 정점 번호(0) | 다음 정점까지의 차이(8) | 그다음 정점까지의 차이(13)이고
// PolyteTriangleBits씩 이어 적는다. 도는 방향은 원래와 같다.
ROCKS_POLYTE_CONSTANT PolyteTriangleBits = 18u;
ROCKS_POLYTE_CONSTANT PolyteTriangleBaseBits = 8u;
ROCKS_POLYTE_CONSTANT PolyteTriangleDeltaBits = 5u;
// 정점은 처음 쓰는 차례로 번호를 매기고, 삼각형은 그때까지 쓴 가장 큰 번호에서 이 창 안에 있는
// 정점만 쓴다.
ROCKS_POLYTE_CONSTANT PolyteVertexWindow = 32u;
// brick 자료: voxel 한 변(cm, float) 하나 뒤에 brick마다 uint 넷이다 — 채운 칸(칸 번호는 x + 4·y +
// 16·z) 둘, x(0) | y(16), z(0) | 축마다의 칸 수 − 1(16, 2 bit씩) | 첫 voxel 번호(22). 자리는 머리의
// 최솟값에서 센 voxel 칸이다. 칸의 voxel 번호는 첫 번호 + 그보다 앞에 채운 칸의 수다.
ROCKS_POLYTE_CONSTANT PolyteBrickHeaderWords = 1u;
ROCKS_POLYTE_CONSTANT PolyteBrickWords = 4u;
ROCKS_POLYTE_CONSTANT PolyteBrickPlaceMask = 65535u;
ROCKS_POLYTE_CONSTANT PolyteBrickPlaceShift = 16u;
ROCKS_POLYTE_CONSTANT PolyteBrickSizeShift = 16u;
ROCKS_POLYTE_CONSTANT PolyteBrickSizeBits = 2u;
ROCKS_POLYTE_CONSTANT PolyteBrickSizeMask = 3u;
ROCKS_POLYTE_CONSTANT PolyteBrickFirstVoxelShift = 22u;
// 정점 속성의 차례: 법선 x·y, tangent 각, 쌍법선 부호(1이면 −), 색 RGBA, 채널마다 U·V, voxel이면
// 법선의 흩어짐과 가림(있을 때만 8 bit씩)이다.
ROCKS_POLYTE_CONSTANT PolyteVoxelShapeBits = 8u;
// UV 범위: 채널마다 uint 둘(U, V)이고 최솟값(0) | 차이의 bit 수(20) | 속성 안 bit 자리의
// 조각(25)다. U에 자리의 아래 7 bit, V에 위 2 bit를 적는다.
ROCKS_POLYTE_CONSTANT PolyteUvValueBits = 20u;
ROCKS_POLYTE_CONSTANT PolyteUvValueMask = (1u << 20u) - 1u;
ROCKS_POLYTE_CONSTANT PolyteUvBitsShift = 20u;
ROCKS_POLYTE_CONSTANT PolyteUvBitsMask = 31u;
ROCKS_POLYTE_CONSTANT PolyteUvPlaceShift = 25u;
ROCKS_POLYTE_CONSTANT PolyteUvPlaceLowBits = 7u;
ROCKS_POLYTE_CONSTANT PolyteUvInfoWords = 2u;
// UV 값: 부호 1, 지수 5, 가수 14 bit다. [0, 1)은 고른 간격이고 부호가 있어도 크기 순서가 지켜진다.
ROCKS_POLYTE_CONSTANT PolyteUvMantissaBits = 14u;
ROCKS_POLYTE_CONSTANT PolyteUvSignShift = 19u;
// 스킨 자료: cluster가 쓰는 본의 번호(word마다 둘, 작은 것이 하위, 오름차순), 그다음 정점마다의
// 영향이다. 영향은 본 번호와 가중치이고 가중치가 큰 것부터다. 한 정점의 가중치 합은 2^bit 수 −
// 1이다. 쓰지 않는 칸은 0이다. voxel cluster에서는 정점이 아니라 brick마다 영향 하나다.
ROCKS_POLYTE_CONSTANT PolyteBonesPerWord = 2u;
ROCKS_POLYTE_CONSTANT PolyteBoneListShift = 16u;
ROCKS_POLYTE_CONSTANT PolyteBoneListMask = 65535u;

// ---- 계층 노드: 자식 네 칸 ----
ROCKS_POLYTE_CONSTANT PolyteNodeChildren = 4u;
ROCKS_POLYTE_CONSTANT PolyteNodeWords = 64u;
// 칸마다 uint4: LOD 구
ROCKS_POLYTE_CONSTANT PolyteNodeLodSphere = 0u;
// 칸마다 uint4: 상자 가운데, 가장 작은 LOD 오차 half(0) | 가장 큰 부모 LOD 오차 half(16)
ROCKS_POLYTE_CONSTANT PolyteNodeBoxCenter = 16u;
// 칸마다 uint4: 상자 반 크기, 가리키는 것 — 안쪽 칸이면 자식 노드 번호(쿠킹 값은 메시 안 번호, GPU
// 표는 표 전체의 번호), 잎이면 cluster 시작이다. 잎의 쿠킹 값은 PolyteNodeNotLoaded이고 page가
// 올라올 때 채운다.
ROCKS_POLYTE_CONSTANT PolyteNodeBoxExtent = 32u;
// 칸마다 uint4: 묶음의 page 범위 — 첫 page(0) | page 수(16), 종류와 cluster 수, 본 목록의 자리(0) |
// 수(27), 붙임 번호 + 1(붙임 칸이 아니면 0)이다. 붙임 칸은 안쪽 칸이고 자식은 부품 트리의 뿌리다.
// 본 목록은 노드 배열 뒤에 word마다 둘씩 이어진다(8.3절). 자리의 쿠킹 값은 목록 배열 안의 word
// 번호이고 GPU 표에서는 표 전체의 word 번호다. 수가 0이면 본이 없거나 너무 많다.
ROCKS_POLYTE_CONSTANT PolyteNodeChildInfo = 48u;
ROCKS_POLYTE_CONSTANT PolyteNodeChildInfoWords = 4u;
ROCKS_POLYTE_CONSTANT PolyteNodeBoneCountShift = 27u;
ROCKS_POLYTE_CONSTANT PolyteNodeBonePlaceMask = (1u << 27u) - 1u;
ROCKS_POLYTE_CONSTANT PolyteNodePageCountShift = 16u;
ROCKS_POLYTE_CONSTANT PolyteNodePageMask = 65535u;
ROCKS_POLYTE_CONSTANT PolyteNodeInterior = 1u << 31u;
ROCKS_POLYTE_CONSTANT PolyteNodeLeaf = 1u << 30u;
// 문 칸이다(11.4.2절). PolyteNodeInterior와 함께 선다. 칸의 구와 부모 오차는 묶음의 것 그대로라
// 부모 cluster와 정확히 반대로 갈리고, 아래에는 그 묶음의 붙임 칸들이 있다. 자식 노드의 쿠킹 값은
// PolyteNodeNotLoaded이고 묶음의 page가 모두 올라오면 채운다.
ROCKS_POLYTE_CONSTANT PolyteNodeGate = 1u << 29u;
ROCKS_POLYTE_CONSTANT PolyteNodeClusterCountMask = 65535u;
ROCKS_POLYTE_CONSTANT PolyteNodeNotLoaded = ~0u;
// 붙임까지 지나 가장 깊은 노드까지의 노드 수의 상한이다.
ROCKS_POLYTE_CONSTANT PolyteLayoutMaxHierarchyDepth = 32u;
// ---- 붙임 표: 붙임마다 float4 넷, 그 뒤에 본의 영향이 float4마다 둘(11.4.1절) ----
// 0–2: 부품 공간 → 메시 공간 변환(본의 행렬과 같은 배치), 3: 늘어남(뒤집는 변환이면 음수), 영향이
// 시작하는 float4, 영향 수, 부품 번호다. 영향은 본 번호와 가중치다. 정수는 float 값으로 적는다.
ROCKS_POLYTE_CONSTANT PolyteAttachmentFloat4Count = 4u;
ROCKS_POLYTE_CONSTANT PolyteAttachmentInfoFloat4 = 3u;
ROCKS_POLYTE_CONSTANT PolyteAttachmentInfluencesPerFloat4 = 2u;
// GPU 표에서는 잎 칸의 page 범위를 요청 번호의 범위로 바꾼다: 첫 번호(0) | page 수(24). page마다
// 요청 번호가 하나 있고, 모두 루트 page인 범위(늘 올라와 있다)는 page 수가 0이다.
ROCKS_POLYTE_CONSTANT PolyteNodeRequestCountShift = 24u;
ROCKS_POLYTE_CONSTANT PolyteNodeRequestMask = (1u << 24u) - 1u;
// 요청 판(PolytePageRequests)의 가로 texel 수다. 번호는 가로로 먼저 간다.
ROCKS_POLYTE_CONSTANT PolyteRequestWidth = 1024u;
// 요청 값: 0이면 요청이 없다. 아니면 1 + (지금 오차 ÷ 허용 오차의 float bit − 1.0의 bit)이고,
// 장면을 보는 view의 요청에는 PolyteRequestPrimary를 세운다. 큰 것이 급하다.
ROCKS_POLYTE_CONSTANT PolyteRequestPrimary = 1u << 30u;
// ---- GPU 표(4.1절): 렌더러가 page를 올리고 내릴 때 채운다 ----
// PolytePages의 자리 단위는 루트 page 하나이고 스트리밍 page는 이어진 넷을 쓴다. cluster 자리는
// 자리 번호 << 12 | page 안 번호다.
ROCKS_POLYTE_CONSTANT PolyteStreamingPageUnits = 4u;
ROCKS_POLYTE_CONSTANT PolytePlaceUnitShift = 12u;
ROCKS_POLYTE_CONSTANT PolytePlaceClusterBits = (1u << 12u) - 1u;
// PolyteLeaves: 자리 하나에 PolyteLeafUnitWords개의 word를 둔다. 앞의 PolyteLeafWordsPerUnit개가
// "지금은 잎" bit이고 cluster의 bit는 page 안 번호만큼 뒤다. bit가 서면 더 자세한 cluster가 올라와
// 있지 않으므로 오차가 커도 그린다. 나머지 word는 같은 차례의 "더 자세한 cluster는 오지 않는다"
// bit다. 읽지 못해 포기한 page를 기다리는 cluster에 선다.
ROCKS_POLYTE_CONSTANT PolyteLeafWordsPerUnit = 11u;
ROCKS_POLYTE_CONSTANT PolyteLeafUnitWords = 22u;
// PolyteMeshes: 메시마다 uint4 하나 — 계층의 첫 노드, 계층 깊이(0이면 올라오지 않았다), 대체 메시의
// 오차(cm, float의 bit), 형식이다. 형식은 위치 정밀도 + 20(0) | 법선 bit 수(6) | tangent 각 bit
// 수(10) | UV 채널 수(14) | 색 있음(18)이다.
ROCKS_POLYTE_CONSTANT PolyteMeshNormalBitsShift = 6u;
ROCKS_POLYTE_CONSTANT PolyteMeshTangentBitsShift = 10u;
ROCKS_POLYTE_CONSTANT PolyteMeshUvChannelsShift = 14u;
ROCKS_POLYTE_CONSTANT PolyteMeshColorsShift = 18u;
// PolyteHierarchy는 노드마다 uint4 열여섯이다. 스킨 메시는 노드 뒤에 본 목록이 노드 자리 단위로
// 이어진다.
ROCKS_POLYTE_CONSTANT PolyteNodeUint4Count = 16u;

// half로 적은 무한대다. 뿌리 묶음의 부모 오차다.
ROCKS_POLYTE_CONSTANT PolyteInfiniteError = 31744u;

ROCKS_SHADER_STATIC_ASSERT(PolyteClusterWords == PolyteClusterBatchWord + PolyteClusterBatchWords,
                           "the batches are the last cluster header words");
// 꽉 찬 묶음은 많아야 삼각형 수 ÷ 10개이고 구간마다 덜 찬 묶음이 하나씩 더 있을 수 있다.
ROCKS_SHADER_STATIC_ASSERT(PolyteInlineSections* PolyteBatchCountBits +
                                   (PolyteLayoutMaxTriangles / PolyteBatchMinFullTriangles +
                                    PolyteInlineSections) *
                                       PolyteBatchTriangleBits <=
                               PolyteClusterBatchWords * 32u,
                           "the batches of a few sections must fit in the cluster header");
ROCKS_SHADER_STATIC_ASSERT(PolyteLayoutMaxTriangles / PolyteBatchMinFullTriangles + 1u <
                               1u << PolyteBatchCountBits,
                           "one section must be able to count its batches");
ROCKS_SHADER_STATIC_ASSERT(PolyteBatchMaxTriangles == 1u << PolyteBatchTriangleBits,
                           "a batch must be able to count its triangles");
ROCKS_SHADER_STATIC_ASSERT(PolyteNodeWords ==
                               PolyteNodeChildInfo + PolyteNodeChildren * PolyteNodeChildInfoWords,
                           "the child info is the last part of a node");
ROCKS_SHADER_STATIC_ASSERT(PolyteNodeWords == PolyteNodeUint4Count * 4u,
                           "a node is a whole number of uint4 values");
ROCKS_SHADER_STATIC_ASSERT(PolyteStreamingPageWords ==
                               PolyteRootPageWords * PolyteStreamingPageUnits,
                           "a streaming page is a whole number of units");
ROCKS_SHADER_STATIC_ASSERT(PolyteRootPageWords <= PolyteLeafWordsPerUnit * 32u * PolyteClusterWords,
                           "every cluster of a page needs a leaf bit");
ROCKS_SHADER_STATIC_ASSERT(PolyteLeafUnitWords == PolyteLeafWordsPerUnit * 2u,
                           "a unit has one word of each kind for the same clusters");
ROCKS_SHADER_STATIC_ASSERT(PolyteStreamingPageWords <= PolyteOffsetMask + 1u,
                           "a page offset must reach the whole page");
ROCKS_SHADER_STATIC_ASSERT(PolyteTriangleBits ==
                               PolyteTriangleBaseBits + PolyteTriangleDeltaBits * 2u,
                           "a triangle is one base and two deltas");

ROCKS_SHADER_STATIC_ASSERT(PolyteLayoutMaxVoxels == 1u << (32u - PolyteBrickFirstVoxelShift),
                           "a brick must be able to name every voxel of its cluster");

#undef ROCKS_POLYTE_CONSTANT
#if !defined(ROCKS_SHADER_MODEL_MAJOR)
} // namespace rocks::polyte_layout
#endif
