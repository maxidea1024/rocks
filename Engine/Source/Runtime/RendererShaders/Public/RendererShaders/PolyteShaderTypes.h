#pragma once

#include <ShaderCore/ShaderType.h>

// Polyte 엔진 셰이더 타입의 이름과 자원 이름이다(Docs/Design/Polyte 5장).
namespace rocks::render {

ROCKS_SHADER_TYPE_NAME(PolyteInstanceCullComputeType, "PolyteInstanceCullCompute");
ROCKS_SHADER_TYPE_NAME(PolyteNodeCullComputeType, "PolyteNodeCullCompute");
ROCKS_SHADER_TYPE_NAME(PolyteClusterCullComputeType, "PolyteClusterCullCompute");
ROCKS_SHADER_TYPE_NAME(PolyteCullArgsComputeType, "PolyteCullArgsCompute");
ROCKS_SHADER_TYPE_NAME(PolyteCullCountersComputeType, "PolyteCullCountersCompute");
ROCKS_SHADER_TYPE_NAME(PolyteClearComputeType, "PolyteClearCompute");
ROCKS_SHADER_TYPE_NAME(PolyteRasterArgsComputeType, "PolyteRasterArgsCompute");
ROCKS_SHADER_TYPE_NAME(PolyteRasterSoftwareComputeType, "PolyteRasterSoftwareCompute");
ROCKS_SHADER_TYPE_NAME(PolyteRasterHardwareVertexType, "PolyteRasterHardwareVertex");
ROCKS_SHADER_TYPE_NAME(PolyteRasterHardwarePixelType, "PolyteRasterHardwarePixel");
ROCKS_SHADER_TYPE_NAME(PolyteDepthExportPixelType, "PolyteDepthExportPixel");
ROCKS_SHADER_TYPE_NAME(PolyteVelocityExportPixelType, "PolyteVelocityExportPixel");
ROCKS_SHADER_TYPE_NAME(PolyteVisualizePixelType, "PolyteVisualizePixel");

inline constexpr char PolyteSceneName[] = "polyteScene";
inline constexpr char PolyteCandidatesName[] = "polyteCandidates";
inline constexpr char PolyteViewsName[] = "polyteViews";
inline constexpr char PolytePagesName[] = "polytePages";
inline constexpr char PolyteHierarchyName[] = "polyteHierarchy";
inline constexpr char PolyteMeshesName[] = "polyteMeshes";
inline constexpr char PolyteLeavesName[] = "polyteLeaves";
inline constexpr char PolyteStateName[] = "polyteState";
inline constexpr char PolyteNodesName[] = "polyteNodes";
inline constexpr char PolyteClustersName[] = "polyteClusters";
inline constexpr char PolyteVisibleName[] = "polyteVisible";
inline constexpr char PolytePostInstancesName[] = "polytePostInstances";
inline constexpr char PolyteArgumentsName[] = "polyteArguments";
inline constexpr char PolyteCounterTargetName[] = "polyteCounterTarget";
inline constexpr char PolyteSectionsName[] = "polyteSections";
inline constexpr char PolyteStateReadName[] = "polyteStateRead";
inline constexpr char PolyteVisibleReadName[] = "polyteVisibleRead";
inline constexpr char PolyteRasterArgumentsName[] = "polyteRasterArguments";
inline constexpr char PolyteVisibilityName[] = "polyteVisibility";
inline constexpr char PolyteExportCameraName[] = "polyteExportCamera";

} // namespace rocks::render
