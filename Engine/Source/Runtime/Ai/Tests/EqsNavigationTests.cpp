#include <Ai/Tests/EqsTestSupport.h>

#include <Ai/Eqs/Contexts/EnvQueryContextNavigationData.generated.h>
#include <Ai/Eqs/Contexts/EnvQueryContextNavigationData.h>
#include <Ai/Eqs/Contexts/EnvQueryContextRegistry.h>
#include <Ai/Eqs/Contexts/EnvQueryNavigationDataRuntimeContext.h>
#include <Ai/Eqs/EnvNamedValue.generated.h>
#include <Ai/Eqs/EnvQueryTestPathfinding.generated.h>
#include <Ai/Eqs/EnvQueryTestPathfinding.h>
#include <Ai/Eqs/EnvQueryTestPathfindingBatch.generated.h>
#include <Ai/Eqs/EnvQueryTestPathfindingBatch.h>
#include <Ai/Eqs/EnvQueryTestProject.generated.h>
#include <Ai/Eqs/EnvQueryTestProject.h>
#include <Ai/Eqs/Generators/EnvQueryGeneratorOnCircle.generated.h>
#include <Ai/Eqs/Generators/EnvQueryGeneratorOnCircle.h>
#include <Ai/Eqs/Generators/EnvQueryGeneratorPathingGrid.generated.h>
#include <Ai/Eqs/Generators/EnvQueryGeneratorPathingGrid.h>
#include <Ai/Eqs/Generators/EnvQueryGeneratorProjectedPoints.generated.h>
#include <Ai/Eqs/Generators/EnvQueryGeneratorSimpleGrid.generated.h>
#include <Ai/Eqs/Generators/EnvQueryGeneratorSimpleGrid.h>
#include <AiTestFixtures/TestEqsContext.generated.h>
#include <AiTestFixtures/TestEqsContext.h>
#include <Navigation/NavMeshBoundsVolume.generated.h>
#include <Navigation/NavMeshBoundsVolume.h>
#include <TestSupport/Test.h>
#include <World/Primitives/BoxComponent.generated.h>
#include <World/Primitives/BoxComponent.h>

// AI8b1 내비 생성기·시험 시험이다(Docs/Design/AiRuntime 12.5·12.6·12.10절). 장면: 바닥 A x·y
// [−1000, 1000], 섬 B x [1400, 2400]·y [−500, 500](틈 400), 바닥 A 위 (0, 500)에 반 크기 150
// 장애물. navmesh는 agent 반경(34)만큼 깎인다.
namespace rocks::eqs_test::navigation_file {

namespace {

constexpr double FloorHalf = 1000.0;
constexpr double IslandMinX = 1400.0;
constexpr double IslandMaxX = 2400.0;
constexpr double IslandHalfY = 500.0;
constexpr double SlabHalfZ = 10.0;
constexpr double ObstacleY = 500.0;
constexpr double ObstacleHalf = 150.0;
constexpr double ObstacleHalfZ = 100.0;
constexpr double HeightSlack = 25.0; // cm(navmesh 높이 근사)
const Vec3d VolumeCenter(700.0, 0.0, 0.0);
const Vec3d VolumeScale(19.0, 12.0, 3.0);
constexpr const char* MissingValuesInfo =
    "Query [{Query}] is missing values for context [{Context}], skipping test "
    "{Option}:{Test} [{TestName}]";

// 큰 agent 고르기 context다(값 없이 navigationData만 — 12.3절).
Result<UniquePtr<EnvQueryRuntimeContext>> MakeNavigationContext(Allocator& allocator) noexcept {
    NavAgentProperties agent;
    agent.radius = 34.0f;
    agent.height = 144.0f;
    auto made = UniquePtr<EnvQueryNavigationDataRuntimeContext>::TryMake(allocator, agent);
    if (!made) {
        return Result<UniquePtr<EnvQueryRuntimeContext>>::Failure(made.Error());
    }

    return Result<UniquePtr<EnvQueryRuntimeContext>>::Success(
        UniquePtr<EnvQueryRuntimeContext>(Move(made.Value())));
}

struct NavigationContextRegistration {
    NavigationContextRegistration() noexcept
        : registered(RegisterEnvQueryContext(GeneratedType<ai_fixture::TestEqsContext>::Id(),
                                             &MakeNavigationContext)
                         .IsOk()) {
    }

    ~NavigationContextRegistration() {
        if (registered) {
            (void)UnregisterEnvQueryContext(GeneratedType<ai_fixture::TestEqsContext>::Id());
        }
    }

    bool registered = false;
};

template <class T>
T* AddTestNode(EqsScene& scene, ObjectHandle query, ObjectHandle option) noexcept {
    const ObjectHandle test = scene.Node<T>(query);
    const bool added = asset_test::WithBorrow<EnvQueryOption>(
        scene.registry, option, [&](EnvQueryOption& value) noexcept {
            return scene.registry.AddReference(scene.access, option, value.tests, test).IsOk();
        });
    return added ? scene.Get<T>(test) : nullptr;
}

// 윗면 z 0인 바닥 판(center xy, 반 크기)이다.
bool AddSlab(World& world, double x, double y, double halfX, double halfY, double halfZ = SlabHalfZ,
             double top = 0.0) noexcept {
    auto slab = world.SpawnActor<Actor>();
    if (!slab) {
        return false;
    }

    auto box = world.AddComponent<BoxComponent>(slab.Value());
    if (!box) {
        return false;
    }

    auto placed = world.With<BoxComponent>(box.Value(), [&](BoxComponent& value) noexcept {
        return value.SetBoxExtent(Vec3d(halfX, halfY, halfZ)).IsOk() &&
               value.SetRelativeLocation(Vec3d(x, y, top - halfZ)).IsOk();
    });
    auto rooted = world.With<Actor>(slab.Value(), [&](Actor& actor) noexcept {
        return actor.SetRootComponent(box.Value()).IsOk();
    });
    return placed && placed.Value() && rooted && rooted.Value();
}

struct Scene {
    Scene() noexcept : world(true) {
        ResetClock(0.0);
        ready = contexts.registered && world.Start().IsOk() && Build();
        if (ready) {
            owner = world.ActorAt(Vec3d(-500.0, -500.0, 0.0));
        }
    }

    bool Build() noexcept {
        World& current = world.Current();
        NavigationWorldSubsystem* navigation = current.GetSubsystem<NavigationWorldSubsystem>();
        if (navigation == nullptr) {
            return false;
        }

        const double islandCenter = (IslandMinX + IslandMaxX) * 0.5;
        const double islandHalf = (IslandMaxX - IslandMinX) * 0.5;
        auto volume = current.SpawnActor<NavMeshBoundsVolume>(
            SpawnParams::At(Transform(Quatd::Identity(), VolumeCenter, VolumeScale)));
        return AddSlab(current, 0.0, 0.0, FloorHalf, FloorHalf) &&
               AddSlab(current, islandCenter, 0.0, islandHalf, IslandHalfY) &&
               AddSlab(current, 0.0, ObstacleY, ObstacleHalf, ObstacleHalf, ObstacleHalfZ,
                       2.0 * ObstacleHalfZ) &&
               volume && navigation->Rebuild().IsOk();
    }

    template <class T, class Setup>
    ObjectHandle Query(uint64 id, Setup&& setup) noexcept {
        const ObjectHandle query = scene.Query(id);
        const ObjectHandle generator = scene.Node<T>(query);
        T* data = scene.Get<T>(generator);
        if (data == nullptr) {
            return {};
        }

        setup(*data);
        option = scene.AddOption(query, generator);
        return option.IsNull() ? ObjectHandle() : query;
    }

    // 점 생성기 질의다(시험은 option에 붙인다).
    ObjectHandle PointsQuery(uint64 id, Span<const Vec3d> points) noexcept {
        const ObjectHandle query = scene.Query(id);
        option = scene.AddOption(query, scene.Points(query, points));
        return option.IsNull() ? ObjectHandle() : query;
    }

    SharedPtr<EnvQueryResult> Run(ObjectHandle query) noexcept {
        auto built = scene.BuildQuery(query);
        return built ? world.RunInstant(built.Value(), owner, EnvQueryRunMode::AllMatching)
                     : SharedPtr<EnvQueryResult>();
    }

    Array<Vec3d> Locations(const EnvQueryResult& result) noexcept {
        Array<Vec3d> out(world.allocator);
        for (usize index = 0; index < result.items.Size(); ++index) {
            (void)out.TryPushBack(result.ItemAsLocation(world.Current(), index));
        }

        return out;
    }

    ai_bt_test::TreeLogs logs;
    LogInstallScope installed{logs.logs};
    NavigationContextRegistration contexts;
    EqsScene scene;
    EqsWorld world;
    ObjectHandle owner;
    ObjectHandle option;
    bool ready = false;
};

bool Has(const Array<Vec3d>& points, double x, double y) noexcept {
    for (const Vec3d& point : points) {
        if (math::Abs(point.x - x) < 1.0 && math::Abs(point.y - y) < 1.0) {
            return true;
        }
    }

    return false;
}

} // namespace

TEST(Eqs_ProjectedPointsNavProjection) {
    Scene s;
    REQUIRE(s.ready);

    // 5 × 5 grid(간격 200) 중심 querier (0, −900, 50): y < −966(깎인 바닥 끝) 두 줄이 빠진다.
    s.owner = s.world.ActorAt(Vec3d(0.0, -900.0, 50.0));
    auto projected = s.Run(s.Query<EnvQueryGeneratorSimpleGrid>(1, [](auto& data) {
        data.gridSize.defaultValue = 400.0f;
        data.spaceBetween.defaultValue = 200.0f;
    }));
    REQUIRE(projected);
    Array<Vec3d> kept = s.Locations(*projected);
    CHECK(kept.Size() == 15u);
    for (const Vec3d& point : kept) {
        CHECK(point.y > -1000.0);
        CHECK(math::Abs(point.z) < HeightSlack);
    }

    auto lifted = s.Run(s.Query<EnvQueryGeneratorSimpleGrid>(2, [](auto& data) {
        data.gridSize.defaultValue = 400.0f;
        data.spaceBetween.defaultValue = 200.0f;
        data.projectionData.postProjectionVerticalOffset = 30.0f;
    }));
    REQUIRE(lifted);
    for (const Vec3d& point : s.Locations(*lifted)) {
        CHECK(math::Abs(point.z - 30.0) < HeightSlack);
    }

    // None은 그대로다(25점, z 50).
    auto untouched = s.Run(s.Query<EnvQueryGeneratorSimpleGrid>(3, [](auto& data) {
        data.gridSize.defaultValue = 400.0f;
        data.spaceBetween.defaultValue = 200.0f;
        data.projectionData.traceMode = EnvQueryTrace::None;
    }));
    REQUIRE(untouched);
    CHECK(untouched->items.Size() == 25u);
    CHECK(Near(s.Locations(*untouched)[0].z, 50.0));

    // 위 투영 거리만 크면 질의 중심이 올라가 바닥이 범위 밖이다(projectUp 2000, projectDown 0 —
    // 중심 z 1050, 반 높이 1000: 50 아래는 닿지 않는다).
    auto above = s.Run(s.Query<EnvQueryGeneratorSimpleGrid>(4, [](auto& data) {
        data.gridSize.defaultValue = 400.0f;
        data.spaceBetween.defaultValue = 200.0f;
        data.projectionData.projectUp = 2000.0f;
        data.projectionData.projectDown = 0.0f;
    }));
    REQUIRE(above);
    CHECK(above->items.Size() == 0u);
}

TEST(Eqs_OnCircleNavTrace) {
    Scene s;
    REQUIRE(s.ready);
    s.owner = s.world.ActorAt(Vec3d(0.0, 0.0, 0.0));

    // 네 점(600, 0)·(0, 600)·(−600, 0)·(0, −600): (0, 600)은 장애물 구멍 안이라 막힌 자리로 온다.
    auto traced = s.Run(s.Query<EnvQueryGeneratorOnCircle>(10, [](auto& data) {
        data.circleRadius.defaultValue = 600.0f;
        data.pointOnCircleSpacingMethod = EnvQueryPointSpacingMethod::ByNumberOfPoints;
        data.numberOfPoints.defaultValue = 4;
    }));
    REQUIRE(traced);
    Array<Vec3d> points = s.Locations(*traced);
    REQUIRE(points.Size() == 4u);
    CHECK(Has(points, 600.0, 0.0));
    CHECK(Has(points, -600.0, 0.0));
    CHECK(Has(points, 0.0, -600.0));
    bool blocked = false;
    for (const Vec3d& point : points) {
        blocked =
            blocked || (math::Abs(point.x) < 1.0 && point.y > ObstacleY - ObstacleHalf - 60.0 &&
                        point.y < ObstacleY - ObstacleHalf);
    }

    CHECK(blocked);

    // 중심이 navmesh 밖이면(위로 5000) 막히지 않아 그대로다(UE BatchRaycast — 시작 다각형 없음).
    auto floating = s.Run(s.Query<EnvQueryGeneratorOnCircle>(11, [](auto& data) {
        data.circleRadius.defaultValue = 600.0f;
        data.pointOnCircleSpacingMethod = EnvQueryPointSpacingMethod::ByNumberOfPoints;
        data.numberOfPoints.defaultValue = 4;
        data.circleCenterZOffset.defaultValue = 5000.0f;
        data.projectionData.traceMode = EnvQueryTrace::None;
    }));
    REQUIRE(floating);
    Array<Vec3d> loose = s.Locations(*floating);
    REQUIRE(loose.Size() == 4u);
    CHECK(Has(loose, 0.0, 600.0));

    // trace None은 구멍 안 점을 그대로 둔다(투영도 끄면).
    auto plain = s.Run(s.Query<EnvQueryGeneratorOnCircle>(12, [](auto& data) {
        data.circleRadius.defaultValue = 600.0f;
        data.pointOnCircleSpacingMethod = EnvQueryPointSpacingMethod::ByNumberOfPoints;
        data.numberOfPoints.defaultValue = 4;
        data.traceData.traceMode = EnvQueryTrace::None;
        data.projectionData.traceMode = EnvQueryTrace::None;
    }));
    REQUIRE(plain);
    CHECK(Has(s.Locations(*plain), 0.0, 600.0));
}

TEST(Eqs_PathingGrid) {
    Scene s;
    REQUIRE(s.ready);
    s.owner = s.world.ActorAt(Vec3d(800.0, 0.0, 0.0));

    auto grid = s.Run(s.Query<EnvQueryGeneratorSimpleGrid>(20, [](auto& data) {
        data.gridSize.defaultValue = 1000.0f;
        data.spaceBetween.defaultValue = 200.0f;
    }));
    auto pathing = s.Run(s.Query<EnvQueryGeneratorPathingGrid>(
        21, [](auto& data) { data.spaceBetween.defaultValue = 200.0f; }));
    REQUIRE(grid);
    REQUIRE(pathing);
    // SimpleGrid는 섬 B 점(x ≥ 1400)도 투영한다. PathingGrid는 이어지지 않은 섬 점을 뺀다.
    bool island = false;
    for (const Vec3d& point : s.Locations(*grid)) {
        island = island || point.x > IslandMinX;
    }

    CHECK(island);
    CHECK(pathing->items.Size() > 0u);
    CHECK(pathing->items.Size() < grid->items.Size());
    for (const Vec3d& point : s.Locations(*pathing)) {
        CHECK(point.x < FloorHalf);
    }

    // 배율이 작으면 검색 거리가 짧아 더 빠진다.
    auto shortScan = s.Run(s.Query<EnvQueryGeneratorPathingGrid>(22, [](auto& data) {
        data.spaceBetween.defaultValue = 200.0f;
        data.scanRangeMultiplier.defaultValue = 0.3f;
    }));
    REQUIRE(shortScan);
    CHECK(shortScan->items.Size() < pathing->items.Size());
}

TEST(Eqs_PathfindingTest) {
    Scene s;
    REQUIRE(s.ready);
    // querier (−500, −500): 같은 바닥 (500, −500)은 1000, (−500, 0)은 500, 섬 B (1900, 0)은 닿지
    // 않고, 장애물 위 (0, 500)은 navmesh 밖이다.
    const Vec3d points[] = {Vec3d(500.0, -500.0, 0.0), Vec3d(-500.0, 0.0, 0.0),
                            Vec3d(1900.0, 0.0, 0.0), Vec3d(0.0, ObstacleY, 0.0)};

    // PathExist(bool, 바라는 값 참): 닿는 둘만 남는다. 방향을 바꿔도 같다.
    for (int direction = 0; direction < 2; ++direction) {
        const ObjectHandle query =
            s.PointsQuery(30 + static_cast<uint64>(direction), Span<const Vec3d>(points, 4));
        auto* test = AddTestNode<EnvQueryTestPathfinding>(s.scene, query, s.option);
        REQUIRE(test != nullptr);
        test->pathFromContext.defaultValue = direction == 0;
        auto exist = s.Run(query);
        REQUIRE(exist);
        Array<Vec3d> kept = s.Locations(*exist);
        CHECK(kept.Size() == 2u);
        CHECK(Has(kept, 500.0, -500.0));
        CHECK(Has(kept, -500.0, 0.0));
    }

    // PathLength 범위 [900, 1100]: 1000인 점만, 닿지 않는 점은 Failed(skipUnreachable).
    const ObjectHandle lengthQuery = s.PointsQuery(32, Span<const Vec3d>(points, 4));
    auto* length = AddTestNode<EnvQueryTestPathfinding>(s.scene, lengthQuery, s.option);
    REQUIRE(length != nullptr);
    length->testMode = EnvTestPathfinding::PathLength;
    length->testPurpose = EnvTestPurpose::Filter;
    length->floatValueMin.defaultValue = 900.0f;
    length->floatValueMax.defaultValue = 1100.0f;
    auto measured = s.Run(lengthQuery);
    REQUIRE(measured);
    REQUIRE(measured->items.Size() == 1u);
    CHECK(Has(s.Locations(*measured), 500.0, -500.0));

    // NavigationData context로 agent를 고르면 값 없는 준비가 Info 없이 된다(12.3절).
    const ObjectHandle overrideQuery = s.PointsQuery(33, Span<const Vec3d>(points, 4));
    auto* chosen = AddTestNode<EnvQueryTestPathfinding>(s.scene, overrideQuery, s.option);
    REQUIRE(chosen != nullptr);
    chosen->navDataOverrideContext = GeneratedType<ai_fixture::TestEqsContext>::Id();
    auto overridden = s.Run(overrideQuery);
    REQUIRE(overridden);
    CHECK(overridden->items.Size() == 2u);
    CHECK(s.logs.Count(LogLevel::Info, MissingValuesInfo) == 0);
}

TEST(Eqs_PathfindingBatchTest) {
    Scene s;
    REQUIRE(s.ready);
    const Vec3d points[] = {Vec3d(500.0, -500.0, 0.0), Vec3d(-500.0, 0.0, 0.0),
                            Vec3d(1900.0, 0.0, 0.0), Vec3d(0.0, ObstacleY, 0.0)};

    const ObjectHandle existQuery = s.PointsQuery(40, Span<const Vec3d>(points, 4));
    REQUIRE(AddTestNode<EnvQueryTestPathfindingBatch>(s.scene, existQuery, s.option) != nullptr);
    auto exist = s.Run(existQuery);
    REQUIRE(exist);
    Array<Vec3d> kept = s.Locations(*exist);
    CHECK(kept.Size() == 2u);
    CHECK(Has(kept, 500.0, -500.0));
    CHECK(Has(kept, -500.0, 0.0));

    // PathLength: node 거리 + 마지막 구간은 직선 이상이고 portal 가운데를 돌아 조금 길다.
    const ObjectHandle lengthQuery = s.PointsQuery(41, Span<const Vec3d>(points, 4));
    auto* length = AddTestNode<EnvQueryTestPathfindingBatch>(s.scene, lengthQuery, s.option);
    REQUIRE(length != nullptr);
    length->testMode = EnvTestPathfinding::PathLength;
    length->testPurpose = EnvTestPurpose::Filter;
    length->floatValueMin.defaultValue = 999.0f;
    length->floatValueMax.defaultValue = 1600.0f;
    auto measured = s.Run(lengthQuery);
    REQUIRE(measured);
    REQUIRE(measured->items.Size() == 1u);
    CHECK(Has(s.Locations(*measured), 500.0, -500.0));
}

TEST(Eqs_ProjectTestNavigation) {
    Scene s;
    REQUIRE(s.ready);
    // 바닥 위 50의 점은 투영되고(값이 바닥 + 20으로 바뀜), 바닥 밖 점은 빠진다.
    const Vec3d points[] = {Vec3d(200.0, -200.0, 50.0), Vec3d(5000.0, 0.0, 0.0)};
    const ObjectHandle query = s.PointsQuery(50, Span<const Vec3d>(points, 2));
    auto* project = AddTestNode<EnvQueryTestProject>(s.scene, query, s.option);
    REQUIRE(project != nullptr);
    project->projectionData.postProjectionVerticalOffset = 20.0f;
    auto result = s.Run(query);
    REQUIRE(result);
    REQUIRE(result->items.Size() == 1u);
    const Vec3d moved = s.Locations(*result)[0];
    CHECK(math::Abs(moved.x - 200.0) < 1.0 && math::Abs(moved.y + 200.0) < 1.0);
    CHECK(math::Abs(moved.z - 20.0) < HeightSlack);

    // 바라는 값 거짓이면 투영 안 되는 점만 남는다.
    const ObjectHandle inverse = s.PointsQuery(51, Span<const Vec3d>(points, 2));
    auto* negated = AddTestNode<EnvQueryTestProject>(s.scene, inverse, s.option);
    REQUIRE(negated != nullptr);
    negated->boolValue.defaultValue = false;
    auto outside = s.Run(inverse);
    REQUIRE(outside);
    REQUIRE(outside->items.Size() == 1u);
    CHECK(Has(s.Locations(*outside), 5000.0, 0.0));
}

} // namespace rocks::eqs_test::navigation_file
