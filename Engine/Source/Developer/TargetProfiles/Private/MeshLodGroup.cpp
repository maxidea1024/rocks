#include <TargetProfiles/MeshLodGroup.h>

#include <Core/Text/Name.h>
#include <TargetProfiles/TargetProfile.h>

// 정적 메시 LOD 그룹 값의 검사와 찾기다(Docs/Design/MeshAnimationAssets 5.8절).
namespace rocks {

namespace {

namespace mesh_lod_group {

// NaN도 거짓이다.
bool IsWithin(float value, float low, float high) noexcept {
    return value >= low && value <= high;
}

bool IsFraction(float value) noexcept {
    return IsWithin(value, 0.0f, 1.0f);
}

bool IsImportanceBias(int32 value) noexcept {
    return value >= -MeshLodGroupMaxImportanceBias && value <= MeshLodGroupMaxImportanceBias;
}

bool AreLimitsValid(const Array<uint32>& limits, uint32 least) noexcept {
    if (limits.Size() > MeshLodGroupMaxLods) {
        return false;
    }

    for (const uint32 limit : limits) {
        if (limit < least) {
            return false;
        }
    }

    return true;
}

bool AreDefaultsValid(const MeshLodGroup& group) noexcept {
    return group.lodCount >= 1 && group.lodCount <= MeshLodGroupMaxLods &&
           group.streamedLods <= MeshLodGroupMaxLods && group.lightMapResolution >= 0 &&
           group.lightMapResolution <= MeshLodGroupMaxLightMapResolution &&
           IsFraction(group.basePercentTriangles) && IsFraction(group.basePercentVertices) &&
           IsFraction(group.lodPercentTriangles) && IsFraction(group.lodPercentVertices) &&
           AreLimitsValid(group.maxTriangles, MeshLodGroupMinTriangles) &&
           AreLimitsValid(group.maxVertices, MeshLodGroupMinVertices) &&
           IsWithin(group.maxDeviation, 0.0f, MeshLodGroupMaxDeviation) &&
           IsWithin(group.pixelError, MeshLodGroupMinPixelError, MeshLodGroupMaxPixelError) &&
           IsWithin(group.weldingThreshold, 0.0f, MeshLodGroupMaxWeldingThreshold) &&
           IsWithin(group.hardAngleThreshold, 0.0f, MeshLodGroupMaxHardAngle);
}

bool AreAdjustmentsValid(const MeshLodGroup& group) noexcept {
    return IsFraction(group.basePercentTrianglesScale) &&
           IsFraction(group.basePercentVerticesScale) &&
           IsFraction(group.lodPercentTrianglesScale) &&
           IsFraction(group.lodPercentVerticesScale) &&
           IsWithin(group.maxDeviationBias, -MeshLodGroupMaxDeviation, MeshLodGroupMaxDeviation) &&
           IsWithin(group.pixelErrorBias, -MeshLodGroupMaxPixelError, MeshLodGroupMaxPixelError) &&
           IsWithin(group.weldingThresholdBias, -MeshLodGroupMaxWeldingThreshold,
                    MeshLodGroupMaxWeldingThreshold) &&
           IsWithin(group.hardAngleThresholdBias, -MeshLodGroupMaxHardAngle,
                    MeshLodGroupMaxHardAngle) &&
           IsImportanceBias(group.silhouetteImportanceBias) &&
           IsImportanceBias(group.textureImportanceBias) &&
           IsImportanceBias(group.shadingImportanceBias);
}

} // namespace mesh_lod_group

} // namespace

bool IsMeshLodGroupValid(const MeshLodGroup& group) noexcept {
    return mesh_lod_group::AreDefaultsValid(group) && mesh_lod_group::AreAdjustmentsValid(group);
}

const MeshLodGroup* FindMeshLodGroup(const TargetProfile& profile, StringView name) noexcept {
    // 테이블에는 None이 없다(읽을 때 거부한다).
    for (const auto& entry : profile.meshLodGroups) {
        if (NameTextEquals(entry.key.View(), name)) {
            return &entry.value;
        }
    }

    return nullptr;
}

} // namespace rocks
