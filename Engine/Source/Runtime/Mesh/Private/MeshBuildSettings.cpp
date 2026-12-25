#include <Mesh/MeshBuildSettings.h>
#include <Platform/Memory.h>

// 빌드 설정 필드 번호의 이름·상태·기본값 비교다(Docs/Design/MeshAnimationAssets 4.1절).
namespace rocks {

namespace {

// 두 값의 비트가 같은지다(-0.0과 +0.0도 가른다 — "기본값이 아님"을 저장 byte로 판정한다).
template <class T>
bool SameBits(const T& left, const T& right) noexcept {
    return platform::MemoryEquals(&left, &right, sizeof(T));
}

// 공통 필드 field의 값이 다른지다(실수는 비트 비교). 스킨 필드와 모르는 값은 false다.
bool CommonFieldDiffers(const MeshBuildSettings& left, const MeshBuildSettings& right,
                        MeshBuildSettingField field) noexcept {
    switch (field) {
    case MeshBuildSettingField::RecomputeNormals:
        return left.recomputeNormals != right.recomputeNormals;
    case MeshBuildSettingField::RecomputeTangents:
        return left.recomputeTangents != right.recomputeTangents;
    case MeshBuildSettingField::UseMikkTSpace:
        return left.useMikkTSpace != right.useMikkTSpace;
    case MeshBuildSettingField::ComputeWeightedNormals:
        return left.computeWeightedNormals != right.computeWeightedNormals;
    case MeshBuildSettingField::RemoveDegenerates:
        return left.removeDegenerates != right.removeDegenerates;
    case MeshBuildSettingField::BuildReversedIndexBuffer:
        return left.buildReversedIndexBuffer != right.buildReversedIndexBuffer;
    case MeshBuildSettingField::UseHighPrecisionTangentBasis:
        return left.useHighPrecisionTangentBasis != right.useHighPrecisionTangentBasis;
    case MeshBuildSettingField::UseFullPrecisionUVs:
        return left.useFullPrecisionUVs != right.useFullPrecisionUVs;
    case MeshBuildSettingField::GenerateLightmapUVs:
        return left.generateLightmapUVs != right.generateLightmapUVs;
    case MeshBuildSettingField::MinLightmapResolution:
        return left.minLightmapResolution != right.minLightmapResolution;
    case MeshBuildSettingField::SrcLightmapIndex:
        return left.srcLightmapIndex != right.srcLightmapIndex;
    case MeshBuildSettingField::DstLightmapIndex:
        return left.dstLightmapIndex != right.dstLightmapIndex;
    case MeshBuildSettingField::BuildScale:
        return !SameBits(left.buildScale.x, right.buildScale.x) ||
               !SameBits(left.buildScale.y, right.buildScale.y) ||
               !SameBits(left.buildScale.z, right.buildScale.z);
    case MeshBuildSettingField::GenerateDistanceFieldAsIfTwoSided:
        return left.generateDistanceFieldAsIfTwoSided != right.generateDistanceFieldAsIfTwoSided;
    case MeshBuildSettingField::DistanceFieldResolutionScale:
        return !SameBits(left.distanceFieldResolutionScale, right.distanceFieldResolutionScale);
    case MeshBuildSettingField::MaxRadiaMeshCards:
        return left.maxRadiaMeshCards != right.maxRadiaMeshCards;
    case MeshBuildSettingField::SupportFaceRemap:
        return left.supportFaceRemap != right.supportFaceRemap;
    case MeshBuildSettingField::UseHighPrecisionSkinWeights:
    case MeshBuildSettingField::ThresholdPosition:
    case MeshBuildSettingField::ThresholdTangentNormal:
    case MeshBuildSettingField::ThresholdUV:
    case MeshBuildSettingField::MorphThresholdPosition:
    case MeshBuildSettingField::BoneInfluenceLimit:
        return false;
    }

    return false;
}

} // namespace

const char* MeshBuildSettingFieldName(MeshBuildSettingField field) noexcept {
    switch (field) {
    case MeshBuildSettingField::RecomputeNormals:
        return "recomputeNormals";
    case MeshBuildSettingField::RecomputeTangents:
        return "recomputeTangents";
    case MeshBuildSettingField::UseMikkTSpace:
        return "useMikkTSpace";
    case MeshBuildSettingField::ComputeWeightedNormals:
        return "computeWeightedNormals";
    case MeshBuildSettingField::RemoveDegenerates:
        return "removeDegenerates";
    case MeshBuildSettingField::BuildReversedIndexBuffer:
        return "buildReversedIndexBuffer";
    case MeshBuildSettingField::UseHighPrecisionTangentBasis:
        return "useHighPrecisionTangentBasis";
    case MeshBuildSettingField::UseFullPrecisionUVs:
        return "useFullPrecisionUVs";
    case MeshBuildSettingField::GenerateLightmapUVs:
        return "generateLightmapUVs";
    case MeshBuildSettingField::MinLightmapResolution:
        return "minLightmapResolution";
    case MeshBuildSettingField::SrcLightmapIndex:
        return "srcLightmapIndex";
    case MeshBuildSettingField::DstLightmapIndex:
        return "dstLightmapIndex";
    case MeshBuildSettingField::BuildScale:
        return "buildScale";
    case MeshBuildSettingField::GenerateDistanceFieldAsIfTwoSided:
        return "generateDistanceFieldAsIfTwoSided";
    case MeshBuildSettingField::DistanceFieldResolutionScale:
        return "distanceFieldResolutionScale";
    case MeshBuildSettingField::MaxRadiaMeshCards:
        return "maxRadiaMeshCards";
    case MeshBuildSettingField::SupportFaceRemap:
        return "supportFaceRemap";
    case MeshBuildSettingField::UseHighPrecisionSkinWeights:
        return "useHighPrecisionSkinWeights";
    case MeshBuildSettingField::ThresholdPosition:
        return "thresholdPosition";
    case MeshBuildSettingField::ThresholdTangentNormal:
        return "thresholdTangentNormal";
    case MeshBuildSettingField::ThresholdUV:
        return "thresholdUV";
    case MeshBuildSettingField::MorphThresholdPosition:
        return "morphThresholdPosition";
    case MeshBuildSettingField::BoneInfluenceLimit:
        return "boneInfluenceLimit";
    }

    return "Unknown";
}

bool IsPreservedMeshBuildSetting(MeshBuildSettingField field) noexcept {
    switch (field) {
    case MeshBuildSettingField::BuildReversedIndexBuffer:
    case MeshBuildSettingField::SupportFaceRemap:
        return true;
    case MeshBuildSettingField::MaxRadiaMeshCards:
    case MeshBuildSettingField::GenerateDistanceFieldAsIfTwoSided:
    case MeshBuildSettingField::DistanceFieldResolutionScale:
    case MeshBuildSettingField::RecomputeNormals:
    case MeshBuildSettingField::RecomputeTangents:
    case MeshBuildSettingField::UseMikkTSpace:
    case MeshBuildSettingField::ComputeWeightedNormals:
    case MeshBuildSettingField::RemoveDegenerates:
    case MeshBuildSettingField::UseHighPrecisionTangentBasis:
    case MeshBuildSettingField::UseFullPrecisionUVs:
    case MeshBuildSettingField::GenerateLightmapUVs:
    case MeshBuildSettingField::MinLightmapResolution:
    case MeshBuildSettingField::SrcLightmapIndex:
    case MeshBuildSettingField::DstLightmapIndex:
    case MeshBuildSettingField::BuildScale:
    case MeshBuildSettingField::UseHighPrecisionSkinWeights:
    case MeshBuildSettingField::ThresholdPosition:
    case MeshBuildSettingField::ThresholdTangentNormal:
    case MeshBuildSettingField::ThresholdUV:
    case MeshBuildSettingField::MorphThresholdPosition:
    case MeshBuildSettingField::BoneInfluenceLimit:
        return false;
    }

    return false;
}

bool IsPreservedSkinnedMeshBuildSetting(MeshBuildSettingField field) noexcept {
    switch (field) {
    // 거리장과 카드는 정적 메시만 만든다(Renderer 37.5a·37.5e절).
    case MeshBuildSettingField::GenerateDistanceFieldAsIfTwoSided:
    case MeshBuildSettingField::DistanceFieldResolutionScale:
    case MeshBuildSettingField::MaxRadiaMeshCards:
    case MeshBuildSettingField::BuildScale:
    case MeshBuildSettingField::GenerateLightmapUVs:
    case MeshBuildSettingField::MinLightmapResolution:
    case MeshBuildSettingField::SrcLightmapIndex:
    case MeshBuildSettingField::DstLightmapIndex:
        return true;
    default:
        return IsPreservedMeshBuildSetting(field);
    }
}

bool IsMeshBuildSettingChanged(const MeshBuildSettings& settings,
                               MeshBuildSettingField field) noexcept {
    return CommonFieldDiffers(settings, MeshBuildSettings{}, field);
}

bool AreMeshBuildSettingsEqual(const MeshBuildSettings& left,
                               const MeshBuildSettings& right) noexcept {
    for (uint32 field = 0; field < MeshBuildSettingFieldCount; ++field) {
        if (CommonFieldDiffers(left, right, static_cast<MeshBuildSettingField>(field))) {
            return false;
        }
    }

    return true;
}

bool IsMeshBuildSettingChanged(const SkinnedMeshBuildSettings& settings,
                               MeshBuildSettingField field) noexcept {
    const SkinnedMeshBuildSettings defaults;
    switch (field) {
    case MeshBuildSettingField::UseHighPrecisionSkinWeights:
        return settings.useHighPrecisionSkinWeights != defaults.useHighPrecisionSkinWeights;
    case MeshBuildSettingField::ThresholdPosition:
        return !SameBits(settings.thresholdPosition, defaults.thresholdPosition);
    case MeshBuildSettingField::ThresholdTangentNormal:
        return !SameBits(settings.thresholdTangentNormal, defaults.thresholdTangentNormal);
    case MeshBuildSettingField::ThresholdUV:
        return !SameBits(settings.thresholdUV, defaults.thresholdUV);
    case MeshBuildSettingField::MorphThresholdPosition:
        return !SameBits(settings.morphThresholdPosition, defaults.morphThresholdPosition);
    case MeshBuildSettingField::BoneInfluenceLimit:
        return settings.boneInfluenceLimit != defaults.boneInfluenceLimit;
    default:
        return IsMeshBuildSettingChanged(static_cast<const MeshBuildSettings&>(settings), field);
    }
}

} // namespace rocks
