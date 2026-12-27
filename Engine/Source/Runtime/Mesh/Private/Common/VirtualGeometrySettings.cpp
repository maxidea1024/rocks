#include "SameBits.h"

#include <Mesh/Common/VirtualGeometrySettings.h>

// 가상 기하 설정의 비교다(Docs/Design/MeshEditor 18.2절 5).
namespace rocks {

bool AreVirtualGeometrySettingsEqual(const VirtualGeometrySettings& left,
                                     const VirtualGeometrySettings& right) noexcept {
    using mesh_settings::SameBits;
    return left.enabled == right.enabled && left.explicitTangents == right.explicitTangents &&
           left.lerpUvs == right.lerpUvs && left.separable == right.separable &&
           left.voxelNdf == right.voxelNdf && left.voxelOpacity == right.voxelOpacity &&
           left.shapePreservation == right.shapePreservation &&
           left.positionPrecision == right.positionPrecision &&
           left.normalPrecision == right.normalPrecision &&
           left.tangentPrecision == right.tangentPrecision &&
           left.boneWeightPrecision == right.boneWeightPrecision &&
           left.targetMinimumResidencyInKb == right.targetMinimumResidencyInKb &&
           SameBits(left.keepPercentTriangles, right.keepPercentTriangles) &&
           SameBits(left.trimRelativeError, right.trimRelativeError) &&
           left.generateFallback == right.generateFallback &&
           left.fallbackTarget == right.fallbackTarget &&
           SameBits(left.fallbackPercentTriangles, right.fallbackPercentTriangles) &&
           SameBits(left.fallbackRelativeError, right.fallbackRelativeError) &&
           SameBits(left.maxEdgeLengthFactor, right.maxEdgeLengthFactor) &&
           left.numRays == right.numRays && left.voxelLevel == right.voxelLevel &&
           SameBits(left.rayBackUp, right.rayBackUp) &&
           left.displacementUvChannel == right.displacementUvChannel;
}

} // namespace rocks
