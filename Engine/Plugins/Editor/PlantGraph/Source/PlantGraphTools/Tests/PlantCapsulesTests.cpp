// 충돌 캡슐의 시험이다(Docs/Design/Foliage 19.10절 "충돌").
#include "PlantBodyTestSupport.h"

#include <Base/InitializerList.h>
#include <PlantGraphTools/Export/PlantCapsules.h>

namespace rocks::test::plant_capsules {

namespace {

using namespace rocks::plant;
using namespace plant_body;

// 메시가 없는 몸과 그 캡슐이다.
struct CapsuleBench {
    CapsuleBench() noexcept
        : body(TestAllocator()), tree(TestAllocator()), capsules(TestAllocator()) {
    }

    uint32 Point(const Vec3& position, float radius) noexcept {
        return AddPoint(body.skeleton, position, radius, 0.0f);
    }

    // baseRadius: 가지가 시작하는 굵기다.
    void Branch(uint32 number, uint32 parent, Span<const uint32> points, float baseRadius,
                uint32 plant = 1) noexcept {
        AddBranch(body.skeleton, number, parent, plant, parent == 0 ? 1 : 2, points);
        CHECK(body.baseRadii.TryPushBack(baseRadius));
    }

    void Build(PlantCollisionMode mode) noexcept {
        PlantSkeletonFault fault = PlantSkeletonFault::None;
        CHECK(tree.Build(body.skeleton, fault));
        CHECK(BuildPlantCapsules(mode, body, tree, capsules));
    }

    PlantBody body;
    PlantSkeletonTree tree;
    Array<PlantCapsule> capsules;
};

// 높이 0, 100, 200, 300cm의 줄기와, 둘째 점에서 난 가지다.
void BuildForked(CapsuleBench& bench) noexcept {
    const uint32 trunk[] = {bench.Point(Vec3(), 10.0f), bench.Point(Vec3(0.0f, 0.0f, 100.0f), 8.0f),
                            bench.Point(Vec3(0.0f, 0.0f, 200.0f), 6.0f),
                            bench.Point(Vec3(0.0f, 0.0f, 300.0f), 4.0f)};
    bench.Branch(1, 0, trunk, 10.0f);
    const uint32 side[] = {trunk[1], bench.Point(Vec3(80.0f, 0.0f, 100.0f), 1.0f)};
    bench.Branch(2, 1, side, 3.0f);
}

} // namespace

// 곧은 줄기는 점이 많아도 캡슐 하나이고, 다시 만들면 앞의 것이 남지 않는다.
TEST(PlantCapsules_StraightTrunkIsOneCapsule) {
    CapsuleBench bench;
    BuildPole(bench.body.skeleton, 20, 5.0f);
    REQUIRE(bench.body.baseRadii.TryPushBack(5.0f));
    bench.Build(PlantCollisionMode::TrunkOnly);
    bench.Build(PlantCollisionMode::TrunkOnly);
    REQUIRE(bench.capsules.Size() == 1);
    CHECK(bench.capsules[0] == PlantCapsule{.start = Vec3(),
                                            .end = Vec3(0.0f, 0.0f, 1900.0f),
                                            .radius = 5.0f,
                                            .branch = 0,
                                            .pointInBranch = 0});
}

// 갈라지는 점에서 나뉘고, 가지는 부모의 굵기가 아니라 제 굵기로 시작한다.
TEST(PlantCapsules_SplitsAtForks) {
    CapsuleBench bench;
    BuildForked(bench);
    bench.Build(PlantCollisionMode::AllGenerations);
    REQUIRE(bench.capsules.Size() == 3);
    CHECK(bench.capsules[0].end == Vec3(0.0f, 0.0f, 100.0f));
    CHECK(bench.capsules[0].radius == 9.0f && bench.capsules[0].pointInBranch == 0);
    CHECK(bench.capsules[1].start == bench.capsules[0].end);
    CHECK(bench.capsules[1].end == Vec3(0.0f, 0.0f, 300.0f));
    CHECK(bench.capsules[1].radius == 6.0f && bench.capsules[1].pointInBranch == 1);
    CHECK(bench.capsules[2].branch == 1 && bench.capsules[2].radius == 2.0f);
}

TEST(PlantCapsules_ModeChoosesBranches) {
    CapsuleBench bench;
    BuildForked(bench);
    bench.Build(PlantCollisionMode::TrunkOnly);
    CHECK(bench.capsules.Size() == 2);
    CHECK(bench.capsules[0].branch == 0 && bench.capsules[1].branch == 0);
    bench.Build(PlantCollisionMode::None);
    CHECK(bench.capsules.IsEmpty());
}

// 굵기의 반까지 벗어난 것은 그대로 두고, 더 벗어나면 가장 먼 점에서 나눈다.
TEST(PlantCapsules_SplitsWhereBent) {
    const auto build = [](CapsuleBench& bench, float bend) noexcept {
        const uint32 trunk[] = {bench.Point(Vec3(), 10.0f),
                                bench.Point(Vec3(bend * 0.5f, 0.0f, 100.0f), 10.0f),
                                bench.Point(Vec3(bend, 0.0f, 200.0f), 10.0f),
                                bench.Point(Vec3(bend * 0.5f, 0.0f, 300.0f), 10.0f),
                                bench.Point(Vec3(0.0f, 0.0f, 400.0f), 10.0f)};
        bench.Branch(1, 0, trunk, 10.0f);
        bench.Build(PlantCollisionMode::TrunkOnly);
    };
    CapsuleBench slight;
    build(slight, 4.9f);
    CHECK(slight.capsules.Size() == 1);

    CapsuleBench bent;
    build(bent, 40.0f);
    REQUIRE(bent.capsules.Size() == 2);
    CHECK(bent.capsules[0].end == Vec3(40.0f, 0.0f, 200.0f));
    CHECK(bent.capsules[1].start == bent.capsules[0].end);
    CHECK(bent.capsules[1].pointInBranch == 2);
}

// 되돌아와 시작점에서 끝나는 가지도 모든 점을 덮는다.
TEST(PlantCapsules_CoversClosedLoop) {
    CapsuleBench bench;
    const uint32 trunk[] = {bench.Point(Vec3(), 2.0f), bench.Point(Vec3(50.0f, 0.0f, 50.0f), 2.0f),
                            bench.Point(Vec3(0.0f, 0.0f, 100.0f), 2.0f), bench.Point(Vec3(), 2.0f)};
    bench.Branch(1, 0, trunk, 2.0f);
    bench.Build(PlantCollisionMode::TrunkOnly);
    REQUIRE(bench.capsules.Size() == 3);
    CHECK(bench.capsules[0].end == Vec3(50.0f, 0.0f, 50.0f));
    CHECK(bench.capsules[1].end == Vec3(0.0f, 0.0f, 100.0f));
    CHECK(bench.capsules[2].end == Vec3());
}

// 가는 구간, 길이가 없는 구간, 점이 하나인 가지에는 캡슐이 없다.
TEST(PlantCapsules_SkipsThinAndEmpty) {
    CapsuleBench bench;
    const uint32 trunk[] = {bench.Point(Vec3(), 4.0f), bench.Point(Vec3(), 4.0f)};
    bench.Branch(1, 0, trunk, 4.0f);
    const uint32 thin[] = {trunk[1], bench.Point(Vec3(100.0f, 0.0f, 0.0f), 0.4f)};
    bench.Branch(2, 1, thin, 0.5f);
    const uint32 single[] = {bench.Point(Vec3(0.0f, 50.0f, 0.0f), 4.0f)};
    bench.Branch(3, 0, single, 4.0f, 2);
    bench.Build(PlantCollisionMode::AllGenerations);
    CHECK(bench.capsules.IsEmpty());
}

} // namespace rocks::test::plant_capsules
