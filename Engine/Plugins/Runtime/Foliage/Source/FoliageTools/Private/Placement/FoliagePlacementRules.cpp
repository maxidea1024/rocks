// 세계를 보지 않는 놓기 규칙(Docs/Design/Foliage 9.4절). UE의 식은 FoliageEdMode.cpp와
// InstancedFoliage.cpp에 있다.
#include <FoliageTools/Placement/FoliagePlacementRules.h>

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/NumericLimits.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Rotator.h>
#include <Foliage/FoliageAllocator.h>
#include <FoliageTools/Placement/FoliageYaw.h>

namespace rocks {

namespace {

// 밀도는 1,000 cm 정사각형의 수다.
constexpr double FoliageDensityArea = 1000.0 * 1000.0;
// 닿은 법선의 길이가 1에서 조금 벗어나도 되는 만큼이다(UE SMALL_NUMBER).
constexpr double FoliageSlopeTolerance = 1.0e-8;
// 가중치가 이보다 작으면 칠하지 않은 곳이다(UE SMALL_NUMBER).
constexpr float FoliageSmallestWeight = 1.0e-8f;

bool AcceptsFoliageChannel(const FoliageVertexColorMask& mask, uint8 value) noexcept {
    if (!mask.enabled) {
        return true;
    }

    const int32 threshold = math::RoundToInt32(mask.threshold * 255.0f);
    return mask.invert ? value <= threshold : value >= threshold;
}

Result<void> CopyFoliageLayers(const Array<SoftObjectRef<TerrainLayerInfo>>& layers,
                               Array<AssetId>& out) noexcept {
    if (auto reserved = out.TryReserve(layers.Size()); !reserved) {
        return reserved;
    }

    for (const SoftObjectRef<TerrainLayerInfo>& layer : layers) {
        if (layer.asset.IsNull()) {
            continue;
        }

        if (auto added = out.TryPushBack(layer.asset); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

} // namespace

FoliagePlacementRules::FoliagePlacementRules() noexcept
    : inclusionLayers_(FoliageAllocator()), exclusionLayers_(FoliageAllocator()) {
}

Result<FoliagePlacementRules> FoliagePlacementRules::Capture(const FoliageType& type) noexcept {
    if (auto valid = type.ValidatePlacement(); !valid) {
        return Result<FoliagePlacementRules>::Failure(valid.Error());
    }

    FoliagePlacementRules rules;
    if (auto copied = CopyFoliageLayers(type.terrainLayers, rules.inclusionLayers_); !copied) {
        return Result<FoliagePlacementRules>::Failure(copied.Error());
    }
    if (auto copied = CopyFoliageLayers(type.exclusionTerrainLayers, rules.exclusionLayers_);
        !copied) {
        return Result<FoliagePlacementRules>::Failure(copied.Error());
    }

    rules.density_ = type.density;
    rules.radius_ = type.radius;
    rules.singleInstanceRadius_ =
        type.overrideSingleInstanceRadius ? type.singleInstanceRadius : type.radius;
    rules.scaling_ = type.scaling;
    rules.scaleX_ = type.scaleX;
    rules.scaleY_ = type.scaleY;
    rules.scaleZ_ = type.scaleZ;
    rules.vertexColorMasks_ = type.vertexColorMasks;
    rules.zOffset_ = type.zOffset;
    rules.height_ = type.height;
    // 각이 클수록 법선의 z가 작다.
    rules.smallestNormalZ_ =
        math::Cos(math::DegreesToRadians(static_cast<double>(type.groundSlopeAngle.max)));
    rules.largestNormalZ_ =
        math::Cos(math::DegreesToRadians(static_cast<double>(type.groundSlopeAngle.min)));
    rules.alignMaxAngle_ = type.alignMaxAngle;
    rules.randomPitchAngle_ = type.randomPitchAngle;
    rules.minimumLayerWeight_ = type.minimumLayerWeight;
    rules.minimumExclusionLayerWeight_ = type.minimumExclusionLayerWeight;
    rules.alignToNormal_ = type.alignToNormal;
    rules.randomYaw_ = type.randomYaw;
    return Result<FoliagePlacementRules>::Success(Move(rules));
}

uint32 FoliagePlacementRules::DesiredCount(double area, double densityScale,
                                           RandomStream& random) const noexcept {
    const float chance = random.NextFloat01();
    const double count = ExpectedCount(area, densityScale);
    if (count > 1.0) {
        constexpr uint32 Most = NumericLimits<uint32>::Max();
        return count >= static_cast<double>(Most) ? Most : static_cast<uint32>(math::Round(count));
    }

    return static_cast<double>(chance) < count ? 1u : 0u;
}

double FoliagePlacementRules::ExpectedCount(double area, double densityScale) const noexcept {
    const double count = area * static_cast<double>(density_) * densityScale / FoliageDensityArea;
    return math::IsFinite(count) && area > 0.0 && densityScale > 0.0 ? count : 0.0;
}

uint32 FoliagePlacementRules::PieceCount(double area, double densityScale,
                                         RandomStream& random) const noexcept {
    const double chance = random.NextDouble01();
    const double count = ExpectedCount(area, densityScale);
    constexpr uint32 Most = NumericLimits<uint32>::Max();
    if (count >= static_cast<double>(Most)) {
        return Most;
    }

    const double whole = math::Floor(count);
    return static_cast<uint32>(whole) + (chance < count - whole ? 1u : 0u);
}

usize FoliagePlacementRules::KeptCount(double area, double densityScale) const noexcept {
    const double count = ExpectedCount(area, densityScale);
    constexpr double Most = static_cast<double>(NumericLimits<uint32>::Max());
    return static_cast<usize>(math::Round(math::Min(count, Most)));
}

float FoliagePlacementRules::Radius(bool singleInstance) const noexcept {
    return singleInstance ? singleInstanceRadius_ : radius_;
}

bool FoliagePlacementRules::AcceptsHeight(double z) const noexcept {
    return z >= static_cast<double>(height_.min) && z <= static_cast<double>(height_.max);
}

bool FoliagePlacementRules::AcceptsSlope(double normalZ) const noexcept {
    return normalZ + FoliageSlopeTolerance >= smallestNormalZ_ &&
           normalZ - FoliageSlopeTolerance <= largestNormalZ_;
}

bool FoliagePlacementRules::UsesVertexColor() const noexcept {
    return vertexColorMasks_.red.enabled || vertexColorMasks_.green.enabled ||
           vertexColorMasks_.blue.enabled || vertexColorMasks_.alpha.enabled;
}

bool FoliagePlacementRules::AcceptsVertexColor(Color color) const noexcept {
    return AcceptsFoliageChannel(vertexColorMasks_.red, color.r) &&
           AcceptsFoliageChannel(vertexColorMasks_.green, color.g) &&
           AcceptsFoliageChannel(vertexColorMasks_.blue, color.b) &&
           AcceptsFoliageChannel(vertexColorMasks_.alpha, color.a);
}

Span<const AssetId> FoliagePlacementRules::InclusionLayers() const noexcept {
    return inclusionLayers_.View();
}

Span<const AssetId> FoliagePlacementRules::ExclusionLayers() const noexcept {
    return exclusionLayers_.View();
}

bool FoliagePlacementRules::AcceptsInclusionWeight(float weight,
                                                   RandomStream& random) const noexcept {
    const float needed =
        math::Max(math::Max(FoliageSmallestWeight, minimumLayerWeight_), random.NextFloat01());
    return weight >= needed;
}

bool FoliagePlacementRules::AcceptsExclusionWeight(float weight) const noexcept {
    return weight < math::Max(FoliageSmallestWeight, minimumExclusionLayerWeight_);
}

usize FoliagePlacementRules::WeightBucket(float weight) noexcept {
    // NaN은 첫 묶음이다.
    const float inside = weight > 0.0f ? math::Min(weight, 1.0f) : 0.0f;
    return static_cast<usize>(
        math::RoundToInt32(inside * static_cast<float>(WeightBucketCount - 1)));
}

usize FoliagePlacementRules::BucketQuota(usize bucket, usize candidates, usize existing,
                                         float pressure) noexcept {
    if (existing >= candidates || !(pressure > 0.0f)) {
        return 0;
    }

    const double opacity = static_cast<double>(math::Min(bucket + 1, WeightBucketCount)) /
                           static_cast<double>(WeightBucketCount) *
                           static_cast<double>(math::Min(pressure, 1.0f));
    const double quota = math::Round(opacity * static_cast<double>(candidates - existing));
    return math::Min(static_cast<usize>(quota), candidates);
}

Vector3<float> FoliagePlacementRules::RandomScale(RandomStream& random) const noexcept {
    // 묶는 방식을 바꿔도 뒤의 난수가 밀리지 않게 늘 셋을 뽑는다.
    const float first = random.NextFloat01();
    const float second = random.NextFloat01();
    const float third = random.NextFloat01();
    switch (scaling_) {
    case FoliageScaling::Free:
        return Vector3<float>(scaleX_.Interpolate(first), scaleY_.Interpolate(second),
                              scaleZ_.Interpolate(third));
    case FoliageScaling::LockXY:
        return Vector3<float>(scaleX_.Interpolate(first), scaleY_.Interpolate(first),
                              scaleZ_.Interpolate(third));
    case FoliageScaling::LockXZ:
        return Vector3<float>(scaleX_.Interpolate(first), scaleY_.Interpolate(second),
                              scaleZ_.Interpolate(first));
    case FoliageScaling::LockYZ:
        return Vector3<float>(scaleX_.Interpolate(first), scaleY_.Interpolate(second),
                              scaleZ_.Interpolate(second));
    case FoliageScaling::Uniform:
        break;
    }

    const float uniform = scaleX_.Interpolate(first);
    return Vector3<float>(uniform, uniform, uniform);
}

float FoliagePlacementRules::RandomZOffset(RandomStream& random) const noexcept {
    return zOffset_.Interpolate(random.NextFloat01());
}

Quaternion<float> FoliagePlacementRules::RandomRotation(RandomStream& random) const noexcept {
    const float pitch = random.NextFloat01() * randomPitchAngle_;
    const float yaw = random.NextFloat01() * 360.0f;
    return Rotator<float>(pitch, randomYaw_ ? yaw : 0.0f, 0.0f).ToQuaternion();
}

Quaternion<float> FoliagePlacementRules::RandomizeYaw(const Quaternion<float>& before,
                                                      RandomStream& random) const noexcept {
    const float yaw = random.NextFloat01() * 360.0f;
    return WithFoliageYaw(before, randomYaw_ ? yaw : 0.0f);
}

Quaternion<float> FoliagePlacementRules::RandomizePitch(const Quaternion<float>& before,
                                                        RandomStream& random) const noexcept {
    return WithFoliagePitch(before, random.NextFloat01() * randomPitchAngle_);
}

Quaternion<float> FoliagePlacementRules::AlignedRotation(const Quaternion<float>& before,
                                                         const Vec3d& normal) const noexcept {
    Rotator<double> align = Rotator<double>::FromDirection(normal);
    // 메시는 X가 아니라 위쪽 축을 따라 만들어져 있다.
    align.pitch = Rotator<double>::NormalizeAxis(align.pitch - 90.0);
    if (alignMaxAngle_ > 0.0f) {
        const double limit = static_cast<double>(alignMaxAngle_);
        align.pitch = math::Clamp(align.pitch, -limit, limit);
    }

    auto aligned = (align.ToQuaternion() * Quaternion<double>(before)).TryNormalize();
    return aligned ? Quaternion<float>(aligned.Value()) : before;
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
