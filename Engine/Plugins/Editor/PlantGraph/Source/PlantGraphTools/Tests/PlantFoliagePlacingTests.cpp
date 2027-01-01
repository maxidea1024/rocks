// 잎의 방향, 고르기, 이어 놓기의 시험이다(Docs/Design/Foliage 17.14절, 17.16절).
#include "PlantNodeTestSupport.h"
#include "PlantSiteTestSupport.h"

#include <Base/InitializerList.h>
#include <PlantGraphTools/Distribution/PlantFoliagePlacing.h>

namespace rocks::test::plant_foliage_placing {

namespace {

using namespace plant_site;
using plant_graph_tools::SquareOf;

constexpr Vec3 AxisX(1.0f, 0.0f, 0.0f);
constexpr Vec3 AxisY(0.0f, 1.0f, 0.0f);
constexpr Vec3 AxisZ(0.0f, 0.0f, 1.0f);

PlantOrientationEntry TurnTo(PlantOrientationKind kind, const Vec3& axis = AxisZ,
                             float strength = 1.0f) noexcept {
    PlantOrientationEntry entry(TestAllocator());
    entry.target.kind = kind;
    entry.target.axis = axis;
    entry.target.strength = strength;
    MakeFlat(entry.blendCurve, 1.0f);
    return entry;
}

// 높이 200의 자리다. 뻗는 쪽은 +X, 정면은 가지의 방향이다.
PlantSite MiddleSite(const PlantDistributionSettings& settings) noexcept {
    SitePlant plant;
    BuildGrownPole(plant);
    const auto sites = plant.Find(settings);
    CHECK(sites.Size() == 4);
    return sites.Size() == 4 ? sites[1] : PlantSite();
}

struct Palette {
    Palette() noexcept : palette(TestAllocator()) {
    }

    // side가 0이면 가리개다.
    PlantConditionValues& Add(uint64 side) noexcept {
        PlantPaletteEntry entry(TestAllocator());
        entry.isMask = side == 0;
        CHECK(side == 0 || entry.mesh.TryAssign(SquareOf(side), StringView()));
        CHECK(palette.entries.TryPushBack(Move(entry)));
        return palette.entries[palette.entries.Size() - 1].conditions;
    }

    PlantPalette palette;
};

PlantFoliageDistributorSettings Distributor(PlantDistributionSettings&& distribution) noexcept {
    PlantFoliageDistributorSettings settings(TestAllocator());
    settings.distribution = Move(distribution);
    return settings;
}

} // namespace

TEST(PlantOrientation_TurnsToEveryKind) {
    const auto aimOf = [](PlantOrientationEntry&& entry) noexcept {
        auto settings = ParametricSites(5, PlantDistributionBasis::Branch);
        CHECK(settings.orientation.aims.TryPushBack(Move(entry)));
        return MiddleSite(settings);
    };
    CHECK(IsNearTo(MiddleSite(ParametricSites(5, PlantDistributionBasis::Branch)).aim, AxisX));
    CHECK(IsNearTo(aimOf(TurnTo(PlantOrientationKind::Axis, AxisY * 5.0f)).aim, AxisY));
    CHECK(IsNearTo(aimOf(TurnTo(PlantOrientationKind::BranchUp)).aim, AxisY));
    CHECK(IsNearTo(aimOf(TurnTo(PlantOrientationKind::BranchDirection)).aim, AxisZ));
    CHECK(IsNearTo(aimOf(TurnTo(PlantOrientationKind::LightOptimal)).aim, AxisY));
    CHECK(IsNearTo(aimOf(TurnTo(PlantOrientationKind::LightAvoid)).aim, AxisZ));
    CHECK(IsNearTo(aimOf(TurnTo(PlantOrientationKind::BranchUpFlatten)).aim, AxisX));
    const Vec3 slanted = Vec3(1.0f, 0.0f, 1.0f);
    const Vec3 flat = aimOf(TurnTo(PlantOrientationKind::AxisFlatten, slanted)).aim;
    CHECK(IsNearTo(flat, Vec3(1.0f, 0.0f, -1.0f).NormalizedOr(AxisX)));
    // 나란한 축, 길이가 0인 축, 세기 0은 돌리지 않는다.
    CHECK(IsNearTo(aimOf(TurnTo(PlantOrientationKind::AxisFlatten, AxisX)).aim, AxisX));
    CHECK(IsNearTo(aimOf(TurnTo(PlantOrientationKind::Axis, Vec3())).aim, AxisX));
    CHECK(IsNearTo(aimOf(TurnTo(PlantOrientationKind::Axis, AxisY, 0.0f)).aim, AxisX));
    const Vec3 half = aimOf(TurnTo(PlantOrientationKind::Axis, AxisY, 0.5f)).aim;
    CHECK(IsNearTo(half, Vec3(1.0f, 1.0f, 0.0f).NormalizedOr(AxisX)));
    // 정면도 함께 돈다.
    const PlantSite lifted = aimOf(TurnTo(PlantOrientationKind::Axis, AxisZ));
    CHECK(IsNearTo(lifted.face, Vec3(-1.0f, 0.0f, 0.0f)));
}

// 항목은 앞 항목의 결과에서 잇고, 정면의 항목은 정면만 돌린다.
TEST(PlantOrientation_EntriesFollowEachOther) {
    auto settings = ParametricSites(5, PlantDistributionBasis::Branch);
    REQUIRE(settings.orientation.aims.TryPushBack(TurnTo(PlantOrientationKind::Axis, AxisZ)) &&
            settings.orientation.aims.TryPushBack(TurnTo(PlantOrientationKind::Axis, AxisY)) &&
            settings.orientation.faces.TryPushBack(TurnTo(PlantOrientationKind::Axis, AxisX)));
    PlantSite site = MiddleSite(settings);
    CHECK(IsNearTo(site.aim, AxisY) && IsNearTo(site.face, AxisX));

    // 둘을 섞으면 그 사이다. 곡선의 가로는 가지의 비율이고 이 자리는 0.5다.
    settings.orientation.aims.Clear();
    PlantOrientationEntry both(TestAllocator());
    both.isDual = true;
    both.blendBasis = PlantOrientationBasis::BranchGradient;
    both.start.kind = PlantOrientationKind::Axis;
    both.start.axis = Vec3(1.0f, 1.0f, 0.0f);
    both.target.kind = PlantOrientationKind::Axis;
    both.target.axis = Vec3(1.0f, -1.0f, 0.0f);
    REQUIRE(settings.orientation.aims.TryPushBack(Move(both)));
    site = MiddleSite(settings);
    CHECK(IsNearTo(site.aim, AxisX));

    // 끝은 affectsTip을 켠 항목만 돌린다.
    SitePlant plant;
    BuildGrownPole(plant);
    for (const bool affectsTip : {false, true}) {
        settings.orientation.aims.Clear();
        PlantOrientationEntry entry = TurnTo(PlantOrientationKind::Axis, AxisX);
        entry.affectsTip = affectsTip;
        REQUIRE(settings.orientation.aims.TryPushBack(Move(entry)));
        const auto sites = plant.Find(settings);
        REQUIRE(sites.Size() == 4);
        CHECK(IsNearTo(sites[3].aim, affectsTip ? AxisX : AxisZ));
    }
}

TEST(PlantOrientation_RandomTurns) {
    const auto turned = [](PlantTurnAxis axis) noexcept {
        auto settings = ParametricSites(5, PlantDistributionBasis::Branch);
        CHECK(settings.orientation.turns.TryPushBack(
            {.axis = axis, .angle = Interval<float>(90.0f, 90.0f)}));
        return MiddleSite(settings);
    };
    const PlantSite rolled = turned(PlantTurnAxis::Roll);
    CHECK(IsNearTo(rolled.aim, AxisX) && IsNearTo(math::Abs(rolled.face.y), 1.0f, 0.001f));
    const PlantSite pitched = turned(PlantTurnAxis::Pitch);
    CHECK(IsNearTo(pitched.aim, AxisZ) && IsNearTo(pitched.face, AxisX * -1.0f));
    const PlantSite yawed = turned(PlantTurnAxis::Yaw);
    CHECK(IsNearTo(yawed.face, AxisZ) && IsNearTo(math::Abs(yawed.aim.y), 1.0f, 0.001f));

    // 씨앗이 같은 두 항목도 따로 뽑는다. 같이 뽑으면 반대로 도는 둘이 서로 지운다.
    auto settings = ParametricSites(5, PlantDistributionBasis::Branch);
    REQUIRE(settings.orientation.turns.TryPushBack(
                {.axis = PlantTurnAxis::Roll, .angle = Interval<float>(0.0f, 90.0f)}) &&
            settings.orientation.turns.TryPushBack(
                {.axis = PlantTurnAxis::Roll, .angle = Interval<float>(0.0f, 90.0f)}));
    const PlantSite twice = MiddleSite(settings);
    (void)settings.orientation.turns.TryRemoveAt(1, 1);
    const PlantSite once = MiddleSite(settings);
    const float first = math::Acos(math::Clamp(Dot(once.face, AxisZ), -1.0f, 1.0f));
    const float both = math::Acos(math::Clamp(Dot(twice.face, AxisZ), -1.0f, 1.0f));
    CHECK(!IsNearTo(both, first * 2.0f, 0.001f));
}

// 늘인 비율은 놓일 수 있는 점의 범위에서 0–1이다.
TEST(PlantOrientation_NormalizedGradients) {
    SitePlant plant;
    BuildGrownPole(plant);
    auto settings = HormoneSites(100.0f, 0.5f);
    settings.hormone.axilAngle = 90.0f;
    settings.hormone.arrangement.additionalAngle = 180.0f;
    PlantOrientationEntry entry(TestAllocator());
    entry.target.kind = PlantOrientationKind::Axis;
    entry.target.axis = AxisZ;
    entry.blendBasis = PlantOrientationBasis::BranchGradientNormalized;
    REQUIRE(settings.orientation.aims.TryPushBack(Move(entry)));
    const auto sites = plant.Find(settings);
    // 높이 400, 300, 200이고 200이 범위의 시작이다.
    REQUIRE(sites.Size() == 3);
    CHECK(IsNearTo(sites[2].aim, AxisX));
    CHECK(IsNearTo(sites[1].aim, Vec3(1.0f, 0.0f, 1.0f).NormalizedOr(AxisX)));
}

// Parametric에서는 range의 안이 0–1이다.
TEST(PlantOrientation_NormalizedGradientsFollowTheRange) {
    SitePlant plant;
    BuildGrownPole(plant);
    for (const auto basis : {PlantOrientationBasis::PlantGradientNormalized,
                             PlantOrientationBasis::BranchGradientNormalized}) {
        auto settings = ParametricSites(3, PlantDistributionBasis::Branch);
        settings.parametric.range = Interval<float>(0.25f, 0.75f);
        settings.parametric.arrangement.additionalAngle = 180.0f;
        PlantOrientationEntry entry(TestAllocator());
        entry.target.kind = PlantOrientationKind::Axis;
        entry.target.axis = AxisZ;
        entry.blendBasis = basis;
        REQUIRE(settings.orientation.aims.TryPushBack(Move(entry)));
        const auto sites = plant.Find(settings);
        REQUIRE(sites.Size() == 3);
        CHECK(IsNearTo(sites[0].aim, AxisX) && IsNearTo(sites[2].aim, AxisZ));
        CHECK(IsNearTo(sites[1].aim, Vec3(1.0f, 0.0f, 1.0f).NormalizedOr(AxisX)));
    }
}

// 조건에 가까운 항목을 고른다.
TEST(PlantFoliagePlacing_PicksByConditions) {
    SitePlant plant;
    BuildGrownPole(plant, 41);
    Palette palette;
    palette.Add(1);
    PlantConditionValues& high = palette.Add(2);
    high.light = high.height = high.health = 1.0f;
    auto settings = Distributor(ParametricSites(100, PlantDistributionBasis::Branch));
    const auto place = [&]() noexcept {
        PlantFoliage foliage(TestAllocator());
        CHECK(PlacePlantFoliage(settings, palette.palette, plant.Source(), nullptr, foliage));
        return foliage;
    };
    // 켠 것이 없으면 둘이 섞인다.
    PlantFoliage mixed = place();
    REQUIRE(mixed.leaves.Size() == 99 && mixed.meshes.Size() == 2);
    usize second = 0;
    for (const PlantLeaf& leaf : mixed.leaves) {
        second += leaf.mesh;
    }

    CHECK(second > 25 && second < 75);

    PlantConditionSettings& conditions = settings.distribution.conditions;
    PlantConditionInfluence* const active[] = {&conditions.height, &conditions.light,
                                               &conditions.health};
    for (PlantConditionInfluence* const influence : active) {
        influence->isActive = true;
        const PlantFoliage chosen = place();
        influence->isActive = false;
        REQUIRE(chosen.leaves.Size() == 99 && chosen.meshes.Size() == 2);
        for (const PlantLeaf& leaf : chosen.leaves) {
            const bool isHigh = chosen.meshes[leaf.mesh].asset == SquareOf(2);
            CHECK(IsNearTo(leaf.position.z, 200.0f, 5.0f) || isHigh == (leaf.position.z > 200.0f));
        }
    }

    // offset이 자리의 값을 옮긴다.
    conditions.height.isActive = true;
    conditions.height.offset = 1.0f;
    const PlantFoliage shifted = place();
    CHECK(shifted.meshes.Size() == 1 && shifted.meshes[0].asset == SquareOf(2));
    // 적어도 둘에서 고르면 다시 섞인다.
    conditions.minCandidates = 2;
    CHECK(place().meshes.Size() == 2);
    conditions.minCandidates = 1;
    // 무게가 0이면 모두 같아 섞인다.
    conditions.height.weight = 0.0f;
    CHECK(place().meshes.Size() == 2);
}

// 굵기, 위로 선 정도, 세대의 조건과 cutoff다.
TEST(PlantFoliagePlacing_PicksByTheOtherConditions) {
    SitePlant plant;
    BuildGrownPole(plant, 41);
    for (usize at = 0; at < plant.skeleton.points.Size(); ++at) {
        const float along = plant.skeleton.points[at].position.z / 400.0f;
        PlantBudGrowth& growth = plant.skeleton.growth[at];
        plant.skeleton.points[at].radius = 1.0f + along;
        growth.development.generation = along > 0.5f ? 3 : 1;
        growth.directions.apical = along > 0.5f ? AxisZ : AxisZ * -1.0f;
    }

    plant.Finish();

    Palette palette;
    palette.Add(1);
    PlantConditionValues& high = palette.Add(2);
    high.radius = high.upwardness = high.generation = 1.0f;
    auto settings = Distributor(ParametricSites(100, PlantDistributionBasis::Branch));
    PlantConditionSettings& conditions = settings.distribution.conditions;
    const auto countWrong = [&]() noexcept {
        PlantFoliage foliage(TestAllocator());
        CHECK(PlacePlantFoliage(settings, palette.palette, plant.Source(), nullptr, foliage));
        CHECK(foliage.meshes.Size() == 2);
        usize wrong = 0;
        for (const PlantLeaf& leaf : foliage.leaves) {
            const bool isHigh = foliage.meshes[leaf.mesh].asset == SquareOf(2);
            wrong +=
                math::Abs(leaf.position.z - 200.0f) > 15.0f && isHigh != (leaf.position.z > 200.0f)
                    ? 1
                    : 0;
        }

        return wrong;
    };
    PlantConditionInfluence* const active[] = {&conditions.radius, &conditions.upwardness,
                                               &conditions.generation};
    for (PlantConditionInfluence* const influence : active) {
        influence->isActive = true;
        CHECK(countWrong() == 0);
        influence->isActive = false;
    }

    // 가장 먼 것의 값이 1이라 cutoff가 1이어도 빠지고, minCandidates가 되살린다.
    conditions.radius.isActive = true;
    conditions.cutoff = 1.0f;
    CHECK(countWrong() == 0);
    conditions.minCandidates = 2;
    CHECK(countWrong() > 10);
}

// 앞의 잎까지 더해 한도를 센다.
TEST(PlantFoliagePlacing_LimitsAllLeaves) {
    SitePlant plant;
    BuildGrownPole(plant);
    Palette palette;
    palette.Add(1);
    const auto settings = Distributor(ParametricSites(5, PlantDistributionBasis::Branch));
    PlantFoliage foliage(TestAllocator());
    REQUIRE(PlacePlantFoliage(settings, palette.palette, plant.Source(), nullptr, foliage) &&
            foliage.leaves.Size() == 4);
    REQUIRE(foliage.leaves.TryResize(PlantFoliage::MaxLeaves - 4));
    CHECK(PlacePlantFoliage(settings, palette.palette, plant.Source(), nullptr, foliage));
    auto over = PlacePlantFoliage(settings, palette.palette, plant.Source(), nullptr, foliage);
    CHECK(!over && over.Error() == ErrorCode::CapacityExceeded &&
          foliage.leaves.Size() == PlantFoliage::MaxLeaves);
}

// 가리개가 뽑힌 자리는 빈다.
TEST(PlantFoliagePlacing_MasksAndEmptyPalettes) {
    SitePlant plant;
    BuildGrownPole(plant);
    Palette palette;
    auto settings = Distributor(ParametricSites(5, PlantDistributionBasis::Branch));
    PlantFoliage foliage(TestAllocator());
    CHECK(PlacePlantFoliage(settings, palette.palette, plant.Source(), nullptr, foliage));
    palette.Add(0).isTip = true;
    CHECK(PlacePlantFoliage(settings, palette.palette, plant.Source(), nullptr, foliage));
    CHECK(foliage.leaves.IsEmpty() && foliage.meshes.IsEmpty());
    palette.Add(3);
    settings.distribution.conditions.tip.isActive = true;
    REQUIRE(PlacePlantFoliage(settings, palette.palette, plant.Source(), nullptr, foliage));
    REQUIRE(foliage.leaves.Size() == 3);
    for (const PlantLeaf& leaf : foliage.leaves) {
        CHECK(leaf.position.z < 399.0f);
    }
}

// 잎의 회전은 +Z를 뻗는 쪽에, +Y를 정면에 놓는다.
TEST(PlantFoliagePlacing_RotatesTheMeshAxes) {
    SitePlant plant;
    BuildGrownPole(plant);
    auto settings = Distributor(HormoneSites(50.0f));
    Palette palette;
    palette.Add(1);
    const auto sites = plant.Find(settings.distribution);
    PlantFoliage foliage(TestAllocator());
    REQUIRE(PlacePlantFoliage(settings, palette.palette, plant.Source(), nullptr, foliage) &&
            foliage.leaves.Size() == sites.Size());
    for (usize at = 0; at < sites.Size(); ++at) {
        const PlantLeaf& leaf = foliage.leaves[at];
        CHECK(IsNearTo(leaf.rotation.RotateVector(AxisZ), sites[at].aim));
        CHECK(Dot(leaf.rotation.RotateVector(AxisY), sites[at].face) > 0.0f);
        CHECK(IsNearTo(leaf.rotation.RotateVector(AxisX),
                       Cross(leaf.rotation.RotateVector(AxisY), sites[at].aim)));
        CHECK(leaf.scale == sites[at].scale && leaf.segment == sites[at].segment &&
              leaf.fraction == sites[at].fraction);
    }

    // 정면이 뻗는 쪽과 나란해도 온전한 회전이다.
    PlantOrientationEntry along = TurnTo(PlantOrientationKind::BranchDirection);
    PlantOrientationEntry face = TurnTo(PlantOrientationKind::BranchDirection);
    REQUIRE(settings.distribution.orientation.aims.TryPushBack(Move(along)) &&
            settings.distribution.orientation.faces.TryPushBack(Move(face)) &&
            PlacePlantFoliage(settings, palette.palette, plant.Source(), nullptr, foliage));
    for (const PlantLeaf& leaf : foliage.leaves) {
        CHECK(IsNearTo(leaf.rotation.Length(), 1.0f, 0.001f));
    }
}

// 이어 놓으면 쌓이고, 같은 메시는 한 줄이고, 가까운 자리는 비운다.
TEST(PlantFoliagePlacing_ChainsAndKeepsDistance) {
    SitePlant plant;
    BuildSmallPlant(plant.skeleton);
    plant.Finish();
    Palette first;
    first.Add(1);
    Palette second;
    second.Add(2);
    second.Add(1);
    auto settings = Distributor(ParametricSites(7, PlantDistributionBasis::Branch));
    PlantFoliage start(TestAllocator());
    REQUIRE(PlacePlantFoliage(settings, first.palette, plant.Source(), nullptr, start));
    const auto chain = [&](float distance) noexcept {
        auto next = Distributor(ParametricSites(60, PlantDistributionBasis::Plant));
        next.maskDistance = distance;
        PlantFoliage foliage(TestAllocator());
        CHECK(foliage.CopyFrom(start) &&
              PlacePlantFoliage(next, second.palette, plant.Source(), nullptr, foliage));
        return foliage;
    };
    const PlantFoliage all = chain(0.0f);
    REQUIRE(all.leaves.Size() > start.leaves.Size() + 50 && all.meshes.Size() == 2);
    for (usize at = 0; at < start.leaves.Size(); ++at) {
        CHECK(all.leaves[at] == start.leaves[at]);
    }

    for (const float distance : {0.5f, 7.0f, 33.0f, 5000.0f}) {
        const PlantFoliage masked = chain(distance);
        // 하나씩 재어 남을 잎과 견준다.
        usize kept = start.leaves.Size();
        for (usize at = start.leaves.Size(); at < all.leaves.Size(); ++at) {
            bool isClose = false;
            for (const PlantLeaf& leaf : start.leaves) {
                isClose = isClose || Distance(leaf.position, all.leaves[at].position) < distance;
            }

            if (!isClose) {
                REQUIRE(kept < masked.leaves.Size());
                CHECK(masked.leaves[kept++].position == all.leaves[at].position);
            }
        }

        CHECK(kept == masked.leaves.Size());
    }
}

// 나눠 계산해도 같다.
TEST(PlantFoliagePlacing_IsTheSameWithWorkers) {
    SitePlant plant;
    for (uint32 trunk = 0; trunk < 300; ++trunk) {
        const float x = 40.0f * static_cast<float>(trunk);
        const uint32 points[] = {AddPoint(plant.skeleton, Vec3(x, 0.0f, 0.0f)),
                                 AddPoint(plant.skeleton, Vec3(x, 5.0f, 90.0f)),
                                 AddPoint(plant.skeleton, Vec3(x, 0.0f, 200.0f))};
        AddBranch(plant.skeleton, trunk + 1, 0, trunk + 1, 1, points);
    }

    plant.Finish();
    Palette palette;
    palette.Add(1).height = 1.0f;
    palette.Add(2);
    palette.Add(0).height = 0.5f;
    auto settings = Distributor(ParametricSites(30, PlantDistributionBasis::Branch));
    settings.distribution.conditions.height.isActive = true;
    settings.distribution.parametric.scaleRandom = Interval<float>(0.5f, 1.5f);
    settings.trunkOffset = 1.0f;
    WorkerScheduler scheduler(TestAllocator());
    WorkerSchedulerConfig config;
    config.workerCount = 3;
    REQUIRE(scheduler.Start(config));
    PlantFoliage alone(TestAllocator());
    PlantFoliage shared(TestAllocator());
    REQUIRE(PlacePlantFoliage(settings, palette.palette, plant.Source(), nullptr, alone) &&
            PlacePlantFoliage(settings, palette.palette, plant.Source(), &scheduler, shared));
    CHECK(alone.leaves.Size() > 4000 && alone.leaves == shared.leaves);

    settings.trunkOffset = -1.0f;
    const usize before = shared.leaves.Size();
    auto failed = PlacePlantFoliage(settings, palette.palette, plant.Source(), nullptr, shared);
    CHECK(!failed && failed.Error() == ErrorCode::InvalidArgument &&
          shared.leaves.Size() == before);
}

} // namespace rocks::test::plant_foliage_placing
