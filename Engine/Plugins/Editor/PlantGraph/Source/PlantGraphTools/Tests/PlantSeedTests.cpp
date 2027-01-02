// 씨앗 노드 계산의 시험이다(Docs/Design/Foliage 15.4절, 15.6절).
#include "PlantEditTestSupport.h"

#include <Base/InitializerList.h>
#include <PlantGraphTools/Seeds/PlantSeeding.h>

namespace rocks::test::plant_seed_file {

namespace {

using namespace rocks::plant;
using namespace plant_skeleton;

void AddSeed(PlantSeeds& seeds, Vec3 position, float radius = 1.0f) noexcept {
    CHECK(seeds.points.TryPushBack({.position = position, .radius = radius}));
}

} // namespace

TEST(PlantScatter_PlacesOneSeedAtTheCenter) {
    PlantSeeds seeds(TestAllocator());
    PlantPointScatterSettings settings;
    settings.seedRadius = {2.0f, 2.0f};
    uint32 missing = 1;
    REQUIRE(ScatterPlantSeeds(settings, seeds, missing));
    REQUIRE(seeds.points.Size() == 1);
    CHECK(seeds.points[0].position == Vec3() && seeds.points[0].radius == 2.0f && missing == 0);
}

TEST(PlantScatter_KeepsTheAreaTheSpacingAndTheRadiusRange) {
    for (const PlantScatterShape shape : {PlantScatterShape::Circle, PlantScatterShape::Square}) {
        PlantSeeds seeds(TestAllocator());
        PlantPointScatterSettings settings;
        settings.shape = shape;
        settings.count = 400;
        settings.radius = 500.0f;
        settings.minSpacing = 20.0f;
        settings.seedRadius = {1.0f, 3.0f};
        uint32 missing = 0;
        REQUIRE(ScatterPlantSeeds(settings, seeds, missing));
        CHECK(missing == 0 && seeds.points.Size() == 400);
        for (usize index = 0; index < seeds.points.Size(); ++index) {
            const PlantSeedPoint& seed = seeds.points[index];
            const float reach =
                shape == PlantScatterShape::Circle
                    ? seed.position.Length()
                    : math::Max(math::Abs(seed.position.x), math::Abs(seed.position.y));
            CHECK(reach <= 500.01f && seed.position.z == 0.0f);
            CHECK(seed.radius >= 1.0f && seed.radius <= 3.0f);
            for (usize other = 0; other < index; ++other) {
                CHECK(Distance(seed.position, seeds.points[other].position) >= 20.0f);
            }
        }
    }
}

TEST(PlantScatter_RepeatsWithTheSameSeed) {
    PlantSeeds first(TestAllocator());
    PlantSeeds again(TestAllocator());
    PlantSeeds other(TestAllocator());
    PlantPointScatterSettings settings;
    settings.count = 50;
    settings.randomSeed = -7;
    uint32 missing = 0;
    REQUIRE(ScatterPlantSeeds(settings, first, missing));
    REQUIRE(ScatterPlantSeeds(settings, again, missing));
    settings.randomSeed = 8;
    REQUIRE(ScatterPlantSeeds(settings, other, missing));
    bool isSame = true;
    bool isDifferent = false;
    for (usize index = 0; index < 50; ++index) {
        isSame = isSame && first.points[index].position == again.points[index].position;
        isDifferent = isDifferent || first.points[index].position != other.points[index].position;
    }

    CHECK(isSame && isDifferent);
}

TEST(PlantScatter_ReportsSeedsThatDoNotFit) {
    PlantSeeds seeds(TestAllocator());
    PlantPointScatterSettings settings;
    settings.count = 100;
    settings.radius = 10.0f;
    settings.minSpacing = 50.0f;
    uint32 missing = 0;
    REQUIRE(ScatterPlantSeeds(settings, seeds, missing));
    CHECK(seeds.points.Size() == 1 && missing == 99);

    // 넓이가 없으면 간격을 지킬 수 있는 것은 하나다.
    settings.radius = 0.0f;
    REQUIRE(ScatterPlantSeeds(settings, seeds, missing));
    CHECK(seeds.points.Size() == 1 && missing == 99);
}

TEST(PlantSeedStems_StartOneTrunkPerSeed) {
    PlantSeeds seeds(TestAllocator());
    AddSeed(seeds, Vec3(10.0f, 0.0f, 5.0f), 1.0f);
    AddSeed(seeds, Vec3(-10.0f, 0.0f, 0.0f), 4.0f);
    PlantSkeleton skeleton(TestAllocator());
    REQUIRE(PlantSeedStems(PlantSeedSettings(), seeds, skeleton));
    CHECK(IsValid(skeleton) && skeleton.branches.Size() == 2 && skeleton.HasGrowth());
    CHECK(skeleton.points[0].position == Vec3(10.0f, 0.0f, 5.0f));
    CHECK(skeleton.points[1].radius == 4.0f && skeleton.branches[1].plantNumber == 2);
    const PlantBudGrowth& bud = skeleton.growth[0];
    CHECK(bud.directions.apical == Vec3::Up() && bud.seedRadiusRatio == 0.25f);
    CHECK(bud.status.isApicalMeristem && bud.status.isSeed && bud.status.isDormant);
    CHECK(!bud.status.isAxillary && bud.hormones.apical == 1.0f && bud.meristem.multiplier == 1.0f);
    CHECK(bud.development.generation == 1 && bud.development.relativeBudAge == 1);
}

// UE는 월드의 원점을 가운데로 써서 원점의 씨앗 하나가 X 쪽으로 기운다.
TEST(PlantSeedStems_KeepALoneSeedUpright) {
    PlantSeedSettings settings;
    settings.avoidance = 1.0f;
    for (const Vec3& position : {Vec3(), Vec3(500.0f, 0.0f, 0.0f)}) {
        PlantSeeds seeds(TestAllocator());
        AddSeed(seeds, position);
        PlantSkeleton skeleton(TestAllocator());
        REQUIRE(PlantSeedStems(settings, seeds, skeleton));
        CHECK(skeleton.growth[0].directions.apical == Vec3::Up());
    }
}

TEST(PlantSeedStems_LeanAwayFromTheCenterOfTheSeeds) {
    PlantSeeds seeds(TestAllocator());
    AddSeed(seeds, Vec3(1000.0f, 0.0f, 0.0f));
    AddSeed(seeds, Vec3(1300.0f, 0.0f, 0.0f));
    PlantSkeleton skeleton(TestAllocator());
    PlantSeedSettings settings;
    settings.avoidance = 0.5f;
    REQUIRE(PlantSeedStems(settings, seeds, skeleton));
    const float half = math::Sqrt(0.5f);
    CHECK(IsNear(skeleton.growth[0].directions.apical, Vec3(-half, 0.0f, half)));
    CHECK(IsNear(skeleton.growth[1].directions.apical, Vec3(half, 0.0f, half)));
    for (const PlantBudGrowth& bud : skeleton.growth) {
        CHECK(IsNear(bud.directions.apical.Length(), 1.0f));
        CHECK(IsNear(Dot(bud.directions.apical, bud.directions.axillary), 0.0f));
        CHECK(IsNear(Dot(bud.directions.up, bud.directions.axillary), 0.0f));
    }
}

TEST(PlantSeedStems_LeanAwayFromNearSeedsOnly) {
    PlantSeeds seeds(TestAllocator());
    // 앞의 둘은 서로 이웃이고 셋째는 멀리 있다. 가운데는 셋째 쪽에 있다.
    AddSeed(seeds, Vec3(0.0f, 0.0f, 0.0f));
    AddSeed(seeds, Vec3(0.0f, 100.0f, 0.0f));
    AddSeed(seeds, Vec3(5000.0f, 0.0f, 0.0f));
    PlantSkeleton skeleton(TestAllocator());
    PlantSeedSettings settings;
    settings.avoidance = 1.0f;
    settings.avoidanceBias = 1.0f;
    REQUIRE(PlantSeedStems(settings, seeds, skeleton));
    CHECK(IsNear(skeleton.growth[0].directions.apical, Vec3(0.0f, -1.0f, 0.0f)));
    CHECK(IsNear(skeleton.growth[1].directions.apical, Vec3(0.0f, 1.0f, 0.0f)));
    CHECK(skeleton.growth[2].directions.apical == Vec3::Up());
}

TEST(PlantSeedStems_ReduceTheLeanNearTheCenter) {
    PlantSeeds seeds(TestAllocator());
    AddSeed(seeds, Vec3(-400.0f, 0.0f, 0.0f));
    AddSeed(seeds, Vec3(-100.0f, 0.0f, 0.0f));
    AddSeed(seeds, Vec3(100.0f, 0.0f, 0.0f));
    AddSeed(seeds, Vec3(400.0f, 0.0f, 0.0f));
    PlantSkeleton even(TestAllocator());
    PlantSkeleton reduced(TestAllocator());
    PlantSeedSettings settings;
    settings.avoidance = 0.5f;
    REQUIRE(PlantSeedStems(settings, seeds, even));
    settings.avoidanceCenterReduction = 1.0f;
    REQUIRE(PlantSeedStems(settings, seeds, reduced));
    CHECK(IsNear(even.growth[1].directions.apical.z, even.growth[0].directions.apical.z));
    CHECK(reduced.growth[1].directions.apical.z > even.growth[1].directions.apical.z + 0.1f);
    CHECK(IsNear(reduced.growth[0].directions.apical, even.growth[0].directions.apical));
}

TEST(PlantSeedStems_MakeNothingWithoutSeeds) {
    PlantSkeleton skeleton(TestAllocator());
    REQUIRE(PlantSeedStems(PlantSeedSettings(), PlantSeeds(TestAllocator()), skeleton));
    CHECK(IsValid(skeleton) && skeleton.points.IsEmpty());
}

TEST(PlantSeedStems_StopsWhenCancelled) {
    PlantSeeds seeds(TestAllocator());
    AddSeed(seeds, Vec3());
    auto source = CancelSource::Create(TestAllocator());
    REQUIRE(source);
    source.Value().Cancel();
    PlantSkeleton skeleton(TestAllocator());
    auto made = PlantSeedStems(PlantSeedSettings(), seeds, skeleton, source.Value().Token());
    CHECK(!made && made.Error() == ErrorCode::Cancelled);
}

} // namespace rocks::test::plant_seed_file
