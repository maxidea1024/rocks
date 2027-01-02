// 노드 설정의 기본 곡선, 복사, 검증이다(Docs/Design/Foliage 15.4절). 범위는 선언의 Min과 Max와
// 같다.
#include <Core/Math/MathUtility.h>
#include <PlantGraph/Nodes/PlantAuxinNodeSettings.h>
#include <PlantGraph/Nodes/PlantBifurcationNodeSettings.h>
#include <PlantGraph/Nodes/PlantBoneReductionSettings.h>
#include <PlantGraph/Nodes/PlantCarveSettings.h>
#include <PlantGraph/Nodes/PlantDirectionalNodeSettings.h>
#include <PlantGraph/Nodes/PlantExportSettings.h>
#include <PlantGraph/Nodes/PlantGravitySettings.h>
#include <PlantGraph/Nodes/PlantPhototropismNodeSettings.h>
#include <PlantGraph/Nodes/PlantPhyllotaxyNodeSettings.h>
#include <PlantGraph/Nodes/PlantPointScatterSettings.h>
#include <PlantGraph/Nodes/PlantRadiusSettings.h>
#include <PlantGraph/Nodes/PlantRemoveBranchesSettings.h>
#include <PlantGraph/Nodes/PlantRotateBranchesSettings.h>
#include <PlantGraph/Nodes/PlantScaleSettings.h>
#include <PlantGraph/Nodes/PlantSeedSettings.h>
#include <PlantGraph/Nodes/PlantSimplifySettings.h>
#include <PlantGraph/Nodes/PlantSlopeSettings.h>

namespace rocks::plant {

namespace {

// NaN은 어느 비교에도 들지 않으므로 함께 걸린다.
bool IsSettingWithin(float value, float minimum, float maximum) noexcept {
    return value >= minimum && value <= maximum;
}

Result<void> SettingCheck(bool isValid) noexcept {
    return isValid ? Result<void>::Success() : Result<void>::Failure(ErrorCode::InvalidArgument);
}

void MakeStraightCurve(TangentCurve& curve) noexcept {
    (void)curve.TryAddKey(0.0f, 0.0f);
    (void)curve.TryAddKey(1.0f, 1.0f);
}

} // namespace

Result<void>
PlantPointScatterSettings::Validate(const PlantPointScatterSettings& settings) noexcept {
    return SettingCheck(
        settings.count >= 1 && settings.count <= 10000 &&
        IsSettingWithin(settings.radius, 0.0f, 1000000.0f) &&
        IsSettingWithin(settings.minSpacing, 0.0f, 1000000.0f) &&
        IsSettingWithin(settings.seedRadius.min, 0.0f, 10000.0f) &&
        IsSettingWithin(settings.seedRadius.max, settings.seedRadius.min, 10000.0f));
}

Result<void> PlantSeedSettings::Validate(const PlantSeedSettings& settings) noexcept {
    return SettingCheck(IsSettingWithin(settings.avoidance, 0.0f, 1.0f) &&
                        IsSettingWithin(settings.avoidanceBias, 0.0f, 1.0f) &&
                        IsSettingWithin(settings.avoidanceCenterReduction, 0.0f, 1.0f));
}

Result<void> PlantExportSettings::TryCopyFrom(const PlantExportSettings& other) noexcept {
    if (auto copied = folder.TryAssign(other.folder.View()); !copied) {
        return copied;
    }

    if (auto copied = assetName.TryAssign(other.assetName.View()); !copied) {
        return copied;
    }

    existingAsset = other.existingAsset;
    meshType = other.meshType;
    exportFoliage = other.exportFoliage;
    createAssembly = other.createAssembly;
    shapePreservation = other.shapePreservation;
    collision = other.collision;
    return Result<void>::Success();
}

Result<void>
PlantExportSettings::Validate([[maybe_unused]] const PlantExportSettings& settings) noexcept {
    return Result<void>::Success();
}

Result<void> PlantGravitySettings::Validate(const PlantGravitySettings& settings) noexcept {
    return SettingCheck(IsSettingWithin(settings.gravity, 0.0f, 10.0f) &&
                        settings.direction.IsFinite() &&
                        IsSettingWithin(settings.angleCorrection, 0.0f, 1.0f));
}

Result<void> PlantSlopeSettings::Validate(const PlantSlopeSettings& settings) noexcept {
    return SettingCheck(IsSettingWithin(settings.slopeAngle, -90.0f, 90.0f) &&
                        IsSettingWithin(settings.slopeDirection, -180.0f, 180.0f) &&
                        IsSettingWithin(settings.bendStrength, 0.0f, 100.0f));
}

Result<void>
PlantBoneReductionSettings::Validate(const PlantBoneReductionSettings& settings) noexcept {
    return SettingCheck(IsSettingWithin(settings.strength, 0.0f, 1.0f));
}

Result<void> PlantScaleSettings::Validate(const PlantScaleSettings& settings) noexcept {
    return SettingCheck(IsSettingWithin(settings.scale, 0.01f, 100.0f));
}

Result<void> PlantCarveSettings::Validate(const PlantCarveSettings& settings) noexcept {
    return SettingCheck(IsSettingWithin(settings.carve, 0.0f, 1.0f));
}

Result<void>
PlantRemoveBranchesSettings::Validate(const PlantRemoveBranchesSettings& settings) noexcept {
    return SettingCheck(IsSettingWithin(settings.threshold, 0.0f, 1.0f));
}

Result<void> PlantSimplifySettings::Validate(const PlantSimplifySettings& settings) noexcept {
    return SettingCheck(IsSettingWithin(settings.amount, 0.0f, 1.0f));
}

PlantRotateBranchesSettings::PlantRotateBranchesSettings(Allocator& allocator) noexcept
    : plantGradient(allocator), branchGradient(allocator) {
    MakeStraightCurve(plantGradient);
    MakeStraightCurve(branchGradient);
}

Result<void>
PlantRotateBranchesSettings::Validate(const PlantRotateBranchesSettings& settings) noexcept {
    return SettingCheck(IsSettingWithin(settings.rotation, -180.0f, 180.0f) &&
                        settings.startGeneration >= 1 && settings.startGeneration <= 1000 &&
                        settings.generationCount >= 0 && settings.generationCount <= 1000 &&
                        IsSettingWithin(settings.branchGradientBias, 0.0f, 1.0f) &&
                        IsSettingWithin(settings.randomness, 0.0f, 1.0f));
}

Result<void>
PlantRotateBranchesSettings::TryCopyFrom(const PlantRotateBranchesSettings& other) noexcept {
    if (auto copied = plantGradient.TryCopyFrom(other.plantGradient); !copied) {
        return copied;
    }

    if (auto copied = branchGradient.TryCopyFrom(other.branchGradient); !copied) {
        return copied;
    }

    rotation = other.rotation;
    startGeneration = other.startGeneration;
    generationCount = other.generationCount;
    gradientBlend = other.gradientBlend;
    branchGradientBias = other.branchGradientBias;
    alternate = other.alternate;
    randomness = other.randomness;
    randomSeed = other.randomSeed;
    return Result<void>::Success();
}

PlantRadiusSettings::PlantRadiusSettings(Allocator& allocator) noexcept : taperProfile(allocator) {
    MakeStraightCurve(taperProfile);
}

Result<void> PlantRadiusSettings::Validate(const PlantRadiusSettings& settings) noexcept {
    return SettingCheck(IsSettingWithin(settings.trunkRadius, 0.0f, 10000.0f) &&
                        IsSettingWithin(settings.radiusScale, 0.0f, 1000.0f) &&
                        IsSettingWithin(settings.taperTolerance, 1.0f, 1000.0f));
}

Result<void> PlantRadiusSettings::TryCopyFrom(const PlantRadiusSettings& other) noexcept {
    if (auto copied = taperProfile.TryCopyFrom(other.taperProfile); !copied) {
        return copied;
    }

    mode = other.mode;
    trunkRadius = other.trunkRadius;
    radiusScale = other.radiusScale;
    taperTolerance = other.taperTolerance;
    return Result<void>::Success();
}

Result<void> PlantAuxinNodeSettings::Validate(const PlantAuxinNodeSettings& settings) noexcept {
    return PlantAuxinSettings::Validate(settings.settings);
}

Result<void>
PlantBifurcationNodeSettings::Validate(const PlantBifurcationNodeSettings& settings) noexcept {
    return PlantBifurcationSettings::Validate(settings.settings);
}

Result<void>
PlantDirectionalNodeSettings::Validate(const PlantDirectionalNodeSettings& settings) noexcept {
    return PlantDirectionalSettings::Validate(settings.settings);
}

Result<void>
PlantPhototropismNodeSettings::Validate(const PlantPhototropismNodeSettings& settings) noexcept {
    return PlantPhototropismSettings::Validate(settings.settings);
}

Result<void>
PlantPhyllotaxyNodeSettings::Validate(const PlantPhyllotaxyNodeSettings& settings) noexcept {
    return PlantPhyllotaxySettings::Validate(settings.settings);
}

} // namespace rocks::plant
