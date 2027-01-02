#pragma once

#include <ShaderCore/ShaderType.h>

// Polyte 엔진 셰이더 타입의 이름과 자원 이름이다(Docs/Design/Polyte 5장).
namespace rocks::render {

ROCKS_SHADER_TYPE_NAME(PolyteInstanceCullComputeType, "PolyteInstanceCullCompute");
ROCKS_SHADER_TYPE_NAME(PolyteNodeCullComputeType, "PolyteNodeCullCompute");
ROCKS_SHADER_TYPE_NAME(PolyteClusterCullComputeType, "PolyteClusterCullCompute");
// 위의 셋이 가상 그림자의 view를 고르는가다(0·1 — Docs/Design/VirtualShadows 5.4절).
inline constexpr char PolyteVirtualShadowsDimension[] = "POLYTE_VIRTUAL_SHADOWS";
ROCKS_SHADER_TYPE_NAME(PolyteCullArgsComputeType, "PolyteCullArgsCompute");
ROCKS_SHADER_TYPE_NAME(PolyteCullCountersComputeType, "PolyteCullCountersCompute");
ROCKS_SHADER_TYPE_NAME(PolyteClearComputeType, "PolyteClearCompute");
ROCKS_SHADER_TYPE_NAME(PolyteRasterArgsComputeType, "PolyteRasterArgsCompute");
ROCKS_SHADER_TYPE_NAME(PolyteRasterSoftwareComputeType, "PolyteRasterSoftwareCompute");
ROCKS_SHADER_TYPE_NAME(PolyteRasterHardwareVertexType, "PolyteRasterHardwareVertex");
ROCKS_SHADER_TYPE_NAME(PolyteRasterHardwarePixelType, "PolyteRasterHardwarePixel");
// 하드웨어로 그리는 voxel cluster다(10.6.3절).
ROCKS_SHADER_TYPE_NAME(PolyteRasterVoxelVertexType, "PolyteRasterVoxelVertex");
ROCKS_SHADER_TYPE_NAME(PolyteRasterVoxelPixelType, "PolyteRasterVoxelPixel");
ROCKS_SHADER_TYPE_NAME(PolyteMaterialClusterCountComputeType, "PolyteMaterialClusterCountCompute");
ROCKS_SHADER_TYPE_NAME(PolyteMaterialClusterArgsComputeType, "PolyteMaterialClusterArgsCompute");
ROCKS_SHADER_TYPE_NAME(PolyteMaterialClusterListComputeType, "PolyteMaterialClusterListCompute");
// 변위 섹션의 삼각형을 나눈다(9.4절).
ROCKS_SHADER_TYPE_NAME(PolyteTessellateClustersComputeType, "PolyteTessellateClustersCompute");
ROCKS_SHADER_TYPE_NAME(PolyteTessellateArgsComputeType, "PolyteTessellateArgsCompute");
ROCKS_SHADER_TYPE_NAME(PolyteTessellateTrianglesComputeType, "PolyteTessellateTrianglesCompute");
ROCKS_SHADER_TYPE_NAME(PolyteTessellateSplitComputeType, "PolyteTessellateSplitCompute");
ROCKS_SHADER_TYPE_NAME(PolyteTessellateRefitRowsComputeType, "PolyteTessellateRefitRowsCompute");
ROCKS_SHADER_TYPE_NAME(PolyteTessellateRowsComputeType, "PolyteTessellateRowsCompute");
ROCKS_SHADER_TYPE_NAME(PolyteTessellateListComputeType, "PolyteTessellateListCompute");
ROCKS_SHADER_TYPE_NAME(PolyteTessellateStatisticsComputeType, "PolyteTessellateStatisticsCompute");
// 머티리얼이 깊이를 정하는 섹션을 그리는 머티리얼 셰이더 타입이다(정점 입력 Polyte만 — 5.7절).
ROCKS_SHADER_TYPE_NAME(PolytePatchSplitArgsComputeType, "PolytePatchSplitArgsCompute");
ROCKS_SHADER_TYPE_NAME(PolytePatchSplitComputeType, "PolytePatchSplitCompute");
ROCKS_SHADER_TYPE_NAME(PolytePatchBinCountComputeType, "PolytePatchBinCountCompute");
ROCKS_SHADER_TYPE_NAME(PolytePatchBinRowsComputeType, "PolytePatchBinRowsCompute");
ROCKS_SHADER_TYPE_NAME(PolytePatchBinListComputeType, "PolytePatchBinListCompute");
ROCKS_SHADER_TYPE_NAME(PolyteMaterialRasterVertexType, "PolyteMaterialRasterVertex");
ROCKS_SHADER_TYPE_NAME(PolyteMaterialRasterPixelType, "PolyteMaterialRasterPixel");
// 표면을 미는 머티리얼을 compute로 그리는 둘이다(13.4절).
ROCKS_SHADER_TYPE_NAME(PolyteMaterialRasterClusterComputeType,
                       "PolyteMaterialRasterClusterCompute");
ROCKS_SHADER_TYPE_NAME(PolyteMaterialRasterPatchComputeType, "PolyteMaterialRasterPatchCompute");
// 그림자의 고정 기능 칸과 머티리얼 칸이다(5.8.2절). 뒤의 둘은 정점 입력 Polyte의 머티리얼 셰이더다.
ROCKS_SHADER_TYPE_NAME(PolyteShadowDepthVertexType, "PolyteShadowDepthVertex");
ROCKS_SHADER_TYPE_NAME(PolyteShadowDepthPixelType, "PolyteShadowDepthPixel");
// 그림자의 voxel 칸이다(10.6.5절).
ROCKS_SHADER_TYPE_NAME(PolyteVoxelShadowVertexType, "PolyteVoxelShadowVertex");
ROCKS_SHADER_TYPE_NAME(PolyteVoxelShadowPixelType, "PolyteVoxelShadowPixel");
// 가상 그림자의 풀에 그리는 고정 기능 칸과 voxel 칸이다(Docs/Design/VirtualShadows 5.4절).
ROCKS_SHADER_TYPE_NAME(PolyteVirtualShadowVertexType, "PolyteVirtualShadowVertex");
ROCKS_SHADER_TYPE_NAME(PolyteVirtualShadowPixelType, "PolyteVirtualShadowPixel");
ROCKS_SHADER_TYPE_NAME(PolyteVirtualShadowVoxelVertexType, "PolyteVirtualShadowVoxelVertex");
ROCKS_SHADER_TYPE_NAME(PolyteVirtualShadowVoxelPixelType, "PolyteVirtualShadowVoxelPixel");
// 작은 삼각형과 voxel을 그 풀에 직접 채우는 CS다(12장).
ROCKS_SHADER_TYPE_NAME(PolyteVirtualShadowRasterComputeType, "PolyteVirtualShadowRasterCompute");
ROCKS_SHADER_TYPE_NAME(PolyteShadowMaterialVertexType, "PolyteShadowMaterialVertex");
ROCKS_SHADER_TYPE_NAME(PolyteShadowMaterialPixelType, "PolyteShadowMaterialPixel");
// 표면을 미는 머티리얼을 그 풀에 compute로 그리는 둘이다(13.4.3절).
ROCKS_SHADER_TYPE_NAME(PolyteShadowMaterialClusterComputeType,
                       "PolyteShadowMaterialClusterCompute");
ROCKS_SHADER_TYPE_NAME(PolyteShadowMaterialPatchComputeType, "PolyteShadowMaterialPatchCompute");
// custom depth, 집기, 선택 깊이의 고정 기능 칸과 머티리얼 칸이다(5.8.3절).
ROCKS_SHADER_TYPE_NAME(PolyteViewDepthVertexType, "PolyteViewDepthVertex");
ROCKS_SHADER_TYPE_NAME(PolyteViewDepthPixelType, "PolyteViewDepthPixel");
ROCKS_SHADER_TYPE_NAME(PolyteHitProxyPixelType, "PolyteHitProxyPixel");
ROCKS_SHADER_TYPE_NAME(PolyteEditorSelectionPixelType, "PolyteEditorSelectionPixel");
// custom depth, 집기, 선택 깊이의 voxel 칸이다(10.6.5절).
ROCKS_SHADER_TYPE_NAME(PolyteVoxelViewDepthVertexType, "PolyteVoxelViewDepthVertex");
ROCKS_SHADER_TYPE_NAME(PolyteVoxelViewDepthPixelType, "PolyteVoxelViewDepthPixel");
ROCKS_SHADER_TYPE_NAME(PolyteVoxelHitProxyPixelType, "PolyteVoxelHitProxyPixel");
ROCKS_SHADER_TYPE_NAME(PolyteVoxelEditorSelectionPixelType, "PolyteVoxelEditorSelectionPixel");
ROCKS_SHADER_TYPE_NAME(PolyteViewDepthMaterialVertexType, "PolyteViewDepthMaterialVertex");
ROCKS_SHADER_TYPE_NAME(PolyteViewDepthMaterialPixelType, "PolyteViewDepthMaterialPixel");
ROCKS_SHADER_TYPE_NAME(PolyteHitProxyMaterialPixelType, "PolyteHitProxyMaterialPixel");
ROCKS_SHADER_TYPE_NAME(PolyteEditorSelectionMaterialPixelType,
                       "PolyteEditorSelectionMaterialPixel");
ROCKS_SHADER_TYPE_NAME(PolyteRadiaCardVertexType, "PolyteRadiaCardVertex");
ROCKS_SHADER_TYPE_NAME(PolyteRadiaCardPixelType, "PolyteRadiaCardPixel");
ROCKS_SHADER_TYPE_NAME(PolyteDepthExportPixelType, "PolyteDepthExportPixel");
ROCKS_SHADER_TYPE_NAME(PolyteVelocityExportPixelType, "PolyteVelocityExportPixel");
ROCKS_SHADER_TYPE_NAME(PolyteMaterialDepthPixelType, "PolyteMaterialDepthPixel");
ROCKS_SHADER_TYPE_NAME(PolyteShadingStencilPixelType, "PolyteShadingStencilPixel");
ROCKS_SHADER_TYPE_NAME(PolyteTileCountComputeType, "PolyteTileCountCompute");
ROCKS_SHADER_TYPE_NAME(PolyteTileArgsComputeType, "PolyteTileArgsCompute");
ROCKS_SHADER_TYPE_NAME(PolyteTileListComputeType, "PolyteTileListCompute");
ROCKS_SHADER_TYPE_NAME(PolyteVisualizePixelType, "PolyteVisualizePixel");
ROCKS_SHADER_TYPE_NAME(PolyteOverdrawVertexType, "PolyteOverdrawVertex");
ROCKS_SHADER_TYPE_NAME(PolyteOverdrawPixelType, "PolyteOverdrawPixel");
ROCKS_SHADER_TYPE_NAME(PolyteOverdrawVoxelVertexType, "PolyteOverdrawVoxelVertex");
ROCKS_SHADER_TYPE_NAME(PolyteOverdrawVoxelPixelType, "PolyteOverdrawVoxelPixel");
ROCKS_SHADER_TYPE_NAME(PolyteFallbackVertexType, "PolyteFallbackVertex");
ROCKS_SHADER_TYPE_NAME(PolyteFallbackPixelType, "PolyteFallbackPixel");

inline constexpr char PolyteSceneName[] = "polyteScene";
inline constexpr char PolyteSkinName[] = "polyteSkin";
inline constexpr char PolyteAttachmentsName[] = "polyteAttachments";
inline constexpr char PolyteCandidatesName[] = "polyteCandidates";
inline constexpr char PolyteViewsName[] = "polyteViews";
inline constexpr char PolytePagesName[] = "polytePages";
inline constexpr char PolyteHierarchyName[] = "polyteHierarchy";
inline constexpr char PolyteMeshesName[] = "polyteMeshes";
inline constexpr char PolyteLeavesName[] = "polyteLeaves";
inline constexpr char PolyteInstanceGroupsName[] = "polyteInstanceGroups";
inline constexpr char PolyteInstanceCustomDataName[] = "polyteInstanceCustomData";
inline constexpr char PolyteStateName[] = "polyteState";
inline constexpr char PolyteNodesName[] = "polyteNodes";
inline constexpr char PolyteClustersName[] = "polyteClusters";
inline constexpr char PolyteVisibleName[] = "polyteVisible";
inline constexpr char PolytePostInstancesName[] = "polytePostInstances";
inline constexpr char PolyteArgumentsName[] = "polyteArguments";
inline constexpr char PolyteCounterTargetName[] = "polyteCounterTarget";
inline constexpr char PolytePageRequestsName[] = "polytePageRequests";
inline constexpr char PolyteSectionsName[] = "polyteSections";
inline constexpr char PolyteStateReadName[] = "polyteStateRead";
inline constexpr char PolyteVisibleReadName[] = "polyteVisibleRead";
inline constexpr char PolyteRasterArgumentsName[] = "polyteRasterArguments";
inline constexpr char PolyteVisibilityName[] = "polyteVisibility";
inline constexpr char PolyteExportCameraName[] = "polyteExportCamera";
inline constexpr char PolyteBinFlagsName[] = "polyteBinFlags";
inline constexpr char PolyteBinRemapName[] = "polyteBinRemap";
inline constexpr char PolyteBinStateName[] = "polyteBinState";
inline constexpr char PolyteBinStateReadName[] = "polyteBinStateRead";
inline constexpr char PolyteBinArgumentsName[] = "polyteBinArguments";
inline constexpr char PolyteTessellationName[] = "polyteTessellation";
inline constexpr char PolyteTessellationReadName[] = "polyteTessellationRead";
inline constexpr char PolyteDisplacementName[] = "polyteDisplacement";
inline constexpr char PolytePatchTableName[] = "polytePatchTable";
inline constexpr char PolyteTileListName[] = "polyteTileList";
inline constexpr char PolyteFallbackBoxesName[] = "polyteFallbackBoxes";
inline constexpr char PolyteFallbackCameraName[] = "polyteFallbackCamera";

} // namespace rocks::render
