// 점 더하기와 구부리기의 시험이다(Docs/Design/Foliage 17.5절, 17.10절).
#include "../Private/Body/PlantShaping.h"
#include "../Private/Body/PlantSubdividing.h"
#include "../Private/Body/PlantThickness.h"
#include "PlantBodyTestSupport.h"

#include <Base/InitializerList.h>

namespace rocks::test::plant_subdividing_file {

namespace {

using namespace plant_body;

Result<void> Subdivide(int32 resolution, PlantSkeleton& skeleton,
                       Array<PlantBodyOrigin>& origins) noexcept {
    PlantSkeletonTree tree(TestAllocator());
    PlantSkeletonFault fault = PlantSkeletonFault::None;
    Array<float> radii(TestAllocator());
    auto done = tree.Build(skeleton, fault);
    if (done) {
        done = MeasureBaseRadii(tree, skeleton, radii);
    }

    if (!done) {
        return done;
    }

    return SubdividePlant(resolution, radii.View(), skeleton, origins);
}

Result<void> Bend(const PlantShapingSettings& settings, PlantSkeleton& skeleton) noexcept {
    PlantSkeletonTree tree(TestAllocator());
    PlantSkeletonFault fault = PlantSkeletonFault::None;
    auto done = tree.Build(skeleton, fault);
    if (!done) {
        return done;
    }

    return ShapePlantBranches(settings, tree, skeleton);
}

PlantShapingEntry Entry(int32 generation, float strength, bool affectsLater = true) noexcept {
    PlantShapingEntry entry;
    entry.generation = generation;
    entry.noiseStrength = strength;
    entry.affectsLaterGenerations = affectsLater;
    return entry;
}

} // namespace

TEST(PlantSubdividing_AddsPointsAndKeepsTheOriginals) {
    PlantSkeleton skeleton(TestAllocator());
    BuildSmallPlant(skeleton);
    PlantSkeleton before(TestAllocator());
    REQUIRE(before.CopyFrom(skeleton));
    Array<PlantBodyOrigin> origins(TestAllocator());
    // 줄기가 300cm라 간격이 30cm다: 줄기의 마디마다 셋, 가지의 50cm 마디마다 둘이다.
    REQUIRE(Subdivide(1, skeleton, origins));
    CHECK(IsValidSkeleton(skeleton));
    CHECK(skeleton.PointsOf(skeleton.branches[0]).Size() == 10);
    CHECK(skeleton.PointsOf(skeleton.branches[1]).Size() == 5);
    REQUIRE(skeleton.points.Size() == 8 + 6 + 2 + 1 + 1);
    REQUIRE(origins.Size() == skeleton.points.Size());
    for (uint32 point = 0; point < 8; ++point) {
        CHECK(skeleton.points[point] == before.points[point]);
        CHECK(origins[point] == PlantBodyOrigin({point, 0.0f}));
    }

    const uint32 added = skeleton.PointsOf(skeleton.branches[0])[4];
    CHECK(added == 10);
    CHECK(origins[added].point == 1);
    CHECK(math::IsNearlyEqual(origins[added].fraction, 1.0f / 3.0f, 1.0e-6f));
    CHECK(math::IsNearlyEqual(skeleton.points[added].position.z, 100.0f + 100.0f / 3.0f, 1.0e-3f));
    CHECK(math::IsNearlyEqual(skeleton.points[added].radius, 3.0f - 1.0f / 3.0f, 1.0e-5f));
    CHECK(skeleton.points[added].budNumber > 8);
}

TEST(PlantSubdividing_FirstSectionBelongsToTheBranch) {
    PlantSkeleton skeleton(TestAllocator());
    BuildSmallPlant(skeleton);
    AddGrowth(skeleton);
    skeleton.growth[1].hormones.ethylene = 4.0f;
    Array<PlantBodyOrigin> origins(TestAllocator());
    REQUIRE(Subdivide(1, skeleton, origins));
    REQUIRE(skeleton.HasGrowth());
    const uint32 added = skeleton.PointsOf(skeleton.branches[1])[1];
    const PlantBudGrowth& bud = skeleton.growth[added];
    CHECK(bud.development.generation == 2);
    CHECK(bud.development.branchAge == 8);
    // 쌓인 값은 부모의 점에서 섞는다.
    CHECK(math::IsNearlyEqual(bud.hormones.ethylene, 2.0f, 1.0e-5f));
    CHECK(bud.status.isAxillary);
    CHECK(bud.status.numTriggered == 1);
    const float base = 2.0f + 1.0f / math::Pi<float>;
    CHECK(math::IsNearlyEqual(skeleton.points[added].radius, (base + 2.0f) * 0.5f, 1.0e-5f));
}

TEST(PlantSubdividing_ShortAndSinglePointBranchesStay) {
    PlantSkeleton skeleton(TestAllocator());
    const uint32 points[] = {AddPoint(skeleton, Vec3(), 1.0f), AddPoint(skeleton, Vec3(), 1.0f)};
    AddBranch(skeleton, 1, 0, 1, 1, points);
    AddBranch(skeleton, 2, 1, 1, 2, Span<const uint32>(points, 1));
    Array<PlantBodyOrigin> origins(TestAllocator());
    REQUIRE(Subdivide(100, skeleton, origins));
    CHECK(skeleton.points.Size() == 2);
    CHECK(IsValidSkeleton(skeleton));
}

TEST(PlantSubdividing_TooManyPointsFail) {
    PlantSkeleton skeleton(TestAllocator());
    // 길이가 같은 줄기 1,001개를 저마다 1,000으로 나눈다.
    for (uint32 plant = 1; plant <= 1002; ++plant) {
        const float x = static_cast<float>(plant);
        const uint32 points[] = {AddPoint(skeleton, Vec3(x, 0.0f, 0.0f), 1.0f, 0.0f),
                                 AddPoint(skeleton, Vec3(x, 0.0f, 100.0f), 1.0f, 100.0f)};
        AddBranch(skeleton, plant, 0, plant, 1, points);
    }

    Array<PlantBodyOrigin> origins(TestAllocator());
    const auto divided = Subdivide(100, skeleton, origins);
    REQUIRE(!divided);
    CHECK(divided.Error() == ErrorCode::CapacityExceeded);
}

TEST(PlantShaping_NoiseIsAcrossTheBranch) {
    PlantSkeleton skeleton(TestAllocator());
    BuildPole(skeleton, 20);
    PlantShapingSettings settings(TestAllocator());
    PlantShapingEntry entry = Entry(1, 30.0f);
    entry.noiseFrequency = 0.013f;
    REQUIRE(settings.entries.TryPushBack(entry));
    REQUIRE(Bend(settings, skeleton));
    float moved = 0.0f;
    for (uint32 point = 0; point < 20; ++point) {
        const Vec3& position = skeleton.points[point].position;
        CHECK(math::IsNearlyEqual(position.z, 100.0f * static_cast<float>(point), 1.0e-3f));
        moved = math::Max(moved, math::Abs(position.x) + math::Abs(position.y));
    }

    CHECK(moved > 1.0f);
    CHECK(skeleton.points[19].lengthFromRoot > 1900.0f);
}

TEST(PlantShaping_BranchesFollowTheirParent) {
    PlantSkeleton skeleton(TestAllocator());
    BuildSmallPlant(skeleton);
    PlantSkeleton before(TestAllocator());
    REQUIRE(before.CopyFrom(skeleton));
    PlantShapingSettings settings(TestAllocator());
    PlantShapingEntry entry = Entry(1, 40.0f, false);
    entry.noiseFrequency = 0.013f;
    REQUIRE(settings.entries.TryPushBack(entry));
    REQUIRE(Bend(settings, skeleton));
    // 항목이 줄기에만 걸린다. 가지는 붙은 점과 똑같이 움직인다.
    const Vec3 moved = skeleton.points[1].position - before.points[1].position;
    CHECK(moved.Length() > 0.1f);
    for (const uint32 point : {4u, 5u, 7u}) {
        const Vec3 followed = skeleton.points[point].position - before.points[point].position;
        CHECK((followed - moved).Length() < 1.0e-4f);
    }
}

TEST(PlantShaping_ExactGenerationWinsOverEarlierOnes) {
    PlantSkeleton skeleton(TestAllocator());
    BuildSmallPlant(skeleton);
    PlantSkeleton before(TestAllocator());
    REQUIRE(before.CopyFrom(skeleton));
    PlantShapingSettings settings(TestAllocator());
    // 2세대의 항목은 세기가 0이라 2세대와, 그것을 물려받는 3세대가 그대로다.
    REQUIRE(settings.entries.TryPushBack(Entry(2, 0.0f)));
    REQUIRE(settings.entries.TryPushBack(Entry(1, 0.0f)));
    REQUIRE(Bend(settings, skeleton));
    CHECK(skeleton.points[7].position == before.points[7].position);
    settings.entries[0].affectsLaterGenerations = false;
    settings.entries[1].noiseStrength = 30.0f;
    settings.entries[1].noiseFrequency = 0.013f;
    REQUIRE(Bend(settings, skeleton));
    // 3세대는 이제 1세대의 항목을 쓰므로 부모보다 더 움직인다.
    const Vec3 parent = skeleton.points[4].position - before.points[4].position;
    const Vec3 twig = skeleton.points[7].position - before.points[7].position;
    CHECK((twig - parent).Length() > 0.1f);
}

TEST(PlantShaping_BigSeedsStaySmoothAndDiffer) {
    Vec3 middles[4];
    const int32 seeds[] = {0, 7023, 1000000, -5};
    for (usize at = 0; at < 4; ++at) {
        PlantSkeleton skeleton(TestAllocator());
        Array<uint32> points(TestAllocator());
        for (uint32 point = 0; point < 200; ++point) {
            const float height = static_cast<float>(point);
            REQUIRE(points.TryPushBack(AddPoint(skeleton, Vec3(3.0f, 7.0f, height), 1.0f, height)));
        }

        AddBranch(skeleton, 1, 0, 1, 1, points.View());
        PlantShapingSettings settings(TestAllocator());
        PlantShapingEntry entry = Entry(1, 10.0f);
        entry.noiseSeed = seeds[at];
        REQUIRE(settings.entries.TryPushBack(entry));
        REQUIRE(Bend(settings, skeleton));
        float longest = 0.0f;
        for (uint32 point = 1; point < 200; ++point) {
            longest = math::Max(longest, Distance(skeleton.points[point].position,
                                                  skeleton.points[point - 1].position));
        }

        CHECK(longest < 2.0f);
        middles[at] = skeleton.points[95].position;
        for (usize other = 0; other < at; ++other) {
            CHECK(Distance(middles[at], middles[other]) > 0.01f);
        }
    }
}

TEST(PlantShaping_SmoothingKeepsBothEnds) {
    PlantSkeleton skeleton(TestAllocator());
    BuildPole(skeleton, 5);
    skeleton.points[2].position.x = 90.0f;
    PlantShapingSettings settings(TestAllocator());
    PlantShapingEntry entry = Entry(1, 0.0f);
    entry.smoothness = 0.05f;
    REQUIRE(settings.entries.TryPushBack(entry));
    REQUIRE(Bend(settings, skeleton));
    // 0.05는 반올림하면 한 번이다: 가운데 셋이 모두 30이다.
    CHECK(skeleton.points[0].position == Vec3());
    CHECK(skeleton.points[4].position == Vec3(0.0f, 0.0f, 400.0f));
    for (const uint32 point : {1u, 2u, 3u}) {
        CHECK(math::IsNearlyEqual(skeleton.points[point].position.x, 30.0f, 1.0e-4f));
    }
}

} // namespace rocks::test::plant_subdividing_file
