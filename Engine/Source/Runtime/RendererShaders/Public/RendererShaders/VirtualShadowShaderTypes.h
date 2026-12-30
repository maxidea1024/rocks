#pragma once

#include <ShaderCore/ShaderType.h>

// 가상 그림자 엔진 셰이더 타입의 이름과 자원 이름이다(Docs/Design/VirtualShadows).
namespace rocks::render {

// 페이지 관리(3장)다.
ROCKS_SHADER_TYPE_NAME(VirtualShadowMarkPagesComputeType, "VirtualShadowMarkPagesCompute");
ROCKS_SHADER_TYPE_NAME(VirtualShadowUpdatePagesComputeType, "VirtualShadowUpdatePagesCompute");
ROCKS_SHADER_TYPE_NAME(VirtualShadowSortPagesComputeType, "VirtualShadowSortPagesCompute");
ROCKS_SHADER_TYPE_NAME(VirtualShadowCountRequestsComputeType, "VirtualShadowCountRequestsCompute");
ROCKS_SHADER_TYPE_NAME(VirtualShadowAllocatePagesComputeType, "VirtualShadowAllocatePagesCompute");
ROCKS_SHADER_TYPE_NAME(VirtualShadowLinkPagesComputeType, "VirtualShadowLinkPagesCompute");
ROCKS_SHADER_TYPE_NAME(VirtualShadowPreparePagesComputeType, "VirtualShadowPreparePagesCompute");
ROCKS_SHADER_TYPE_NAME(VirtualShadowInitPagesComputeType, "VirtualShadowInitPagesCompute");
ROCKS_SHADER_TYPE_NAME(VirtualShadowStatsComputeType, "VirtualShadowStatsCompute");

inline constexpr char VirtualShadowMapsName[] = "virtualShadowMaps";
inline constexpr char VirtualShadowBlocksName[] = "virtualShadowBlocks";
inline constexpr char VirtualShadowRemapsName[] = "virtualShadowRemaps";
inline constexpr char VirtualShadowMarksName[] = "virtualShadowMarks";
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

} // namespace rocks::render
