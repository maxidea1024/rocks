#include <Mesh/SkeletalMesh/SkeletalMeshReductionSettings.h>

#include "../Common/SameBits.h"

// 스킨 메시 축소 활성 판정이다(Docs/Design/MeshAnimationAssets 6.7.1절 4 — UE 스킨 축소기
// IsReductionActive, SkeletalMeshReductionPlugin.cpp:69).
namespace rocks {

bool IsSkeletalMeshReductionActive(const SkeletalMeshReductionSettings& settings,
                                   uint32 vertexCount, uint32 triangleCount) noexcept {
    switch (settings.terminationCriterion) {
    case SkeletalMeshReductionTermination::Triangles:
        return settings.percentTriangles < MeshReductionNoReductionThreshold ||
               settings.maxTrianglesFromPercent < triangleCount;
    case SkeletalMeshReductionTermination::Vertices:
        return settings.percentVertices < MeshReductionNoReductionThreshold ||
               settings.maxVerticesFromPercent < vertexCount;
    case SkeletalMeshReductionTermination::TrianglesOrVertices:
        return settings.percentTriangles < MeshReductionNoReductionThreshold ||
               settings.percentVertices < MeshReductionNoReductionThreshold;
    // 절대 수 기준은 수가 상한보다 크면 줄인다.
    case SkeletalMeshReductionTermination::AbsoluteTriangles:
        return settings.maxTriangles < triangleCount;
    case SkeletalMeshReductionTermination::AbsoluteVertices:
        return settings.maxVertices < vertexCount;
    case SkeletalMeshReductionTermination::AbsoluteTrianglesOrVertices:
        return settings.maxVertices < vertexCount || settings.maxTriangles < triangleCount;
    }

    return false;
}

bool AreSkeletalMeshReductionSettingsEqual(const SkeletalMeshReductionSettings& left,
                                           const SkeletalMeshReductionSettings& right) noexcept {
    using mesh_settings::SameBits;
    return left.terminationCriterion == right.terminationCriterion &&
           SameBits(left.percentTriangles, right.percentTriangles) &&
           SameBits(left.percentVertices, right.percentVertices) &&
           left.maxTriangles == right.maxTriangles && left.maxVertices == right.maxVertices &&
           left.maxTrianglesFromPercent == right.maxTrianglesFromPercent &&
           left.maxVerticesFromPercent == right.maxVerticesFromPercent &&
           SameBits(left.maxDeviationPercent, right.maxDeviationPercent) &&
           left.reductionMethod == right.reductionMethod &&
           left.silhouetteImportance == right.silhouetteImportance &&
           left.textureImportance == right.textureImportance &&
           left.shadingImportance == right.shadingImportance &&
           left.skinningImportance == right.skinningImportance &&
           left.remapMorphTargets == right.remapMorphTargets &&
           left.recalculateNormals == right.recalculateNormals &&
           SameBits(left.weldingThreshold, right.weldingThreshold) &&
           SameBits(left.normalsThreshold, right.normalsThreshold) &&
           left.maxBonesPerVertex == right.maxBonesPerVertex &&
           left.enforceBoneBoundaries == right.enforceBoneBoundaries &&
           left.mergeCoincidentVertexBones == right.mergeCoincidentVertexBones &&
           SameBits(left.volumeImportance, right.volumeImportance) &&
           left.lockEdges == right.lockEdges &&
           left.lockColorBoundaries == right.lockColorBoundaries &&
           left.improveTrianglesForCloth == right.improveTrianglesForCloth &&
           left.baseLod == right.baseLod;
}

} // namespace rocks
