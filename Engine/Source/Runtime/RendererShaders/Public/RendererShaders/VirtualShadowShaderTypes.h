#pragma once

#include <ShaderCore/ShaderType.h>

// 가상 그림자 엔진 셰이더 타입의 이름과 자원 이름이다(Docs/Design/VirtualShadows).
namespace rocks::render {

// 페이지 관리(3장)다.
ROCKS_SHADER_TYPE_NAME(VirtualShadowMarkPagesComputeType, "VirtualShadowMarkPagesCompute");
ROCKS_SHADER_TYPE_NAME(VirtualShadowInvalidateComputeType, "VirtualShadowInvalidateCompute");
ROCKS_SHADER_TYPE_NAME(VirtualShadowNoteOverflowComputeType, "VirtualShadowNoteOverflowCompute");
ROCKS_SHADER_TYPE_NAME(VirtualShadowPlanRedrawComputeType, "VirtualShadowPlanRedrawCompute");
ROCKS_SHADER_TYPE_NAME(VirtualShadowUpdatePagesComputeType, "VirtualShadowUpdatePagesCompute");
ROCKS_SHADER_TYPE_NAME(VirtualShadowSortPagesComputeType, "VirtualShadowSortPagesCompute");
ROCKS_SHADER_TYPE_NAME(VirtualShadowCountRequestsComputeType, "VirtualShadowCountRequestsCompute");
ROCKS_SHADER_TYPE_NAME(VirtualShadowAllocatePagesComputeType, "VirtualShadowAllocatePagesCompute");
ROCKS_SHADER_TYPE_NAME(VirtualShadowLinkPagesComputeType, "VirtualShadowLinkPagesCompute");
ROCKS_SHADER_TYPE_NAME(VirtualShadowPreparePagesComputeType, "VirtualShadowPreparePagesCompute");
ROCKS_SHADER_TYPE_NAME(VirtualShadowInitPagesComputeType, "VirtualShadowInitPagesCompute");
ROCKS_SHADER_TYPE_NAME(VirtualShadowMergePagesComputeType, "VirtualShadowMergePagesCompute");
ROCKS_SHADER_TYPE_NAME(VirtualShadowStatsComputeType, "VirtualShadowStatsCompute");
// 막는 물체의 HZB(11.4절)다.
ROCKS_SHADER_TYPE_NAME(VirtualShadowSelectHzbComputeType, "VirtualShadowSelectHzbCompute");
ROCKS_SHADER_TYPE_NAME(VirtualShadowBuildHzbComputeType, "VirtualShadowBuildHzbCompute");
// 화면 화소의 요청(3.4절)이다.
ROCKS_SHADER_TYPE_NAME(VirtualShadowRequestComputeType, "VirtualShadowRequestCompute");
// 화면 마스크(10장)다.
ROCKS_SHADER_TYPE_NAME(VirtualShadowDirectionalMaskComputeType,
                       "VirtualShadowDirectionalMaskCompute");
ROCKS_SHADER_TYPE_NAME(VirtualShadowLocalMaskComputeType, "VirtualShadowLocalMaskCompute");
// 시각화(13.6절)다.
ROCKS_SHADER_TYPE_NAME(VirtualShadowVisualizeComputeType, "VirtualShadowVisualizeCompute");
// 보통 메시를 페이지에 나눠 놓고(고르기, 간접 인자, 정렬) 그린다(5.5절). 뒤의 둘은 정점 입력마다
// 있다.
ROCKS_SHADER_TYPE_NAME(VirtualShadowMeshCullComputeType, "VirtualShadowMeshCullCompute");
ROCKS_SHADER_TYPE_NAME(VirtualShadowMeshArgsComputeType, "VirtualShadowMeshArgsCompute");
ROCKS_SHADER_TYPE_NAME(VirtualShadowMeshSortComputeType, "VirtualShadowMeshSortCompute");
ROCKS_SHADER_TYPE_NAME(VirtualShadowDepthVertexType, "VirtualShadowDepthVertex");
ROCKS_SHADER_TYPE_NAME(VirtualShadowDepthPixelType, "VirtualShadowDepthPixel");

inline constexpr char VirtualShadowMapsName[] = "virtualShadowMaps";
inline constexpr char VirtualShadowBlocksName[] = "virtualShadowBlocks";
inline constexpr char VirtualShadowRemapsName[] = "virtualShadowRemaps";
inline constexpr char VirtualShadowMarksName[] = "virtualShadowMarks";
inline constexpr char VirtualShadowInvalidationsName[] = "virtualShadowInvalidations";
inline constexpr char VirtualShadowRedrawName[] = "virtualShadowRedraw";
inline constexpr char VirtualShadowOverflowCountersName[] = "virtualShadowOverflowCounters";
inline constexpr char VirtualShadowPreviousOrderName[] = "virtualShadowPreviousOrder";
inline constexpr char VirtualShadowOffsetsName[] = "virtualShadowOffsets";
inline constexpr char VirtualShadowRecordsName[] = "virtualShadowRecords";
inline constexpr char VirtualShadowOrderName[] = "virtualShadowOrder";
inline constexpr char VirtualShadowTableName[] = "virtualShadowTable";
inline constexpr char VirtualShadowRequestsName[] = "virtualShadowRequests";
inline constexpr char VirtualShadowFlagsName[] = "virtualShadowFlags";
inline constexpr char VirtualShadowStateName[] = "virtualShadowState";
inline constexpr char VirtualShadowInitPagesName[] = "virtualShadowInitPages";
inline constexpr char VirtualShadowCountsName[] = "virtualShadowCounts";
inline constexpr char VirtualShadowDepthsName[] = "virtualShadowDepths";
inline constexpr char VirtualShadowStatsName[] = "virtualShadowStats";
inline constexpr char VirtualShadowLightDataName[] = "virtualShadowLightData";
inline constexpr char VirtualShadowLightGridName[] = "virtualShadowLightGrid";
inline constexpr char VirtualShadowSceneName[] = "virtualShadowScene";
inline constexpr char VirtualShadowInstanceGroupsName[] = "virtualShadowInstanceGroups";
inline constexpr char VirtualShadowMeshInputsName[] = "virtualShadowMeshInputs";
inline constexpr char VirtualShadowMeshStateName[] = "virtualShadowMeshState";
inline constexpr char VirtualShadowMeshItemsName[] = "virtualShadowMeshItems";
inline constexpr char VirtualShadowMeshCountsName[] = "virtualShadowMeshCounts";
inline constexpr char VirtualShadowMeshArgumentsName[] = "virtualShadowMeshArguments";
inline constexpr char VirtualShadowMeshInstancesName[] = "virtualShadowMeshInstances";
inline constexpr char VirtualShadowMeshStatsName[] = "virtualShadowMeshStats";
inline constexpr char VirtualShadowDirectionalMaskName[] = "virtualShadowDirectionalMask";
inline constexpr char VirtualShadowLocalMaskName[] = "virtualShadowLocalMask";
inline constexpr char VirtualShadowVisualizedName[] = "virtualShadowVisualized";
inline constexpr char VirtualShadowHzbPagesName[] = "virtualShadowHzbPages";
inline constexpr char VirtualShadowHzbStateName[] = "virtualShadowHzbState";
inline constexpr char VirtualShadowHzbMipNames[][21] = {
    "virtualShadowHzbMip0", "virtualShadowHzbMip1", "virtualShadowHzbMip2", "virtualShadowHzbMip3",
    "virtualShadowHzbMip4"};

} // namespace rocks::render
