// Mesh Builder 설정의 기본값, 복사, 검증이다(Docs/Design/Foliage 17.3절). 범위는 선언의 Min과 Max와
// 같다.
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <PlantGraph/Nodes/PlantMeshBuilderSettings.h>

namespace rocks::plant {

namespace {

// NaN은 어느 비교에도 들지 않으므로 함께 걸린다.
bool IsBodyValueWithin(float value, float minimum, float maximum) noexcept {
    return value >= minimum && value <= maximum;
}

bool IsBodyCountWithin(int32 value, int32 minimum, int32 maximum) noexcept {
    return value >= minimum && value <= maximum;
}

void MakeBodyCurve(TangentCurve& curve, float start, float end) noexcept {
    (void)curve.TryAddKey(0.0f, start);
    (void)curve.TryAddKey(1.0f, end);
}

Result<void> BodySettingsResult(bool isValid) noexcept {
    return isValid ? Result<void>::Success() : Result<void>::Failure(ErrorCode::InvalidArgument);
}

// allocator로 만들고 TryCopyFrom으로 복사하는 항목들을 to에 복사한다. 실패하면 to는 그대로다.
template <class Item>
Result<void> CopyBodyItems(const Array<Item>& from, Array<Item>& to) noexcept {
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

} // namespace

PlantRadiusRampSettings::PlantRadiusRampSettings(Allocator& allocator) noexcept : curve(allocator) {
    MakeBodyCurve(curve, 0.0f, 1.0f);
}

Result<void>
PlantBranchRadiusSettings::TryCopyFrom(const PlantBranchRadiusSettings& other) noexcept {
    Array<float> scales(generationScales.GetAllocator());
    if (auto copied = scales.TryAppend(other.generationScales.View()); !copied) {
        return copied;
    }

    if (auto copied = CopyBodyItems(other.generationRamps, generationRamps); !copied) {
        return copied;
    }

    generationScales = Move(scales);
    daVinciStrength = other.daVinciStrength;
    minRadius = other.minRadius;
    return Result<void>::Success();
}

Result<void>
PlantBranchRadiusSettings::Validate(const PlantBranchRadiusSettings& settings) noexcept {
    bool isValid = IsBodyValueWithin(settings.daVinciStrength, 0.0f, 1.0f) &&
                   IsBodyValueWithin(settings.minRadius, 0.0f, 1.0f);
    for (const float scale : settings.generationScales) {
        isValid = isValid && IsBodyValueWithin(scale, 0.0f, 100.0f);
    }

    return BodySettingsResult(isValid);
}

Result<void> PlantShapingEntry::Validate(const PlantShapingEntry& entry) noexcept {
    return BodySettingsResult(IsBodyCountWithin(entry.generation, 1, 100) &&
                              IsBodyValueWithin(entry.noiseStrength, 0.0f, 200.0f) &&
                              IsBodyValueWithin(entry.noiseFrequency, 0.0001f, 1.0f) &&
                              IsBodyValueWithin(entry.smoothness, 0.0f, 1.0f));
}

Result<void> PlantShapingSettings::TryCopyFrom(const PlantShapingSettings& other) noexcept {
    Array<PlantShapingEntry> copies(entries.GetAllocator());
    if (auto copied = copies.TryAppend(other.entries.View()); !copied) {
        return copied;
    }

    entries = Move(copies);
    return Result<void>::Success();
}

Result<void> PlantShapingSettings::Validate(const PlantShapingSettings& settings) noexcept {
    for (const PlantShapingEntry& entry : settings.entries) {
        if (auto valid = PlantShapingEntry::Validate(entry); !valid) {
            return valid;
        }
    }

    return Result<void>::Success();
}

PlantMeshDetailSettings::PlantMeshDetailSettings(Allocator& allocator) noexcept
    : hullCurve(allocator), trunkCurve(allocator), groundCurve(allocator), radiusCurve(allocator) {
    MakeBodyCurve(hullCurve, 1.0f, 0.0f);
    MakeBodyCurve(trunkCurve, 1.0f, 0.0f);
    MakeBodyCurve(groundCurve, 1.0f, 0.0f);
    MakeBodyCurve(radiusCurve, 1.0f, 0.0f);
}

Result<void> PlantMeshDetailSettings::TryCopyFrom(const PlantMeshDetailSettings& other) noexcept {
    if (auto copied = hullCurve.TryCopyFrom(other.hullCurve); !copied) {
        return copied;
    }

    if (auto copied = trunkCurve.TryCopyFrom(other.trunkCurve); !copied) {
        return copied;
    }

    if (auto copied = groundCurve.TryCopyFrom(other.groundCurve); !copied) {
        return copied;
    }

    if (auto copied = radiusCurve.TryCopyFrom(other.radiusCurve); !copied) {
        return copied;
    }

    skeletonResolution = other.skeletonResolution;
    pointRemoval = other.pointRemoval;
    segmentReduction = other.segmentReduction;
    minDivisions = other.minDivisions;
    maxDivisions = other.maxDivisions;
    addEndCaps = other.addEndCaps;
    reductionAccuracy = other.reductionAccuracy;
    longestSegment = other.longestSegment;
    shortestSegment = other.shortestSegment;
    retentionImpact = other.retentionImpact;
    hullRetention = other.hullRetention;
    trunkRetention = other.trunkRetention;
    groundRetention = other.groundRetention;
    radiusRetention = other.radiusRetention;
    return Result<void>::Success();
}

Result<void> PlantMeshDetailSettings::Validate(const PlantMeshDetailSettings& settings) noexcept {
    return BodySettingsResult(IsBodyCountWithin(settings.skeletonResolution, 1, 100) &&
                              IsBodyValueWithin(settings.pointRemoval, 0.0f, 0.1f) &&
                              IsBodyValueWithin(settings.segmentReduction, 0.0f, 1.0f) &&
                              IsBodyCountWithin(settings.minDivisions, 3, 1024) &&
                              IsBodyCountWithin(settings.maxDivisions, 3, 1024) &&
                              IsBodyCountWithin(settings.reductionAccuracy, 1, 15) &&
                              IsBodyValueWithin(settings.longestSegment, 0.0f, 5000.0f) &&
                              IsBodyValueWithin(settings.shortestSegment, 0.0f, 5000.0f) &&
                              IsBodyValueWithin(settings.retentionImpact, 0.0f, 5.0f) &&
                              IsBodyValueWithin(settings.hullRetention, 0.0f, 1.0f) &&
                              IsBodyValueWithin(settings.trunkRetention, 0.0f, 1.0f) &&
                              IsBodyValueWithin(settings.groundRetention, 0.0f, 1.0f) &&
                              IsBodyValueWithin(settings.radiusRetention, 0.0f, 1.0f));
}

Result<void> PlantMaterialLayer::TryCopyFrom(const PlantMaterialLayer& other) noexcept {
    if (auto copied = material.TryAssign(other.material); !copied) {
        return copied;
    }

    usesBarkSheet = other.usesBarkSheet;
    vMode = other.vMode;
    vScale = other.vScale;
    vOffset = other.vOffset;
    vOffsetRandom = other.vOffsetRandom;
    uOffset = other.uOffset;
    uOffsetRandom = other.uOffsetRandom;
    uRange = other.uRange;
    return Result<void>::Success();
}

Result<void> PlantMaterialLayer::Validate(const PlantMaterialLayer& layer) noexcept {
    const bool isValid = IsBodyValueWithin(layer.vScale, -1000.0f, 1000.0f) &&
                         IsBodyValueWithin(layer.vOffset, -1000.0f, 1000.0f) &&
                         IsBodyValueWithin(layer.vOffsetRandom, 0.0f, 1000.0f) &&
                         IsBodyValueWithin(layer.uOffset, -1000.0f, 1000.0f) &&
                         IsBodyValueWithin(layer.uOffsetRandom, 0.0f, 1000.0f) &&
                         layer.uRange.IsValid() &&
                         IsBodyValueWithin(layer.uRange.min, -1000.0f, 1000.0f) &&
                         IsBodyValueWithin(layer.uRange.max, -1000.0f, 1000.0f);
    return isValid ? layer.material.Validate() : BodySettingsResult(false);
}

PlantTrunkMaterialSettings::PlantTrunkMaterialSettings(Allocator& allocator) noexcept
    : layers(allocator) {
    (void)layers.TryPushBack(PlantMaterialLayer(allocator));
}

Result<void>
PlantTrunkMaterialSettings::TryCopyFrom(const PlantTrunkMaterialSettings& other) noexcept {
    if (auto copied = CopyBodyItems(other.layers, layers); !copied) {
        return copied;
    }

    mode = other.mode;
    spread = other.spread;
    generationOffset = other.generationOffset;
    return Result<void>::Success();
}

Result<void>
PlantTrunkMaterialSettings::Validate(const PlantTrunkMaterialSettings& settings) noexcept {
    if (!IsBodyCountWithin(settings.generationOffset, 0, 100)) {
        return BodySettingsResult(false);
    }

    for (const PlantMaterialLayer& layer : settings.layers) {
        if (auto valid = PlantMaterialLayer::Validate(layer); !valid) {
            return valid;
        }
    }

    return Result<void>::Success();
}

PlantProfileDetailSettings::PlantProfileDetailSettings(Allocator& allocator) noexcept
    : falloff(allocator) {
    MakeBodyCurve(falloff, 1.0f, 0.0f);
}

Result<void>
PlantProfileDetailSettings::TryCopyFrom(const PlantProfileDetailSettings& other) noexcept {
    if (auto copied = falloff.TryCopyFrom(other.falloff); !copied) {
        return copied;
    }

    scale = other.scale;
    isOnBranches = other.isOnBranches;
    return Result<void>::Success();
}

Result<void>
PlantProfileDetailSettings::Validate(const PlantProfileDetailSettings& settings) noexcept {
    return BodySettingsResult(IsBodyValueWithin(settings.scale, 0.0f, 10.0f));
}

Result<void>
PlantDisplacementSettings::TryCopyFrom(const PlantDisplacementSettings& other) noexcept {
    if (auto copied = texture.TryAssign(other.texture); !copied) {
        return copied;
    }

    source = other.source;
    strength = other.strength;
    midpoint = other.midpoint;
    uvScale = other.uvScale;
    lastGeneration = other.lastGeneration;
    return Result<void>::Success();
}

Result<void>
PlantDisplacementSettings::Validate(const PlantDisplacementSettings& settings) noexcept {
    const bool isValid = IsBodyValueWithin(settings.strength, -100.0f, 100.0f) &&
                         IsBodyValueWithin(settings.midpoint, -10.0f, 10.0f) &&
                         IsBodyValueWithin(settings.uvScale.x, -100.0f, 100.0f) &&
                         IsBodyValueWithin(settings.uvScale.y, -100.0f, 100.0f) &&
                         IsBodyCountWithin(settings.lastGeneration, 1, 100);
    return isValid ? settings.texture.Validate() : BodySettingsResult(false);
}

Result<void> PlantMeshBuilderSettings::TryCopyFrom(const PlantMeshBuilderSettings& other) noexcept {
    if (auto copied = details.TryCopyFrom(other.details); !copied) {
        return copied;
    }

    if (auto copied = radius.TryCopyFrom(other.radius); !copied) {
        return copied;
    }

    if (auto copied = shaping.TryCopyFrom(other.shaping); !copied) {
        return copied;
    }

    if (auto copied = profile.TryCopyFrom(other.profile); !copied) {
        return copied;
    }

    if (auto copied = displacement.TryCopyFrom(other.displacement); !copied) {
        return copied;
    }

    return materials.TryCopyFrom(other.materials);
}

Result<void> PlantMeshBuilderSettings::Validate(const PlantMeshBuilderSettings& settings) noexcept {
    if (auto valid = PlantMeshDetailSettings::Validate(settings.details); !valid) {
        return valid;
    }

    if (auto valid = PlantBranchRadiusSettings::Validate(settings.radius); !valid) {
        return valid;
    }

    if (auto valid = PlantShapingSettings::Validate(settings.shaping); !valid) {
        return valid;
    }

    if (auto valid = PlantProfileDetailSettings::Validate(settings.profile); !valid) {
        return valid;
    }

    if (auto valid = PlantDisplacementSettings::Validate(settings.displacement); !valid) {
        return valid;
    }

    return PlantTrunkMaterialSettings::Validate(settings.materials);
}

} // namespace rocks::plant
