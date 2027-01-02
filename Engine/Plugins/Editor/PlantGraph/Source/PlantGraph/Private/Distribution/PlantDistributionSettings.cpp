// 가지에 놓는 설정의 기본값, 복사, 검증이다(Docs/Design/Foliage 17.12절). 범위는 선언의 Min과 Max와
// 같다.
#include <Core/Move.h>
#include <PlantGraph/Nodes/PlantFoliageDistributorSettings.h>
#include <PlantGraph/Nodes/PlantFoliagePaletteSettings.h>
#include <PlantGraph/Nodes/PlantGraftDistributorSettings.h>
#include <PlantGraph/Nodes/PlantGraftPaletteSettings.h>

namespace rocks::plant {

namespace {

// NaN은 어느 비교에도 들지 않으므로 함께 걸린다.
bool IsPlacingValueWithin(float value, float minimum, float maximum) noexcept {
    return value >= minimum && value <= maximum;
}

bool IsPlacingCountWithin(int32 value, int32 minimum, int32 maximum) noexcept {
    return value >= minimum && value <= maximum;
}

bool IsPlacingRangeWithin(Interval<float> range, float minimum, float maximum) noexcept {
    return range.min >= minimum && range.min <= range.max && range.max <= maximum;
}

void MakePlacingCurve(TangentCurve& curve, float start, float end) noexcept {
    (void)curve.TryAddKey(0.0f, start);
    (void)curve.TryAddKey(1.0f, end);
}

Result<void> PlacingSettingsResult(bool isValid) noexcept {
    return isValid ? Result<void>::Success() : Result<void>::Failure(ErrorCode::InvalidArgument);
}

// allocator로 만들고 TryCopyFrom으로 복사하는 항목들을 to에 복사한다. 실패하면 to는 그대로다.
template <class Item>
Result<void> CopyPlacingItems(const Array<Item>& from, Array<Item>& to) noexcept {
    Allocator& allocator = to.GetAllocator();
    Array<Item> copies(allocator);
    for (const Item& item : from) {
        Item copy(allocator);
        if (auto copied = copy.TryCopyFrom(item); !copied) {
            return copied;
        }

        if (auto added = copies.TryPushBack(Move(copy)); !added) {
            return added;
        }
    }

    to = Move(copies);
    return Result<void>::Success();
}

template <class Item>
Result<void> ValidatePlacingItems(const Array<Item>& items) noexcept {
    for (const Item& item : items) {
        if (auto valid = Item::Validate(item); !valid) {
            return valid;
        }
    }

    return Result<void>::Success();
}

} // namespace

Result<void> PlantArrangementSettings::Validate(const PlantArrangementSettings& settings) noexcept {
    return PlacingSettingsResult(IsPlacingCountWithin(settings.minBuds, 1, 10) &&
                                 IsPlacingCountWithin(settings.maxBuds, 1, 10) &&
                                 IsPlacingValueWithin(settings.additionalAngle, -360.0f, 360.0f) &&
                                 IsPlacingValueWithin(settings.offset, -360.0f, 360.0f));
}

PlantParametricSettings::PlantParametricSettings(Allocator& allocator) noexcept
    : spacingCurve(allocator), axilAngleCurve(allocator), scaleCurve(allocator) {
    MakePlacingCurve(spacingCurve, 0.0f, 1.0f);
    MakePlacingCurve(axilAngleCurve, 0.0f, 1.0f);
    MakePlacingCurve(scaleCurve, 1.0f, 0.1f);
}

Result<void> PlantParametricSettings::TryCopyFrom(const PlantParametricSettings& other) noexcept {
    if (auto copied = spacingCurve.TryCopyFrom(other.spacingCurve); !copied) {
        return copied;
    }

    if (auto copied = axilAngleCurve.TryCopyFrom(other.axilAngleCurve); !copied) {
        return copied;
    }

    if (auto copied = scaleCurve.TryCopyFrom(other.scaleCurve); !copied) {
        return copied;
    }

    density = other.density;
    spacingBasis = other.spacingBasis;
    range = other.range;
    firstGeneration = other.firstGeneration;
    lastGeneration = other.lastGeneration;
    arrangement = other.arrangement;
    axilAngle = other.axilAngle;
    axilAngleRandom = other.axilAngleRandom;
    axilAngleBasis = other.axilAngleBasis;
    scale = other.scale;
    scaleRandom = other.scaleRandom;
    scaleBasis = other.scaleBasis;
    branchScaleImpact = other.branchScaleImpact;
    return Result<void>::Success();
}

Result<void> PlantParametricSettings::Validate(const PlantParametricSettings& settings) noexcept {
    const bool isValid = IsPlacingCountWithin(settings.density, 0, 10000) &&
                         IsPlacingRangeWithin(settings.range, 0.0f, 1.0f) &&
                         IsPlacingCountWithin(settings.firstGeneration, 1, 100) &&
                         IsPlacingCountWithin(settings.lastGeneration, 1, 100) &&
                         IsPlacingValueWithin(settings.axilAngle, -90.0f, 90.0f) &&
                         IsPlacingRangeWithin(settings.axilAngleRandom, -45.0f, 45.0f) &&
                         IsPlacingValueWithin(settings.scale, 0.0f, 10.0f) &&
                         IsPlacingRangeWithin(settings.scaleRandom, 0.0f, 2.0f) &&
                         IsPlacingValueWithin(settings.branchScaleImpact, 0.0f, 1.0f);
    return isValid ? PlantArrangementSettings::Validate(settings.arrangement)
                   : PlacingSettingsResult(false);
}

PlantHormoneSettings::PlantHormoneSettings(Allocator& allocator) noexcept
    : spacingCurve(allocator), axilAngleCurve(allocator), scaleCurve(allocator) {
    arrangement.type = PlantPhyllotaxyType::Alternate;
    MakePlacingCurve(spacingCurve, 0.0f, 1.0f);
    MakePlacingCurve(axilAngleCurve, 0.0f, 1.0f);
    MakePlacingCurve(scaleCurve, 0.0f, 1.0f);
}

Result<void> PlantHormoneSettings::TryCopyFrom(const PlantHormoneSettings& other) noexcept {
    if (auto copied = spacingCurve.TryCopyFrom(other.spacingCurve); !copied) {
        return copied;
    }

    if (auto copied = axilAngleCurve.TryCopyFrom(other.axilAngleCurve); !copied) {
        return copied;
    }

    if (auto copied = scaleCurve.TryCopyFrom(other.scaleCurve); !copied) {
        return copied;
    }

    ethyleneThreshold = other.ethyleneThreshold;
    spacing = other.spacing;
    spacingCurveEffect = other.spacingCurveEffect;
    maxPerBranch = other.maxPerBranch;
    arrangement = other.arrangement;
    isAxilAngleSet = other.isAxilAngleSet;
    axilAngle = other.axilAngle;
    axilAngleCurveMax = other.axilAngleCurveMax;
    axilAngleCurveEffect = other.axilAngleCurveEffect;
    scale = other.scale;
    scaleLimits = other.scaleLimits;
    scaleRandom = other.scaleRandom;
    branchScaleImpact = other.branchScaleImpact;
    return Result<void>::Success();
}

Result<void> PlantHormoneSettings::Validate(const PlantHormoneSettings& settings) noexcept {
    const bool isValid = IsPlacingValueWithin(settings.ethyleneThreshold, 0.0f, 1.0f) &&
                         IsPlacingValueWithin(settings.spacing, 0.1f, 10000.0f) &&
                         IsPlacingValueWithin(settings.spacingCurveEffect, 0.0f, 1.0f) &&
                         IsPlacingCountWithin(settings.maxPerBranch, -1, 1000) &&
                         IsPlacingValueWithin(settings.axilAngle, -90.0f, 90.0f) &&
                         IsPlacingValueWithin(settings.axilAngleCurveMax, 0.0f, 90.0f) &&
                         IsPlacingValueWithin(settings.axilAngleCurveEffect, 0.0f, 1.0f) &&
                         IsPlacingValueWithin(settings.scale, 0.0f, 100.0f) &&
                         IsPlacingRangeWithin(settings.scaleLimits, 0.0f, 100.0f) &&
                         IsPlacingRangeWithin(settings.scaleRandom, 0.0f, 100.0f) &&
                         IsPlacingValueWithin(settings.branchScaleImpact, 0.0f, 1.0f);
    return isValid ? PlantArrangementSettings::Validate(settings.arrangement)
                   : PlacingSettingsResult(false);
}

Result<void> PlantOrientationTarget::Validate(const PlantOrientationTarget& settings) noexcept {
    return PlacingSettingsResult(settings.axis.IsFinite() &&
                                 IsPlacingValueWithin(settings.strength, 0.0f, 1.0f));
}

PlantOrientationEntry::PlantOrientationEntry(Allocator& allocator) noexcept
    : blendCurve(allocator) {
    MakePlacingCurve(blendCurve, 0.0f, 1.0f);
}

Result<void> PlantOrientationEntry::TryCopyFrom(const PlantOrientationEntry& other) noexcept {
    if (auto copied = blendCurve.TryCopyFrom(other.blendCurve); !copied) {
        return copied;
    }

    affectsTip = other.affectsTip;
    isDual = other.isDual;
    start = other.start;
    target = other.target;
    blendBasis = other.blendBasis;
    return Result<void>::Success();
}

Result<void> PlantOrientationEntry::Validate(const PlantOrientationEntry& settings) noexcept {
    if (auto valid = PlantOrientationTarget::Validate(settings.start); !valid) {
        return valid;
    }

    return PlantOrientationTarget::Validate(settings.target);
}

Result<void> PlantTurnEntry::Validate(const PlantTurnEntry& settings) noexcept {
    return PlacingSettingsResult(IsPlacingRangeWithin(settings.angle, -180.0f, 180.0f));
}

Result<void> PlantOrientationSettings::TryCopyFrom(const PlantOrientationSettings& other) noexcept {
    Array<PlantTurnEntry> copies(turns.GetAllocator());
    if (auto copied = copies.TryAppend(other.turns.View()); !copied) {
        return copied;
    }

    if (auto copied = CopyPlacingItems(other.aims, aims); !copied) {
        return copied;
    }

    if (auto copied = CopyPlacingItems(other.faces, faces); !copied) {
        return copied;
    }

    turns = Move(copies);
    isTipAimAligned = other.isTipAimAligned;
    isTipFaceAligned = other.isTipFaceAligned;
    return Result<void>::Success();
}

Result<void> PlantOrientationSettings::Validate(const PlantOrientationSettings& settings) noexcept {
    if (auto valid = ValidatePlacingItems(settings.aims); !valid) {
        return valid;
    }

    if (auto valid = ValidatePlacingItems(settings.faces); !valid) {
        return valid;
    }

    return ValidatePlacingItems(settings.turns);
}

Result<void> PlantConditionValues::Validate(const PlantConditionValues& settings) noexcept {
    return PlacingSettingsResult(IsPlacingValueWithin(settings.light, 0.0f, 1.0f) &&
                                 IsPlacingValueWithin(settings.radius, 0.0f, 1.0f) &&
                                 IsPlacingValueWithin(settings.upwardness, 0.0f, 1.0f) &&
                                 IsPlacingValueWithin(settings.health, 0.0f, 1.0f) &&
                                 IsPlacingValueWithin(settings.height, 0.0f, 1.0f) &&
                                 IsPlacingValueWithin(settings.generation, 0.0f, 1.0f));
}

Result<void> PlantConditionInfluence::Validate(const PlantConditionInfluence& settings) noexcept {
    return PlacingSettingsResult(IsPlacingValueWithin(settings.weight, 0.0f, 1.0f) &&
                                 IsPlacingValueWithin(settings.offset, -1.0f, 1.0f));
}

Result<void> PlantConditionSettings::Validate(const PlantConditionSettings& settings) noexcept {
    const PlantConditionInfluence* const influences[] = {
        &settings.light,  &settings.radius, &settings.upwardness, &settings.tip,
        &settings.health, &settings.height, &settings.generation};
    for (const PlantConditionInfluence* const influence : influences) {
        if (auto valid = PlantConditionInfluence::Validate(*influence); !valid) {
            return valid;
        }
    }

    return PlacingSettingsResult(IsPlacingValueWithin(settings.cutoff, 0.0f, 1.0f) &&
                                 IsPlacingCountWithin(settings.minCandidates, 1, 100));
}

Result<void>
PlantDistributionSettings::TryCopyFrom(const PlantDistributionSettings& other) noexcept {
    if (auto copied = hormone.TryCopyFrom(other.hormone); !copied) {
        return copied;
    }

    if (auto copied = parametric.TryCopyFrom(other.parametric); !copied) {
        return copied;
    }

    if (auto copied = orientation.TryCopyFrom(other.orientation); !copied) {
        return copied;
    }

    mode = other.mode;
    randomSeed = other.randomSeed;
    conditions = other.conditions;
    return Result<void>::Success();
}

Result<void>
PlantDistributionSettings::Validate(const PlantDistributionSettings& settings) noexcept {
    if (auto valid = PlantHormoneSettings::Validate(settings.hormone); !valid) {
        return valid;
    }

    if (auto valid = PlantParametricSettings::Validate(settings.parametric); !valid) {
        return valid;
    }

    if (auto valid = PlantOrientationSettings::Validate(settings.orientation); !valid) {
        return valid;
    }

    return PlantConditionSettings::Validate(settings.conditions);
}

Result<void> PlantPaletteEntry::TryCopyFrom(const PlantPaletteEntry& other) noexcept {
    if (auto copied = mesh.TryAssign(other.mesh); !copied) {
        return copied;
    }

    isMask = other.isMask;
    conditions = other.conditions;
    return Result<void>::Success();
}

Result<void> PlantPaletteEntry::Validate(const PlantPaletteEntry& settings) noexcept {
    if (auto valid = settings.mesh.Validate(); !valid) {
        return valid;
    }

    return PlantConditionValues::Validate(settings.conditions);
}

Result<void>
PlantFoliagePaletteSettings::TryCopyFrom(const PlantFoliagePaletteSettings& other) noexcept {
    return CopyPlacingItems(other.entries, entries);
}

Result<void>
PlantFoliagePaletteSettings::Validate(const PlantFoliagePaletteSettings& settings) noexcept {
    return ValidatePlacingItems(settings.entries);
}

Result<void> PlantFoliageDistributorSettings::TryCopyFrom(
    const PlantFoliageDistributorSettings& other) noexcept {
    if (auto copied = distribution.TryCopyFrom(other.distribution); !copied) {
        return copied;
    }

    maskDistance = other.maskDistance;
    trunkOffset = other.trunkOffset;
    return Result<void>::Success();
}

Result<void> PlantFoliageDistributorSettings::Validate(
    const PlantFoliageDistributorSettings& settings) noexcept {
    const bool isValid = IsPlacingValueWithin(settings.maskDistance, 0.0f, 10000.0f) &&
                         IsPlacingValueWithin(settings.trunkOffset, 0.0f, 10.0f);
    return isValid ? PlantDistributionSettings::Validate(settings.distribution)
                   : PlacingSettingsResult(false);
}

Result<void> PlantGraftEntry::Validate(const PlantGraftEntry& settings) noexcept {
    return PlantConditionValues::Validate(settings.conditions);
}

PlantGraftPaletteSettings::PlantGraftPaletteSettings(Allocator& allocator) noexcept
    : entries(allocator) {
    (void)entries.TryPushBack(PlantGraftEntry());
}

Result<void>
PlantGraftPaletteSettings::TryCopyFrom(const PlantGraftPaletteSettings& other) noexcept {
    Array<PlantGraftEntry> copies(entries.GetAllocator());
    if (auto added = copies.TryAppend(other.entries.View()); !added) {
        return added;
    }

    entries = Move(copies);
    return Result<void>::Success();
}

Result<void>
PlantGraftPaletteSettings::Validate(const PlantGraftPaletteSettings& settings) noexcept {
    return settings.entries.Size() <= MaxEntries ? ValidatePlacingItems(settings.entries)
                                                 : PlacingSettingsResult(false);
}

Result<void>
PlantGraftDistributorSettings::TryCopyFrom(const PlantGraftDistributorSettings& other) noexcept {
    if (auto copied = distribution.TryCopyFrom(other.distribution); !copied) {
        return copied;
    }

    radiusMatch = other.radiusMatch;
    isLightEstimated = other.isLightEstimated;
    return Result<void>::Success();
}

Result<void>
PlantGraftDistributorSettings::Validate(const PlantGraftDistributorSettings& settings) noexcept {
    return IsPlacingValueWithin(settings.radiusMatch, 0.0f, 1.0f)
               ? PlantDistributionSettings::Validate(settings.distribution)
               : PlacingSettingsResult(false);
}

} // namespace rocks::plant
