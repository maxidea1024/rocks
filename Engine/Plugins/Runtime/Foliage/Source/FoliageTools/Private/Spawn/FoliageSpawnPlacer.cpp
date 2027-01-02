// 모의한 숲을 땅에 내리기(Docs/Design/Foliage 13.7절).
#include <FoliageTools/Spawn/FoliageSpawnPlacer.h>

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Cells/FoliageCellAccess.h"
#include "../Placement/FoliageGroundRules.h"
#include "../Placement/FoliagePlantPose.h"

#include <Core/Math/MathUtility.h>
#include <Core/Math/RandomStream.h>
#include <Foliage/FoliageHash.h>
#include <FoliageTools/Placement/FoliagePaintType.h>
#include <World/World.h>

namespace rocks {

namespace {

// 볼륨의 바닥을 땅에 딱 맞춰 놓는 일이 많다. 그 땅도 맞도록 광선을 이만큼(cm) 더 내린다.
constexpr double FoliageSpawnFloorPadding = 1.0;

// 규칙마다 난수가 따로다. 저장된 숲의 모양이 달라지므로 값을 바꾸지 않는다.
enum class FoliageSpawnRule : uint8 {
    Falloff = 1,
    Layer = 2,
    ZOffset = 3,
    Rotation = 4,
    Blocker = 5
};

uint64 FoliageRuleSeed(const FoliageSpawnSpot& spot, FoliageSpawnRule rule) noexcept {
    uint64 seed = AddFoliageHash(spot.plant.key, static_cast<uint32>(spot.tile.x));
    seed = AddFoliageHash(seed, static_cast<uint32>(spot.tile.y));
    return AddFoliageHash(seed, static_cast<uint8>(rule));
}

// chance(0–1)의 확률로 참이다. 1이면 늘 참이고 0이면 늘 거짓이다.
bool DrawFoliageChance(float chance, uint64 seed) noexcept {
    return RandomStream(seed).NextFloat01() < chance;
}

// 땅의 높이가 ground이고 rayTop에서 내려온 자리를 blocker가 막는지다.
bool BlocksFoliageSpot(const FoliageSpawnBlocker& blocker, const FoliageSpawnSpot& spot,
                       double trunk, double ground, double rayTop) noexcept {
    const Vec2d place = spot.plant.place;
    const auto range = blocker.box.ClipVertical(place.x, place.y, trunk);
    if (!range || range->max <= ground || range->min > rayTop) {
        return false;
    }

    if (!blocker.useFalloffCurve) {
        return true;
    }

    const double distance = blocker.box.DistanceRatio(place.x, place.y);
    uint64 seed = FoliageRuleSeed(spot, FoliageSpawnRule::Blocker);
    seed = AddFoliageHash(AddFoliageHash(seed, blocker.entity.high), blocker.entity.low);
    return !DrawFoliageChance(
        blocker.falloffCurve.EvaluateDeterministic(static_cast<float>(distance)), seed);
}

} // namespace

FoliageSpawnPlacer::FoliageSpawnPlacer(World& world, const FoliageSpawnPlan& plan,
                                       Span<const FoliagePaintType> paints,
                                       const HashSet<FoliageRowKey>& ownRows) noexcept
    : world_(&world), plan_(&plan), paints_(paints), ownRows_(&ownRows), tracer_(world),
      colors_(world), weights_(world) {
}

Result<FoliageSpawnVerdict> FoliageSpawnPlacer::Place(const FoliageSpawnVolume& volume,
                                                      const FoliageSpawnSpot& spot,
                                                      FoliageSpawnedPlant& out) noexcept {
    using Out = Result<FoliageSpawnVerdict>;
    const FoliageSpawnPlant& source = spot.plant;
    const FoliageSpawnTypeValues& values = plan_->types[source.type];
    const FoliagePaintType& paint = paints_[source.type];
    const FoliagePlacementRules& rules = paint.Rules();
    const Vec2d place = source.place;
    const auto range = volume.box.ClipVertical(place.x, place.y);
    if (!range) {
        return Out::Success(FoliageSpawnVerdict::Rejected);
    }

    // 땅을 보지 않는 규칙을 먼저 본다.
    const float distance = static_cast<float>(volume.box.DistanceRatio(place.x, place.y));
    if (!DrawFoliageChance(values.KeepChanceAt(distance),
                           FoliageRuleSeed(spot, FoliageSpawnRule::Falloff))) {
        return Out::Success(FoliageSpawnVerdict::Rejected);
    }

    FoliageSurfaceQuery query;
    query.segment.start = Vec3d(place.x, place.y, range->max);
    query.segment.end = Vec3d(place.x, place.y, range->min - FoliageSpawnFloorPadding);
    query.filter = &volume.filter;
    query.ignoredVolumes = ownRows_;
    auto traced = tracer_.Trace(query);
    if (!traced) {
        return Out::Failure(traced.Error());
    }

    if (!traced.Value()) {
        return Out::Success(FoliageSpawnVerdict::Rejected);
    }

    const FoliageSurfaceHit& hit = *traced.Value();
    const double trunk = static_cast<double>(values.collisionRadius * source.scale);
    for (const FoliageSpawnBlocker& blocker : volume.blockers) {
        if (BlocksFoliageSpot(blocker, spot, trunk, hit.position.z, range->max)) {
            return Out::Success(FoliageSpawnVerdict::Rejected);
        }
    }

    Vec3d normal = hit.normal;
    if (paint.AveragesNormal()) {
        auto averaged = tracer_.AverageNormal(query, hit, paint.NormalSampling());
        if (!averaged) {
            return Out::Failure(averaged.Error());
        }

        normal = averaged.Value();
    }

    if (!rules.AcceptsHeight(hit.position.z) || !rules.AcceptsSlope(normal.z)) {
        return Out::Success(FoliageSpawnVerdict::Rejected);
    }

    auto accepted = AcceptsFoliageColor(paint, colors_, hit);
    if (!accepted && accepted.Error() == ErrorCode::NotReady) {
        return Out::Success(FoliageSpawnVerdict::Waiting);
    }

    if (accepted && accepted.Value()) {
        RandomStream random(FoliageRuleSeed(spot, FoliageSpawnRule::Layer));
        usize bucket = 0;
        accepted = AcceptsFoliageLayers(paint, weights_, hit, random, bucket);
    }

    if (!accepted || !accepted.Value()) {
        return accepted ? Out::Success(FoliageSpawnVerdict::Rejected)
                        : Out::Failure(accepted.Error());
    }

    FoliageInstance plant;
    plant.scale = Vector3<float>(source.scale, source.scale, source.scale);
    RandomStream lift(FoliageRuleSeed(spot, FoliageSpawnRule::ZOffset));
    plant.zOffset = rules.RandomZOffset(lift);
    RandomStream turn(FoliageRuleSeed(spot, FoliageSpawnRule::Rotation));
    plant.preAlignRotation = rules.RandomRotation(turn);
    OrientFoliagePlant(rules, normal, plant);
    auto fits = DoesFoliagePlantFit(tracer_, paint, hit, plant, ownRows_);
    if (!fits || !fits.Value()) {
        return fits ? Out::Success(FoliageSpawnVerdict::Rejected) : Out::Failure(fits.Error());
    }

    out.plant = plant;
    out.position = RaisedFoliagePosition(hit.position, plant);
    out.level = FoliageLevelFor(*world_, hit.base);
    out.base = paint.KeepsBase() ? hit.base : FoliageSurfaceBase{};
    out.type = source.type;
    return Out::Success(FoliageSpawnVerdict::Placed);
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
