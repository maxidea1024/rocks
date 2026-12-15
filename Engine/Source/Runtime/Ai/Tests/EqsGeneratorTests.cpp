#include <Ai/Tests/EqsTestSupport.h>

#include <Ai/Eqs/Contexts/EnvQueryContextItem.generated.h>
#include <Ai/Eqs/Contexts/EnvQueryContextItem.h>
#include <Ai/Eqs/Contexts/EnvQueryContextQuerier.generated.h>
#include <Ai/Eqs/Contexts/EnvQueryContextQuerier.h>
#include <Ai/Eqs/Contexts/EnvQueryContextRegistry.h>
#include <Ai/Eqs/EnvQueryContextData.h>
#include <AiTestFixtures/TestEqsContext.generated.h>
#include <AiTestFixtures/TestEqsContext.h>
#include <Ai/Eqs/EnvNamedValue.generated.h>
#include <Ai/Eqs/Generators/EnvQueryGeneratorActorsOfClass.generated.h>
#include <Ai/Eqs/Generators/EnvQueryGeneratorActorsOfClass.h>
#include <Ai/Eqs/Generators/EnvQueryGeneratorComposite.generated.h>
#include <Ai/Eqs/Generators/EnvQueryGeneratorComposite.h>
#include <Ai/Eqs/Generators/EnvQueryGeneratorCone.generated.h>
#include <Ai/Eqs/Generators/EnvQueryGeneratorCone.h>
#include <Ai/Eqs/Generators/EnvQueryGeneratorCurrentLocation.generated.h>
#include <Ai/Eqs/Generators/EnvQueryGeneratorCurrentLocation.h>
#include <Ai/Eqs/Generators/EnvQueryGeneratorDonut.generated.h>
#include <Ai/Eqs/Generators/EnvQueryGeneratorDonut.h>
#include <Ai/Eqs/Generators/EnvQueryGeneratorOnCircle.generated.h>
#include <Ai/Eqs/Generators/EnvQueryGeneratorOnCircle.h>
#include <Ai/Eqs/Generators/EnvQueryGeneratorProjectedPoints.generated.h>
#include <Ai/Eqs/Generators/EnvQueryGeneratorSimpleGrid.generated.h>
#include <Ai/Eqs/Generators/EnvQueryGeneratorSimpleGrid.h>
#include <Ai/Eqs/EnvQueryTestDistance.generated.h>
#include <Ai/Eqs/EnvQueryTestDistance.h>
#include <Ai/Eqs/EnvQueryTestDot.generated.h>
#include <Ai/Eqs/EnvQueryTestDot.h>
#include <Gameplay/Ai/AiController.generated.h>
#include <Gameplay/Ai/AiController.h>
#include <Gameplay/Controller.generated.h>
#include <TestSupport/Test.h>

// AI8a2 생성기·시험 노드 시험이다(Docs/Design/AiRuntime 11.10·11.11·11.17절). 기대값은 UE 식으로
// 손계산한 golden이다. 시험 없는 질의의 결과는 점수가 모두 0이라 나중에 만든 item이 앞이므로, 만든
// 차례는 dataOffset으로 되찾는다.
namespace rocks::eqs_test::generator_file {

namespace {

constexpr double Loose = 1.0e-3;

bool Close(const Vec3d& value, const Vec3d& expected) noexcept {
    return math::Abs(value.x - expected.x) <= Loose && math::Abs(value.y - expected.y) <= Loose &&
           math::Abs(value.z - expected.z) <= Loose;
}

constexpr const char* DirectionWarning =
    "OnCircle generator failed to calc direction in {Query}. Using querier facing.";
constexpr const char* SpaceError =
    "Query [{Query}]: Zero or negative SpaceBetween values are not supported";
constexpr const char* OverflowError =
    "Query [{Query}]: attempting to generate {Count} items. That's way more than expected or "
    "supported. Please review the query's config.";
constexpr const char* ConeError =
    "Query [{Query}]: Cone generator needs a positive aligned points distance";
constexpr const char* CompositeError =
    "Query [{Query}] composite generator [{Node}] children produce different item types ({First}, "
    "{Second})";

// 시험 context: (0, 0, 0)과 (0, 1000, 0) 두 점이다.
class GeneratorTestContextRuntime final : public EnvQueryRuntimeContext {
public:
    void ProvideContext(EnvQueryInstance& query, EnvQueryContextData& out) const noexcept override {
        (void)query;
        const Vec3d centers[] = {Vec3d(0.0, 0.0, 0.0), Vec3d(0.0, 1000.0, 0.0)};
        (void)EnvQueryItemTypePoint::SetContextHelper(out, Span<const Vec3d>(centers, 2));
    }
};

Result<UniquePtr<EnvQueryRuntimeContext>> MakeGeneratorTestContext(Allocator& allocator) noexcept {
    auto made = UniquePtr<GeneratorTestContextRuntime>::TryMake(allocator);
    if (!made) {
        return Result<UniquePtr<EnvQueryRuntimeContext>>::Failure(made.Error());
    }

    return Result<UniquePtr<EnvQueryRuntimeContext>>::Success(
        UniquePtr<EnvQueryRuntimeContext>(Move(made.Value())));
}

// 시험 동안 시험 context를 전역 표에 넣는다(실패해도 끝에 뺀다).
struct GeneratorContextRegistration {
    GeneratorContextRegistration() noexcept
        : registered(RegisterEnvQueryContext(GeneratedType<ai_fixture::TestEqsContext>::Id(),
                                             &MakeGeneratorTestContext)
                         .IsOk()) {
    }

    ~GeneratorContextRegistration() {
        if (registered) {
            (void)UnregisterEnvQueryContext(GeneratedType<ai_fixture::TestEqsContext>::Id());
        }
    }

    bool registered = false;
};

bool Contains(const Array<Vec3d>& points, const Vec3d& expected) noexcept {
    for (const Vec3d& point : points) {
        if (Close(point, expected)) {
            return true;
        }
    }

    return false;
}

// 시험 하나를 option에 더한다.
template <class T>
T* AddTestNode(EqsScene& scene, ObjectHandle query, ObjectHandle option) noexcept {
    const ObjectHandle test = scene.Node<T>(query);
    const bool added = asset_test::WithBorrow<EnvQueryOption>(
        scene.registry, option, [&](EnvQueryOption& value) noexcept {
            return scene.registry.AddReference(scene.access, option, value.tests, test).IsOk();
        });
    return added ? scene.Get<T>(test) : nullptr;
}

struct Scene {
    Scene() noexcept {
        ResetClock(0.0);
        ready = scene.registered && world.Start().IsOk();
        if (ready) {
            owner = world.ActorAt(Vec3d(0.0, 0.0, 0.0));
        }
    }

    // generator 하나의 질의를 만든다.
    template <class T, class Setup>
    ObjectHandle Query(uint64 id, Setup&& setup) noexcept {
        const ObjectHandle query = scene.Query(id);
        const ObjectHandle generator = scene.Node<T>(query);
        T* data = scene.Get<T>(generator);
        if (data == nullptr) {
            return {};
        }

        setup(*data);
        return scene.AddOption(query, generator).IsNull() ? ObjectHandle() : query;
    }

    SharedPtr<EnvQueryResult> Run(ObjectHandle query, ObjectHandle by) noexcept {
        auto built = scene.BuildQuery(query);
        return built ? world.RunInstant(built.Value(), by, EnvQueryRunMode::AllMatching)
                     : SharedPtr<EnvQueryResult>();
    }

    SharedPtr<EnvQueryResult> Run(ObjectHandle query) noexcept {
        return Run(query, owner);
    }

    // 만든 차례(dataOffset)의 item 점수다.
    Array<float> ScoresInOrder(const EnvQueryResult& result) noexcept {
        Array<usize> order(world.allocator);
        for (usize index = 0; index < result.items.Size(); ++index) {
            (void)order.TryPushBack(index);
        }

        order.Sort([&](usize a, usize b) noexcept {
            return result.items[a].dataOffset < result.items[b].dataOffset;
        });
        Array<float> scores(world.allocator);
        for (const usize index : order) {
            (void)scores.TryPushBack(result.items[index].score);
        }

        return scores;
    }

    // 만든 차례(dataOffset)의 item 위치다.
    Array<Vec3d> Generated(const EnvQueryResult& result) noexcept {
        Array<usize> order(world.allocator);
        for (usize index = 0; index < result.items.Size(); ++index) {
            (void)order.TryPushBack(index);
        }

        order.Sort([&](usize a, usize b) noexcept {
            return result.items[a].dataOffset < result.items[b].dataOffset;
        });
        Array<Vec3d> locations(world.allocator);
        for (const usize index : order) {
            (void)locations.TryPushBack(result.ItemAsLocation(world.Current(), index));
        }

        return locations;
    }

    ai_bt_test::TreeLogs logs;
    LogInstallScope installed{logs.logs};
    EqsScene scene;
    EqsWorld world;
    ObjectHandle owner;
    bool ready = false;
};

} // namespace

TEST(Eqs_GeneratorCurrentLocation) {
    Scene s;
    REQUIRE(s.ready);
    const ObjectHandle query =
        s.Query<EnvQueryGeneratorCurrentLocation>(1, [](EnvQueryGeneratorCurrentLocation&) {});
    const ObjectHandle placed = s.world.ActorAt(Vec3d(10.0, 20.0, 30.0));
    auto result = s.Run(query, placed);
    REQUIRE(result);
    REQUIRE(result->items.Size() == 1);
    CHECK(ItemAt(s.world, *result, 0) == Vec3d(10.0, 20.0, 30.0));
}

TEST(Eqs_GeneratorSimpleGrid) {
    Scene s;
    REQUIRE(s.ready);
    // 기본 반 변 500·간격 100: 한 변 11점, 첫 점 (500, 500), 끝 점 (-500, -500).
    auto result = s.Run(s.Query<EnvQueryGeneratorSimpleGrid>(10, [](auto&) {}));
    REQUIRE(result);
    REQUIRE(result->items.Size() == 121);
    const Array<Vec3d> points = s.Generated(*result);
    CHECK(Close(points[0], Vec3d(500.0, 500.0, 0.0)));
    CHECK(Close(points[1], Vec3d(500.0, 400.0, 0.0)));
    CHECK(Close(points[11], Vec3d(400.0, 500.0, 0.0)));
    CHECK(Close(points[120], Vec3d(-500.0, -500.0, 0.0)));

    // 간격 0은 Error 뒤 생성하지 않고, 너무 많은 점도 Error다.
    auto empty = s.Run(s.Query<EnvQueryGeneratorSimpleGrid>(
        11, [](EnvQueryGeneratorSimpleGrid& data) { data.spaceBetween.defaultValue = 0.0f; }));
    REQUIRE(empty);
    CHECK(empty->Status() == EnvQueryStatus::Failed);
    CHECK(s.logs.Count(LogLevel::Error, SpaceError) == 1);
    auto huge =
        s.Run(s.Query<EnvQueryGeneratorSimpleGrid>(12, [](EnvQueryGeneratorSimpleGrid& data) {
            data.gridSize.defaultValue = 1.0e6f;
            data.spaceBetween.defaultValue = 1.0f;
        }));
    REQUIRE(huge);
    CHECK(huge->Status() == EnvQueryStatus::Failed);
    CHECK(s.logs.Count(LogLevel::Error, OverflowError) == 1);
}

TEST(Eqs_GeneratorOnCircle) {
    Scene s;
    REQUIRE(s.ready);
    // 기본: 반지름 1000, 간격 50 — 단계 ceil(6283.19/50)+1 = 127, 각 간격 360/126, 시작은 -X.
    auto full = s.Run(s.Query<EnvQueryGeneratorOnCircle>(20, [](auto&) {}));
    REQUIRE(full);
    REQUIRE(full->items.Size() == 127);
    const Array<Vec3d> ring = s.Generated(*full);
    CHECK(Close(ring[0], Vec3d(-1000.0, 0.0, 0.0)));
    CHECK(Close(ring[63], Vec3d(1000.0, 0.0, 0.0)));
    CHECK(Close(ring[126], Vec3d(-1000.0, 0.0, 0.0)));

    // 점 수 4: -X에서 90도씩.
    auto four = s.Run(s.Query<EnvQueryGeneratorOnCircle>(21, [](EnvQueryGeneratorOnCircle& data) {
        data.pointOnCircleSpacingMethod = EnvQueryPointSpacingMethod::ByNumberOfPoints;
        data.numberOfPoints.defaultValue = 4;
        data.circleCenterZOffset.defaultValue = 100.0f;
    }));
    REQUIRE(four);
    const Array<Vec3d> square = s.Generated(*four);
    REQUIRE(square.Size() == 4);
    CHECK(Close(square[0], Vec3d(-1000.0, 0.0, 100.0)));
    CHECK(Close(square[1], Vec3d(0.0, -1000.0, 100.0)));
    CHECK(Close(square[2], Vec3d(1000.0, 0.0, 100.0)));
    CHECK(Close(square[3], Vec3d(0.0, 1000.0, 100.0)));

    // 호 90도·3점, querier 회전 방향(+X), offset 90: 45·75·105도.
    auto arc = s.Run(s.Query<EnvQueryGeneratorOnCircle>(22, [](EnvQueryGeneratorOnCircle& data) {
        data.pointOnCircleSpacingMethod = EnvQueryPointSpacingMethod::ByNumberOfPoints;
        data.numberOfPoints.defaultValue = 3;
        data.arcAngle.defaultValue = 90.0f;
        data.defineArc = true;
        data.arcDirection.mode = EnvDirectionMode::Rotation;
        data.arcDirectionOffsetDegrees.defaultValue = 90.0f;
    }));
    REQUIRE(arc);
    const Array<Vec3d> bent = s.Generated(*arc);
    REQUIRE(bent.Size() == 3);
    const double angles[] = {45.0, 75.0, 105.0};
    for (usize index = 0; index < 3; ++index) {
        const double radians = math::DegreesToRadians(angles[index]);
        CHECK(Close(bent[index],
                    Vec3d(1000.0 * math::Cos(radians), 1000.0 * math::Sin(radians), 0.0)));
    }

    // 방향 context를 준비하지 못하면 Warning 뒤 querier 앞 방향이다.
    auto fallback =
        s.Run(s.Query<EnvQueryGeneratorOnCircle>(23, [](EnvQueryGeneratorOnCircle& data) {
            data.pointOnCircleSpacingMethod = EnvQueryPointSpacingMethod::ByNumberOfPoints;
            data.numberOfPoints.defaultValue = 2;
            data.arcAngle.defaultValue = 90.0f;
            data.defineArc = true;
            data.arcDirection.lineTo = Guid{};
        }));
    REQUIRE(fallback);
    CHECK(fallback->items.Size() == 2);
    CHECK(s.logs.Count(LogLevel::Warning, DirectionWarning) == 1);

    // 호 각 0·360 초과는 생성하지 않는다.
    auto none = s.Run(s.Query<EnvQueryGeneratorOnCircle>(
        24, [](EnvQueryGeneratorOnCircle& data) { data.arcAngle.defaultValue = 400.0f; }));
    REQUIRE(none);
    CHECK(none->Status() == EnvQueryStatus::Failed);
}

TEST(Eqs_GeneratorDonut) {
    Scene s;
    REQUIRE(s.ready);
    // 기본: 고리 300·650·1000, 고리마다 8점, 바퀴살 모양(section 먼저, 고리 나중).
    auto spokes = s.Run(s.Query<EnvQueryGeneratorDonut>(30, [](auto&) {}));
    REQUIRE(spokes);
    const Array<Vec3d> wheel = s.Generated(*spokes);
    REQUIRE(wheel.Size() == 24);
    CHECK(Close(wheel[0], Vec3d(300.0, 0.0, 0.0)));
    CHECK(Close(wheel[1], Vec3d(650.0, 0.0, 0.0)));
    CHECK(Close(wheel[2], Vec3d(1000.0, 0.0, 0.0)));
    const double diagonal = math::Sqrt(0.5);
    CHECK(Close(wheel[3], Vec3d(300.0 * diagonal, 300.0 * diagonal, 0.0)));

    // 나선: 고리마다 15도씩 더 돈다 — 둘째 고리 첫 점은 15도.
    auto spiral = s.Run(s.Query<EnvQueryGeneratorDonut>(
        31, [](EnvQueryGeneratorDonut& data) { data.useSpiralPattern = true; }));
    REQUIRE(spiral);
    const Array<Vec3d> turned = s.Generated(*spiral);
    REQUIRE(turned.Size() == 24);
    const double fifteen = math::DegreesToRadians(15.0);
    CHECK(Close(turned[8], Vec3d(650.0 * math::Cos(fifteen), 650.0 * math::Sin(fifteen), 0.0)));

    // 간격 500: 고리마다 ceil(둘레/500)+1 — 5·10·14점.
    auto spaced = s.Run(s.Query<EnvQueryGeneratorDonut>(32, [](EnvQueryGeneratorDonut& data) {
        data.pointOnRingSpacingMethod = EnvQueryPointSpacingMethod::BySpaceBetween;
        data.spaceBetweenPoints.defaultValue = 500.0f;
    }));
    REQUIRE(spaced);
    const Array<Vec3d> rings = s.Generated(*spaced);
    REQUIRE(rings.Size() == 29);
    CHECK(Close(rings[5], Vec3d(650.0, 0.0, 0.0)));

    // 호 90: UE는 각 범위를 호 전체로 비교해 0·45·90·270·315도가 남는다(5 × 3).
    auto arc = s.Run(s.Query<EnvQueryGeneratorDonut>(33, [](EnvQueryGeneratorDonut& data) {
        data.defineArc = true;
        data.arcAngle.defaultValue = 90.0f;
    }));
    REQUIRE(arc);
    CHECK(arc->items.Size() == 15);

    auto broken = s.Run(s.Query<EnvQueryGeneratorDonut>(
        34, [](EnvQueryGeneratorDonut& data) { data.innerRadius.defaultValue = 2000.0f; }));
    REQUIRE(broken);
    CHECK(broken->Status() == EnvQueryStatus::Failed);
}

TEST(Eqs_GeneratorCone) {
    Scene s;
    REQUIRE(s.ready);
    // 기본: 90도·10도 간격 → -45..35 아홉 각, 각마다 10점(100 간격, 1000까지).
    auto cone = s.Run(s.Query<EnvQueryGeneratorCone>(40, [](auto&) {}));
    REQUIRE(cone);
    const Array<Vec3d> points = s.Generated(*cone);
    REQUIRE(points.Size() == 90);
    const double diagonal = 100.0 * math::Sqrt(0.5);
    CHECK(Close(points[0], Vec3d(diagonal, -diagonal, 0.0)));
    CHECK(Close(points[9], Vec3d(10.0 * diagonal, -10.0 * diagonal, 0.0)));

    auto withCenter = s.Run(s.Query<EnvQueryGeneratorCone>(
        41, [](EnvQueryGeneratorCone& data) { data.includeContextLocation = true; }));
    REQUIRE(withCenter);
    CHECK(withCenter->items.Size() == 91);

    // 각은 |값|을 359로 자른다: -179.5..179.5 서른여섯 각.
    auto wide = s.Run(s.Query<EnvQueryGeneratorCone>(
        42, [](EnvQueryGeneratorCone& data) { data.coneDegrees.defaultValue = -400.0f; }));
    REQUIRE(wide);
    CHECK(wide->items.Size() == 360);

    auto zero = s.Run(s.Query<EnvQueryGeneratorCone>(
        43, [](EnvQueryGeneratorCone& data) { data.alignedPointsDistance.defaultValue = 0.0f; }));
    REQUIRE(zero);
    CHECK(zero->Status() == EnvQueryStatus::Failed);
    CHECK(s.logs.Count(LogLevel::Error, ConeError) == 1);
}

TEST(Eqs_GeneratorActorsOfClass) {
    Scene s;
    REQUIRE(s.ready);
    // 기본 World Actor와 떨어진 곳에서 잰다.
    const ObjectHandle seeker = s.world.ActorAt(Vec3d(5000.0, 0.0, 0.0));
    const ObjectHandle near = s.world.ActorAt(Vec3d(5100.0, 0.0, 0.0));
    const ObjectHandle edge = s.world.ActorAt(Vec3d(5500.0, 0.0, 0.0));
    REQUIRE((!seeker.IsNull() && !near.IsNull() && !edge.IsNull()));
    const ObjectHandle query =
        s.Query<EnvQueryGeneratorActorsOfClass>(50, [](EnvQueryGeneratorActorsOfClass&) {});
    // 반경 500 미만(경계 제외): 자신과 near.
    auto inside = s.Run(query, seeker);
    REQUIRE(inside);
    CHECK(inside->items.Size() == 2);

    // 반경을 쓰지 않으면 World의 모든 Actor다.
    usize total = 0;
    s.world.Current().ForEachActor([&](ObjectHandle) noexcept { ++total; });
    auto everyone = s.Run(s.Query<EnvQueryGeneratorActorsOfClass>(
                              51,
                              [](EnvQueryGeneratorActorsOfClass& data) {
                                  data.generateOnlyActorsInRadius.defaultValue = false;
                              }),
                          seeker);
    REQUIRE(everyone);
    CHECK(everyone->items.Size() == total);

    // 클래스로 거른다.
    auto controller = s.world.Current().SpawnActor<AiController>();
    REQUIRE(controller);
    auto controllers = s.Run(s.Query<EnvQueryGeneratorActorsOfClass>(
                                 52,
                                 [](EnvQueryGeneratorActorsOfClass& data) {
                                     data.generateOnlyActorsInRadius.defaultValue = false;
                                     data.searchedActorClass = TypeIdOf<AiController>();
                                 }),
                             seeker);
    REQUIRE(controllers);
    REQUIRE(controllers->items.Size() == 1);
    CHECK(controllers->ItemAsActor(0) == controller.Value());

    // 파괴한 Actor는 빠진다.
    REQUIRE(s.world.Current().DestroyActor(near));
    auto after = s.Run(query, seeker);
    REQUIRE(after);
    CHECK(after->items.Size() == 1);

    // Actor가 아닌 클래스는 만들기 오류다.
    const ObjectHandle wrong =
        s.Query<EnvQueryGeneratorActorsOfClass>(53, [](EnvQueryGeneratorActorsOfClass& data) {
            data.searchedActorClass = TypeIdOf<EnvNamedValue>();
        });
    CHECK(s.scene.BuildQuery(wrong).Error() == ErrorCode::InvalidArgument);
}

TEST(Eqs_GeneratorComposite) {
    Scene s;
    REQUIRE(s.ready);
    auto addChild = [&](ObjectHandle composite, ObjectHandle child) noexcept {
        return asset_test::WithBorrow<EnvQueryGeneratorComposite>(
            s.scene.registry, composite, [&](EnvQueryGeneratorComposite& data) noexcept {
                return s.scene.registry
                    .AddReference(s.scene.access, composite, data.generators, child)
                    .IsOk();
            });
    };
    auto build = [&](uint64 id, bool mixed) noexcept {
        const ObjectHandle query = s.scene.Query(id);
        const ObjectHandle composite = s.scene.Node<EnvQueryGeneratorComposite>(query);
        const Vec3d points[] = {Vec3d(1.0, 2.0, 3.0)};
        (void)addChild(composite, s.scene.Points(query, Span<const Vec3d>(points, 1)));
        if (mixed) {
            (void)addChild(composite, s.scene.Node<EnvQueryGeneratorActorsOfClass>(query));
        } else {
            (void)addChild(composite, s.scene.Node<EnvQueryGeneratorCurrentLocation>(query));
        }

        (void)s.scene.AddOption(query, composite);
        return query;
    };

    auto both = s.Run(build(60, false));
    REQUIRE(both);
    CHECK(both->items.Size() == 2);
    // 다른 item 형식은 만들기 오류다(UE는 조용히 0개).
    CHECK(s.scene.BuildQuery(build(61, true)).Error() == ErrorCode::InvalidArgument);
    CHECK(s.logs.Count(LogLevel::Error, CompositeError) == 1);
    // 자식이 없으면 무효 생성기라 option이 빠진다.
    const ObjectHandle empty = s.scene.Query(62);
    (void)s.scene.AddOption(empty, s.scene.Node<EnvQueryGeneratorComposite>(empty));
    CHECK(s.scene.BuildQuery(empty).Error() == ErrorCode::InvalidArgument);
}

TEST(Eqs_TestDistance) {
    Scene s;
    REQUIRE(s.ready);
    const Vec3d points[] = {Vec3d(300.0, 400.0, 0.0), Vec3d(0.0, 0.0, 50.0),
                            Vec3d(100.0, 0.0, -20.0)};
    auto run = [&](uint64 id, EnvTestDistanceMode mode) noexcept {
        const ObjectHandle query = s.scene.Query(id);
        const ObjectHandle generator = s.scene.Points(query, Span<const Vec3d>(points, 3));
        s.scene.Get<ai_fixture::TestEqsGenerator>(generator)->normalization =
            EnvQueryResultNormalization::Unaltered;
        const ObjectHandle option = s.scene.AddOption(query, generator);
        const ObjectHandle test = s.scene.Node<EnvQueryTestDistance>(query);
        auto* data = s.scene.Get<EnvQueryTestDistance>(test);
        data->testMode = mode;
        data->testPurpose = EnvTestPurpose::Score;
        (void)asset_test::WithBorrow<EnvQueryOption>(
            s.scene.registry, option, [&](EnvQueryOption& value) noexcept {
                return s.scene.registry.AddReference(s.scene.access, option, value.tests, test)
                    .IsOk();
            });
        return s.Run(query);
    };
    auto score = [&](const EnvQueryResult& result, const Vec3d& at) noexcept {
        for (usize index = 0; index < result.items.Size(); ++index) {
            if (Close(result.ItemAsLocation(s.world.Current(), index), at)) {
                return result.items[index].score;
            }
        }

        return -1.0f;
    };

    // 3D: 500·50·102 → 0 기준 정규화 v/500.
    auto full = run(70, EnvTestDistanceMode::Distance3D);
    REQUIRE(full);
    CHECK(Near(score(*full, points[0]), 1.0));
    CHECK(Near(score(*full, points[1]), 0.1));
    CHECK(Near(score(*full, points[2]), math::Sqrt(10400.0) / 500.0));
    // 2D: 500·0·100.
    auto flat = run(71, EnvTestDistanceMode::Distance2D);
    REQUIRE(flat);
    CHECK(Near(score(*flat, points[1]), 0.0));
    CHECK(Near(score(*flat, points[2]), 0.2));
    // Z(context − item): 0·-50·20 → 범위 -50..20, 목표 20.
    auto height = run(72, EnvTestDistanceMode::DistanceZ);
    REQUIRE(height);
    CHECK(Near(score(*height, points[0]), 1.0 - 20.0 / 70.0));
    CHECK(Near(score(*height, points[1]), 0.0));
    CHECK(Near(score(*height, points[2]), 1.0));
    // |Z|: 0·50·20.
    auto absolute = run(73, EnvTestDistanceMode::DistanceAbsoluteZ);
    REQUIRE(absolute);
    CHECK(Near(score(*absolute, points[1]), 1.0));
    CHECK(Near(score(*absolute, points[2]), 0.4));
}

TEST(Eqs_TestDot) {
    Scene s;
    REQUIRE(s.ready);
    const Vec3d points[] = {Vec3d(100.0, 0.0, 0.0), Vec3d(0.0, 100.0, 0.0), Vec3d(-100.0, 0.0, 0.0),
                            Vec3d(100.0, 100.0, 0.0), Vec3d(100.0, 0.0, 100.0)};
    auto run = [&](uint64 id, EnvTestDotMode mode, bool absolute) noexcept {
        const ObjectHandle query = s.scene.Query(id);
        const ObjectHandle generator = s.scene.Points(query, Span<const Vec3d>(points, 5));
        s.scene.Get<ai_fixture::TestEqsGenerator>(generator)->normalization =
            EnvQueryResultNormalization::Unaltered;
        const ObjectHandle option = s.scene.AddOption(query, generator);
        const ObjectHandle test = s.scene.Node<EnvQueryTestDot>(query);
        auto* data = s.scene.Get<EnvQueryTestDot>(test);
        data->testMode = mode;
        data->absoluteValue = absolute;
        data->testPurpose = EnvTestPurpose::Score;
        (void)asset_test::WithBorrow<EnvQueryOption>(
            s.scene.registry, option, [&](EnvQueryOption& value) noexcept {
                return s.scene.registry.AddReference(s.scene.access, option, value.tests, test)
                    .IsOk();
            });
        return s.Run(query);
    };
    auto score = [&](const EnvQueryResult& result, const Vec3d& at) noexcept {
        for (usize index = 0; index < result.items.Size(); ++index) {
            if (Close(result.ItemAsLocation(s.world.Current(), index), at)) {
                return result.items[index].score;
            }
        }

        return -1.0f;
    };

    // querier 앞(+X)과 querier → item 방향의 내적: 1·0·-1·0.707·0.707 → 범위 -1..1, (v+1)/2.
    auto dot = run(80, EnvTestDotMode::Dot3D, false);
    REQUIRE(dot);
    const double half = math::Sqrt(0.5);
    CHECK(Near(score(*dot, points[0]), 1.0));
    CHECK(Near(score(*dot, points[1]), 0.5));
    CHECK(Near(score(*dot, points[2]), 0.0));
    CHECK(Near(score(*dot, points[3]), (half + 1.0) / 2.0));
    CHECK(Near(score(*dot, points[4]), (half + 1.0) / 2.0));
    // 2D는 Z를 빼고 잰다: 다섯째 점은 1이다.
    auto flat = run(81, EnvTestDotMode::Dot2D, false);
    REQUIRE(flat);
    CHECK(Near(score(*flat, points[4]), 1.0));
    // 절대값: 1·0·1·0.707·0.707 → 0 기준 그대로.
    auto absolute = run(82, EnvTestDotMode::Dot3D, true);
    REQUIRE(absolute);
    CHECK(Near(score(*absolute, points[2]), 1.0));
    CHECK(Near(score(*absolute, points[1]), 0.0));
    CHECK(Near(score(*absolute, points[3]), half));
}

TEST(Eqs_GeneratorsFollowQuerierRotation) {
    Scene s;
    REQUIRE(s.ready);
    // querier가 +Y(yaw 90)를 본다.
    const ObjectHandle turned = s.world.ActorAt(Vec3d(0.0, 0.0, 0.0), 90.0);
    REQUIRE(!turned.IsNull());
    const double half = math::Sqrt(0.5);

    // Cone: 첫 각 -45도는 +Y에서 오른쪽 — (70.7, 70.7).
    auto cone = s.Run(s.Query<EnvQueryGeneratorCone>(100, [](auto&) {}), turned);
    REQUIRE(cone);
    const Array<Vec3d> conePoints = s.Generated(*cone);
    REQUIRE(conePoints.Size() == 90);
    CHECK(Close(conePoints[0], Vec3d(100.0 * half, 100.0 * half, 0.0)));

    // OnCircle 호(Rotation, offset 0): querier 앞 90도에서 ±45 — 45·75·105도.
    auto arc = s.Run(
        s.Query<EnvQueryGeneratorOnCircle>(101,
                                           [](EnvQueryGeneratorOnCircle& data) {
                                               data.pointOnCircleSpacingMethod =
                                                   EnvQueryPointSpacingMethod::ByNumberOfPoints;
                                               data.numberOfPoints.defaultValue = 3;
                                               data.arcAngle.defaultValue = 90.0f;
                                               data.defineArc = true;
                                               data.arcDirection.mode = EnvDirectionMode::Rotation;
                                           }),
        turned);
    REQUIRE(arc);
    const Array<Vec3d> bent = s.Generated(*arc);
    REQUIRE(bent.Size() == 3);
    const double angles[] = {45.0, 75.0, 105.0};
    for (usize index = 0; index < 3; ++index) {
        const double radians = math::DegreesToRadians(angles[index]);
        CHECK(Close(bent[index],
                    Vec3d(1000.0 * math::Cos(radians), 1000.0 * math::Sin(radians), 0.0)));
    }

    // Donut 호(Rotation): 중심 각 90 — 180도 점(-300, 0)이 남는다(중심 0이면 빠진다).
    auto donut = s.Run(s.Query<EnvQueryGeneratorDonut>(102,
                                                       [](EnvQueryGeneratorDonut& data) {
                                                           data.defineArc = true;
                                                           data.arcAngle.defaultValue = 90.0f;
                                                           data.arcDirection.mode =
                                                               EnvDirectionMode::Rotation;
                                                       }),
                       turned);
    REQUIRE(donut);
    const Array<Vec3d> ring = s.Generated(*donut);
    CHECK(ring.Size() == 15);
    CHECK(Contains(ring, Vec3d(-300.0, 0.0, 0.0)));
    CHECK(!Contains(ring, Vec3d(300.0 * half, -300.0 * half, 0.0)));

    // Dot: querier 앞(+Y)과 querier → item 방향 — (100,0)은 0, (0,100)은 1.
    const ObjectHandle query = s.scene.Query(103);
    const Vec3d points[] = {Vec3d(100.0, 0.0, 0.0), Vec3d(0.0, 100.0, 0.0)};
    const ObjectHandle generator = s.scene.Points(query, Span<const Vec3d>(points, 2));
    s.scene.Get<ai_fixture::TestEqsGenerator>(generator)->normalization =
        EnvQueryResultNormalization::Unaltered;
    const ObjectHandle option = s.scene.AddOption(query, generator);
    auto* dot = AddTestNode<EnvQueryTestDot>(s.scene, query, option);
    REQUIRE(dot != nullptr);
    dot->testPurpose = EnvTestPurpose::Score;
    auto facing = s.Run(query, turned);
    REQUIRE(facing);
    const Array<float> scores = s.ScoresInOrder(*facing);
    REQUIRE(scores.Size() == 2);
    CHECK(Near(scores[0], 0.0));
    CHECK(Near(scores[1], 1.0));
}

TEST(Eqs_GeneratorsTwoPointsDirection) {
    Scene s;
    REQUIRE(s.ready);
    GeneratorContextRegistration registration;
    REQUIRE(registration.registered);
    const TypeId context = GeneratedType<ai_fixture::TestEqsContext>::Id();
    // querier (0, -1000)에서 시험 context 첫 점 (0, 0)으로 — 방향 +Y.
    const ObjectHandle below = s.world.ActorAt(Vec3d(0.0, -1000.0, 0.0));
    auto arc = s.Run(
        s.Query<EnvQueryGeneratorOnCircle>(110,
                                           [&](EnvQueryGeneratorOnCircle& data) {
                                               data.pointOnCircleSpacingMethod =
                                                   EnvQueryPointSpacingMethod::ByNumberOfPoints;
                                               data.numberOfPoints.defaultValue = 3;
                                               data.arcAngle.defaultValue = 90.0f;
                                               data.defineArc = true;
                                               data.arcDirection.lineTo = context;
                                           }),
        below);
    REQUIRE(arc);
    const Array<Vec3d> bent = s.Generated(*arc);
    REQUIRE(bent.Size() == 3);
    const double first = math::DegreesToRadians(45.0);
    CHECK(
        Close(bent[0], Vec3d(1000.0 * math::Cos(first), -1000.0 + 1000.0 * math::Sin(first), 0.0)));

    auto donut = s.Run(s.Query<EnvQueryGeneratorDonut>(111,
                                                       [&](EnvQueryGeneratorDonut& data) {
                                                           data.defineArc = true;
                                                           data.arcAngle.defaultValue = 90.0f;
                                                           data.arcDirection.lineTo = context;
                                                       }),
                       below);
    REQUIRE(donut);
    const Array<Vec3d> ring = s.Generated(*donut);
    CHECK(ring.Size() == 15);
    CHECK(Contains(ring, Vec3d(-300.0, -1000.0, 0.0)));
}

TEST(Eqs_MultipleContextValues) {
    Scene s;
    REQUIRE(s.ready);
    GeneratorContextRegistration registration;
    REQUIRE(registration.registered);
    const TypeId context = GeneratedType<ai_fixture::TestEqsContext>::Id();
    // grid: context 값마다 차례로 9점(반 변 100·간격 100).
    auto grid =
        s.Run(s.Query<EnvQueryGeneratorSimpleGrid>(120, [&](EnvQueryGeneratorSimpleGrid& data) {
            data.gridSize.defaultValue = 100.0f;
            data.spaceBetween.defaultValue = 100.0f;
            data.generateAround = context;
        }));
    REQUIRE(grid);
    const Array<Vec3d> points = s.Generated(*grid);
    REQUIRE(points.Size() == 18);
    CHECK(Close(points[0], Vec3d(100.0, 100.0, 0.0)));
    CHECK(Close(points[9], Vec3d(100.0, 1100.0, 0.0)));

    // Distance: 두 context 값의 거리 0·1000과 1000·2000 — Average 500·1500, Min 0·1000.
    auto run = [&](uint64 id, EnvTestScoreOperator op) noexcept {
        const ObjectHandle query = s.scene.Query(id);
        const Vec3d at[] = {Vec3d(0.0, 0.0, 0.0), Vec3d(0.0, -1000.0, 0.0)};
        const ObjectHandle generator = s.scene.Points(query, Span<const Vec3d>(at, 2));
        s.scene.Get<ai_fixture::TestEqsGenerator>(generator)->normalization =
            EnvQueryResultNormalization::Unaltered;
        const ObjectHandle option = s.scene.AddOption(query, generator);
        auto* distance = AddTestNode<EnvQueryTestDistance>(s.scene, query, option);
        distance->testPurpose = EnvTestPurpose::Score;
        distance->distanceTo = context;
        distance->multipleContextScoreOp = op;
        return s.Run(query);
    };
    auto average = run(121, EnvTestScoreOperator::AverageScore);
    auto minimum = run(122, EnvTestScoreOperator::MinScore);
    REQUIRE((average && minimum));
    const Array<float> averageScores = s.ScoresInOrder(*average);
    const Array<float> minimumScores = s.ScoresInOrder(*minimum);
    CHECK(Near(averageScores[0], 1.0 / 3.0));
    CHECK(Near(averageScores[1], 1.0));
    CHECK(Near(minimumScores[0], 0.0));
    CHECK(Near(minimumScores[1], 1.0));
}

TEST(Eqs_TestDotItemRotation) {
    Scene s;
    REQUIRE(s.ready);
    // 방향 item (1,0,0)·(0,1,0)·(-1,0,0)의 회전과 querier 앞(+X)의 내적 1·0·-1 → (v+1)/2.
    const ObjectHandle query = s.scene.Query(130);
    const Vec3d directions[] = {Vec3d(1.0, 0.0, 0.0), Vec3d(0.0, 1.0, 0.0), Vec3d(-1.0, 0.0, 0.0)};
    const ObjectHandle generator = s.scene.Points(query, Span<const Vec3d>(directions, 3));
    auto* data = s.scene.Get<ai_fixture::TestEqsGenerator>(generator);
    data->directions = true;
    data->normalization = EnvQueryResultNormalization::Unaltered;
    const ObjectHandle option = s.scene.AddOption(query, generator);
    auto* dot = AddTestNode<EnvQueryTestDot>(s.scene, query, option);
    REQUIRE(dot != nullptr);
    dot->testPurpose = EnvTestPurpose::Score;
    dot->lineA.rotation = TypeIdOf<EnvQueryContextItem>();
    dot->lineB.mode = EnvDirectionMode::Rotation;
    dot->lineB.rotation = TypeIdOf<EnvQueryContextQuerier>();
    auto result = s.Run(query);
    REQUIRE(result);
    const Array<float> scores = s.ScoresInOrder(*result);
    REQUIRE(scores.Size() == 3);
    CHECK(Near(scores[0], 1.0));
    CHECK(Near(scores[1], 0.5));
    CHECK(Near(scores[2], 0.0));
}

} // namespace rocks::eqs_test::generator_file
