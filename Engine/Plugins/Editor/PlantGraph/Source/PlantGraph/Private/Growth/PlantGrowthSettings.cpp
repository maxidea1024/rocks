// 성장 설정의 기본 곡선, 복사, 검증이다(Docs/Design/Foliage 16.7절). 범위는 선언의 Min과 Max와
// 같다.
#include <PlantGraph/Growth/PlantGrowerSettings.h>

namespace rocks::plant {

namespace {

// NaN은 어느 비교에도 들지 않으므로 함께 걸린다.
bool IsGrowthValueWithin(float value, float minimum, float maximum) noexcept {
    return value >= minimum && value <= maximum;
}

bool IsGrowthCountWithin(int32 value, int32 minimum, int32 maximum) noexcept {
    return value >= minimum && value <= maximum;
}

void MakeGrowthCurve(TangentCurve& curve, float start, float end) noexcept {
    (void)curve.TryAddKey(0.0f, start);
    (void)curve.TryAddKey(1.0f, end);
}

} // namespace

Result<void> PlantPhyllotaxySettings::Validate(const PlantPhyllotaxySettings& settings) noexcept {
    const bool isValid = IsGrowthValueWithin(settings.axilAngle, -90.0f, 90.0f) &&
                         IsGrowthCountWithin(settings.minBuds, 1, 64) &&
                         IsGrowthCountWithin(settings.maxBuds, settings.minBuds, 64) &&
                         IsGrowthValueWithin(settings.additionalAngle, -360.0f, 360.0f) &&
                         IsGrowthValueWithin(settings.offset, -360.0f, 360.0f) &&
                         IsGrowthValueWithin(settings.flatten, 0.0f, 1.0f) &&
                         IsGrowthValueWithin(settings.stagger, 0.0f, 1.0f);
    return isValid ? Result<void>::Success() : Result<void>::Failure(ErrorCode::InvalidArgument);
}

Result<void> PlantBifurcationSettings::Validate(const PlantBifurcationSettings& settings) noexcept {
    const bool isValid = IsGrowthValueWithin(settings.splitAngle, -90.0f, 90.0f) &&
                         IsGrowthValueWithin(settings.splitBias, -0.5f, 0.5f) &&
                         IsGrowthCountWithin(settings.minSplits, 2, 64) &&
                         IsGrowthCountWithin(settings.maxSplits, settings.minSplits, 64) &&
                         IsGrowthValueWithin(settings.splitChance, 0.0f, 1.0f) &&
                         IsGrowthValueWithin(settings.cytokininBuildup, 0.0f, 1.0f) &&
                         IsGrowthValueWithin(settings.cytokininRandomness, 0.0f, 1.0f);
    return isValid ? Result<void>::Success() : Result<void>::Failure(ErrorCode::InvalidArgument);
}

Result<void> PlantAuxinSettings::Validate(const PlantAuxinSettings& settings) noexcept {
    const bool isValid = IsGrowthValueWithin(settings.falloff, 0.0f, 1.0f) &&
                         IsGrowthValueWithin(settings.apicalDominance, 0.0f, 1.0f) &&
                         IsGrowthValueWithin(settings.radicalAuxin, 0.0f, 1.0f);
    return isValid ? Result<void>::Success() : Result<void>::Failure(ErrorCode::InvalidArgument);
}

Result<void>
PlantPhototropismSettings::Validate(const PlantPhototropismSettings& settings) noexcept {
    const bool isValid = IsGrowthValueWithin(settings.apical, 0.0f, 1.0f) &&
                         IsGrowthValueWithin(settings.apicalBias, 0.0f, 1.0f) &&
                         IsGrowthValueWithin(settings.axillary, 0.0f, 1.0f) &&
                         IsGrowthValueWithin(settings.axillaryBias, 0.0f, 1.0f) &&
                         IsGrowthValueWithin(settings.lightRequirement, 0.0f, 1.0f);
    return isValid ? Result<void>::Success() : Result<void>::Failure(ErrorCode::InvalidArgument);
}

Result<void> PlantDirectionalSettings::Validate(const PlantDirectionalSettings& settings) noexcept {
    const bool isValid = IsGrowthValueWithin(settings.apicalRandomAngle, 0.0f, 180.0f) &&
                         IsGrowthValueWithin(settings.axillaryRandomAngle, 0.0f, 180.0f) &&
                         IsGrowthValueWithin(settings.splitRandomAngle, 0.0f, 180.0f);
    return isValid ? Result<void>::Success() : Result<void>::Failure(ErrorCode::InvalidArgument);
}

Result<void>
PlantGrowthGravitySettings::Validate(const PlantGrowthGravitySettings& settings) noexcept {
    const bool isValid = IsGrowthValueWithin(settings.force, 0.0f, 1000.0f) &&
                         IsGrowthValueWithin(settings.cellWeight, 0.0f, 1000.0f) &&
                         IsGrowthValueWithin(settings.foliageWeight, 0.0f, 1000.0f) &&
                         IsGrowthValueWithin(settings.breakThreshold, 0.0f, 1.0f) &&
                         IsGrowthValueWithin(settings.minUpwardness, 0.0f, 1.0f) &&
                         IsGrowthValueWithin(settings.trunkReinforcement, 0.0f, 1.0f) &&
                         IsGrowthValueWithin(settings.inputReinforcement, 0.0f, 1.0f) &&
                         IsGrowthValueWithin(settings.youngStiffness, 1.0f, 1000000.0f) &&
                         IsGrowthValueWithin(settings.matureStiffness, 1.0f, 1000000.0f) &&
                         IsGrowthValueWithin(settings.stiffeningYears, 1.0f, 1000.0f);
    return isValid ? Result<void>::Success() : Result<void>::Failure(ErrorCode::InvalidArgument);
}

Result<void> PlantFoliageSettings::Validate(const PlantFoliageSettings& settings) noexcept {
    const bool isValid = IsGrowthValueWithin(settings.startScale, 0.0f, 100.0f) &&
                         IsGrowthValueWithin(settings.endScale, 0.0f, 100.0f) &&
                         IsGrowthValueWithin(settings.developmentTime, 0.0f, 1.0f) &&
                         IsGrowthCountWithin(settings.density, 0, 10) &&
                         IsGrowthValueWithin(settings.ethyleneBuildup, 0.0f, 1.0f) &&
                         IsGrowthValueWithin(settings.ethyleneThreshold, 0.0f, 1.0f) &&
                         IsGrowthValueWithin(settings.abscisicAcid, 0.0f, 1.0f) &&
                         IsGrowthValueWithin(settings.auxinRetention, 0.0f, 1.0f);
    return isValid ? Result<void>::Success() : Result<void>::Failure(ErrorCode::InvalidArgument);
}

Result<void>
PlantAgeSenescenceSettings::Validate(const PlantAgeSenescenceSettings& settings) noexcept {
    const bool isValid = IsGrowthCountWithin(settings.age, 1, 1000) &&
                         IsGrowthValueWithin(settings.degradation, 0.0f, 100.0f) &&
                         IsGrowthCountWithin(settings.minYears, 0, 1000) &&
                         IsGrowthCountWithin(settings.maxYears, settings.minYears, 1000) &&
                         IsGrowthValueWithin(settings.retention, 0.0f, 1.0f);
    return isValid ? Result<void>::Success() : Result<void>::Failure(ErrorCode::InvalidArgument);
}

Result<void>
PlantLightSenescenceSettings::Validate(const PlantLightSenescenceSettings& settings) noexcept {
    const bool isValid = IsGrowthValueWithin(settings.threshold, 0.0f, 1.0f) &&
                         IsGrowthCountWithin(settings.minYears, 0, 1000) &&
                         IsGrowthCountWithin(settings.maxYears, settings.minYears, 1000) &&
                         IsGrowthValueWithin(settings.retention, 0.0f, 1.0f);
    return isValid ? Result<void>::Success() : Result<void>::Failure(ErrorCode::InvalidArgument);
}

Result<void> PlantGrowthSettings::Validate(const PlantGrowthSettings& settings) noexcept {
    const bool isValid = IsGrowthCountWithin(settings.maxGeneration, 1, 100) &&
                         IsGrowthValueWithin(settings.yearlyRadius, 0.001f, 100.0f) &&
                         IsGrowthValueWithin(settings.plantLength, 0.1f, 1000000.0f) &&
                         IsGrowthValueWithin(settings.branchLength, 0.0f, 1000000.0f) &&
                         IsGrowthValueWithin(settings.segmentLength, 0.0f, 100000.0f) &&
                         IsGrowthValueWithin(settings.branchScale, 0.001f, 100.0f) &&
                         IsGrowthValueWithin(settings.lengthLightImpact, -1.0f, 1.0f) &&
                         IsGrowthValueWithin(settings.lengthRandomness, 0.0f, 1.0f) &&
                         IsGrowthValueWithin(settings.lengthBias, 0.0f, 1.0f) &&
                         IsGrowthValueWithin(settings.seedRadiusEffect, 0.0f, 1.0f) &&
                         IsGrowthValueWithin(settings.whorlRadiusImpact, 0.0f, 1.0f) &&
                         IsGrowthValueWithin(settings.corymb, 0.0f, 1.0f) &&
                         IsGrowthValueWithin(settings.apicalTrunkGrowth, 0.0f, 100.0f) &&
                         IsGrowthValueWithin(settings.apicalBranchGrowth, 0.0f, 100.0f) &&
                         IsGrowthValueWithin(settings.axillaryTrunkGrowth, 0.0f, 100.0f) &&
                         IsGrowthValueWithin(settings.axillaryBranchGrowth, 0.0f, 100.0f);
    return isValid ? Result<void>::Success() : Result<void>::Failure(ErrorCode::InvalidArgument);
}

Result<void> PlantGrowerSettings::Validate(const PlantGrowerSettings& settings) noexcept {
    const bool isValid = IsGrowthCountWithin(settings.growthCycles, 1, 200) &&
                         PlantGrowthSettings::Validate(settings.growth) &&
                         PlantPhyllotaxySettings::Validate(settings.trunkPhyllotaxy) &&
                         PlantPhyllotaxySettings::Validate(settings.branchPhyllotaxy) &&
                         PlantPhyllotaxySettings::Validate(settings.leafPhyllotaxy) &&
                         PlantBifurcationSettings::Validate(settings.trunkBifurcation) &&
                         PlantBifurcationSettings::Validate(settings.branchBifurcation) &&
                         PlantAuxinSettings::Validate(settings.trunkAuxin) &&
                         PlantAuxinSettings::Validate(settings.branchAuxin) &&
                         PlantPhototropismSettings::Validate(settings.trunkPhototropism) &&
                         PlantPhototropismSettings::Validate(settings.branchPhototropism) &&
                         PlantDirectionalSettings::Validate(settings.trunkDirectional) &&
                         PlantDirectionalSettings::Validate(settings.branchDirectional) &&
                         PlantGrowthGravitySettings::Validate(settings.gravity) &&
                         PlantFoliageSettings::Validate(settings.foliage) &&
                         PlantAgeSenescenceSettings::Validate(settings.ageSenescence) &&
                         PlantLightSenescenceSettings::Validate(settings.lightSenescence);
    return isValid ? Result<void>::Success() : Result<void>::Failure(ErrorCode::InvalidArgument);
}

PlantGrowthSettings::PlantGrowthSettings(Allocator& allocator) noexcept
    : apicalGradient(allocator), apicalBranchGradient(allocator), axillaryGradient(allocator),
      axillaryBranchGradient(allocator) {
    MakeGrowthCurve(apicalGradient, 1.0f, 0.0f);
    MakeGrowthCurve(apicalBranchGradient, 1.0f, 0.0f);
    MakeGrowthCurve(axillaryGradient, 0.0f, 1.0f);
    MakeGrowthCurve(axillaryBranchGradient, 0.0f, 1.0f);
}

Result<void> PlantGrowthSettings::TryCopyFrom(const PlantGrowthSettings& other) noexcept {
    if (auto copied = apicalGradient.TryCopyFrom(other.apicalGradient); !copied) {
        return copied;
    }

    if (auto copied = apicalBranchGradient.TryCopyFrom(other.apicalBranchGradient); !copied) {
        return copied;
    }

    if (auto copied = axillaryGradient.TryCopyFrom(other.axillaryGradient); !copied) {
        return copied;
    }

    if (auto copied = axillaryBranchGradient.TryCopyFrom(other.axillaryBranchGradient); !copied) {
        return copied;
    }

    maxGeneration = other.maxGeneration;
    yearlyRadius = other.yearlyRadius;
    plantLength = other.plantLength;
    branchLength = other.branchLength;
    segmentLength = other.segmentLength;
    branchScale = other.branchScale;
    lengthLightImpact = other.lengthLightImpact;
    lengthRandomness = other.lengthRandomness;
    lengthBias = other.lengthBias;
    seedRadiusEffect = other.seedRadiusEffect;
    whorlRadiusImpact = other.whorlRadiusImpact;
    corymb = other.corymb;
    apicalTrunkGrowth = other.apicalTrunkGrowth;
    apicalBranchGrowth = other.apicalBranchGrowth;
    apicalBasis = other.apicalBasis;
    useApicalBranchGradient = other.useApicalBranchGradient;
    apicalBranchBasis = other.apicalBranchBasis;
    isAxillaryRetried = other.isAxillaryRetried;
    axillaryTrunkGrowth = other.axillaryTrunkGrowth;
    axillaryBranchGrowth = other.axillaryBranchGrowth;
    axillaryBasis = other.axillaryBasis;
    useAxillaryBranchGradient = other.useAxillaryBranchGradient;
    axillaryBranchBasis = other.axillaryBranchBasis;
    return Result<void>::Success();
}

Result<void> PlantGrowerSettings::TryCopyFrom(const PlantGrowerSettings& other) noexcept {
    if (auto copied = growth.TryCopyFrom(other.growth); !copied) {
        return copied;
    }

    growthCycles = other.growthCycles;
    randomSeed = other.randomSeed;
    trunkPhyllotaxy = other.trunkPhyllotaxy;
    isBranchPhyllotaxySame = other.isBranchPhyllotaxySame;
    branchPhyllotaxy = other.branchPhyllotaxy;
    isLeafPhyllotaxySame = other.isLeafPhyllotaxySame;
    leafPhyllotaxy = other.leafPhyllotaxy;
    trunkBifurcation = other.trunkBifurcation;
    branchBifurcation = other.branchBifurcation;
    trunkAuxin = other.trunkAuxin;
    isBranchAuxinSame = other.isBranchAuxinSame;
    branchAuxin = other.branchAuxin;
    trunkPhototropism = other.trunkPhototropism;
    isBranchPhototropismSame = other.isBranchPhototropismSame;
    branchPhototropism = other.branchPhototropism;
    trunkDirectional = other.trunkDirectional;
    isBranchDirectionalSame = other.isBranchDirectionalSame;
    branchDirectional = other.branchDirectional;
    gravity = other.gravity;
    foliage = other.foliage;
    isSenescent = other.isSenescent;
    ageSenescence = other.ageSenescence;
    lightSenescence = other.lightSenescence;
    return Result<void>::Success();
}

} // namespace rocks::plant
