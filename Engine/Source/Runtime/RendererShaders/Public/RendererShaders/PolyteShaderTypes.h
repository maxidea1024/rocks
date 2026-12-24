#pragma once

#include <ShaderCore/ShaderType.h>

// Polyte 엔진 셰이더 타입의 이름과 자원 이름이다(Docs/Design/Polyte 5장).
namespace rocks::render {

ROCKS_SHADER_TYPE_NAME(PolyteInstanceCullComputeType, "PolyteInstanceCullCompute");
ROCKS_SHADER_TYPE_NAME(PolyteNodeCullComputeType, "PolyteNodeCullCompute");
ROCKS_SHADER_TYPE_NAME(PolyteClusterCullComputeType, "PolyteClusterCullCompute");
ROCKS_SHADER_TYPE_NAME(PolyteCullArgsComputeType, "PolyteCullArgsCompute");
ROCKS_SHADER_TYPE_NAME(PolyteCullCountersComputeType, "PolyteCullCountersCompute");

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

} // namespace rocks::render
