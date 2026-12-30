#include "SameBits.h"

#include <Mesh/Common/MeshReductionSettings.h>

// 메시 축소 활성 판정이다(Docs/Design/MeshAnimationAssets 5.5.1절 5 — UE 기본 축소기
// IsReductionActive, QuadricMeshReduction.cpp).
namespace rocks {

bool IsMeshReductionActive(const MeshReductionSettings& settings, uint32 vertexCount,
                           uint32 triangleCount) noexcept {
    const bool triangles = settings.percentTriangles < MeshReductionNoReductionThreshold ||
                           settings.maxTriangles < triangleCount;
    const bool vertices = settings.percentVertices < MeshReductionNoReductionThreshold ||
                          settings.maxVertices < vertexCount;
    switch (settings.terminationCriterion) {
    case MeshReductionTermination::Triangles:
        return triangles;
    case MeshReductionTermination::Vertices:
        return vertices;
    case MeshReductionTermination::Any:
        return triangles || vertices;
    }

    return false;
}

bool AreMeshReductionSettingsEqual(const MeshReductionSettings& left,
                                   const MeshReductionSettings& right) noexcept {
    using mesh_settings::SameBits;
    return SameBits(left.percentTriangles, right.percentTriangles) &&
           left.maxTriangles == right.maxTriangles &&
           SameBits(left.percentVertices, right.percentVertices) &&
           left.maxVertices == right.maxVertices &&
           SameBits(left.maxDeviation, right.maxDeviation) &&
           SameBits(left.pixelError, right.pixelError) &&
           SameBits(left.weldingThreshold, right.weldingThreshold) &&
           SameBits(left.hardAngleThreshold, right.hardAngleThreshold) &&
           left.baseLod == right.baseLod &&
           left.silhouetteImportance == right.silhouetteImportance &&
           left.textureImportance == right.textureImportance &&
           left.shadingImportance == right.shadingImportance &&
           left.recalculateNormals == right.recalculateNormals &&
           left.generateUniqueLightmapUVs == right.generateUniqueLightmapUVs &&
           left.keepSymmetry == right.keepSymmetry &&
           left.visibilityAided == right.visibilityAided &&
           left.cullOccluded == right.cullOccluded &&
           left.terminationCriterion == right.terminationCriterion &&
           left.visibilityAggressiveness == right.visibilityAggressiveness &&
           left.vertexColorImportance == right.vertexColorImportance;
}

} // namespace rocks
