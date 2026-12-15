#include <Ai/Tests/EqsTestSupport.h>

#include <Ai/Eqs/EnvNamedValue.generated.h>
#include <Ai/Eqs/EnvQueryTestOverlap.generated.h>
#include <Ai/Eqs/EnvQueryTestOverlap.h>
#include <Ai/Eqs/EnvQueryTestProject.generated.h>
#include <Ai/Eqs/EnvQueryTestProject.h>
#include <Ai/Eqs/EnvQueryTestTrace.generated.h>
#include <Ai/Eqs/EnvQueryTestTrace.h>
#include <Ai/Eqs/EnvQueryTestVolume.generated.h>
#include <Ai/Eqs/EnvQueryTestVolume.h>
#include <Ai/Eqs/Generators/EnvQueryGeneratorOnCircle.generated.h>
#include <Ai/Eqs/Generators/EnvQueryGeneratorOnCircle.h>
#include <Ai/Eqs/Generators/EnvQueryGeneratorPerceivedActors.generated.h>
#include <Ai/Eqs/Generators/EnvQueryGeneratorPerceivedActors.h>
#include <Ai/Eqs/Generators/EnvQueryGeneratorProjectedPoints.generated.h>
#include <Ai/Eqs/Generators/EnvQueryGeneratorSimpleGrid.generated.h>
#include <Ai/Eqs/Generators/EnvQueryGeneratorSimpleGrid.h>
#include <Ai/Perception/AiPerceptionComponent.generated.h>
#include <Ai/Perception/AiPerceptionComponent.h>
#include <Ai/Perception/AiPerceptionSystem.h>
#include <Ai/Perception/AiSenseConfigHearing.generated.h>
#include <Ai/Perception/AiSenseConfigHearing.h>
#include <Ai/Perception/AiSenseHearing.h>
#include <Gameplay/Ai/AiController.generated.h>
#include <Gameplay/Ai/AiController.h>
#include <Gameplay/Controller.generated.h>
#include <Gameplay/Controller.h>
#include <Gameplay/Pawn.generated.h>
#include <Gameplay/Pawn.h>
#include <Ai/Eqs/Contexts/EnvQueryContextRegistry.h>
#include <Ai/Eqs/Contexts/EnvQueryRuntimeContext.h>
#include <Ai/Eqs/EnvQueryContextData.h>
#include <Ai/Eqs/Items/EnvQueryItemTypeActor.h>
#include <AiTestFixtures/TestEqsUnregisteredContext.generated.h>
#include <AiTestFixtures/TestEqsUnregisteredContext.h>
#include <Physics/PhysicsWorldSubsystem.h>
#include <TestSupport/Test.h>
#include <World/Physics/PhysicsVolume.generated.h>
#include <World/Physics/PhysicsVolume.h>
#include <World/Primitives/BoxComponent.generated.h>
#include <World/Primitives/BoxComponent.h>

// AI8b2 물리·영역·perception 생성기·시험 시험이다(Docs/Design/AiRuntime 12.4–12.7·12.10절). 장면:
// 바닥 판(윗면 z 0, 반 크기 300), x 300의 벽(반 크기 (20, 200, 100), 바닥 위).
namespace rocks::eqs_test::physics_file {

namespace {

constexpr double FloorHalf = 300.0;
constexpr double SlabHalfZ = 10.0;
constexpr double WallX = 300.0;
const Vec3d WallHalf(20.0, 200.0, 100.0);
constexpr double Loose = 1.0;
constexpr int SettleFrames = 3;
constexpr uint8 ListenerTeam = 1;
constexpr double PhysicsHeightSlack = 2.0; // cm(충돌 판정 여유)
constexpr const char* ProfileError =
    "Query [{Query}]: trace profile {Profile} is not in the collision profile table; the trace "
    "test fails";
constexpr const char* HelperProfileError =
    "Query [{Query}]: trace profile {Profile} is not in the collision profile table";
constexpr const char* SenseError =
    "Query [{Query}]: perceived actors sense {Sense} is not registered";
constexpr const char* ListenerError =
    "Query [{Query}]: perceived actors listener #{Slot} is not a perception listener";

template <class T>
T* AddTestNode(EqsScene& scene, ObjectHandle query, ObjectHandle option) noexcept {
    const ObjectHandle test = scene.Node<T>(query);
    const bool added = asset_test::WithBorrow<EnvQueryOption>(
        scene.registry, option, [&](EnvQueryOption& value) noexcept {
            return scene.registry.AddReference(scene.access, option, value.tests, test).IsOk();
        });
    return added ? scene.Get<T>(test) : nullptr;
}

// center(상자 중심)와 반 크기의 충돌 상자 Actor다.
ObjectHandle AddBlock(World& world, const Vec3d& center, const Vec3d& half,
                      CollisionResponse response = CollisionResponse::Block) noexcept {
    auto block = world.SpawnActorDeferred<Actor>();
    if (!block) {
        return {};
    }

    auto box = world.AddComponent<BoxComponent>(block.Value());
    if (!box) {
        return {};
    }

    auto placed = world.With<BoxComponent>(box.Value(), [&](BoxComponent& value) noexcept {
        value.SetMobility(ComponentMobility::Static);
        (void)value.SetCollisionResponseToChannel(CollisionChannel::Visibility, response);
        (void)value.SetCollisionResponseToChannel(CollisionChannel::WorldStatic, response);
        return value.SetBoxExtent(half).IsOk() && value.SetRelativeLocation(center).IsOk();
    });
    auto rooted = world.With<Actor>(block.Value(), [&](Actor& actor) noexcept {
        return actor.SetRootComponent(box.Value()).IsOk();
    });
    if (!placed || !placed.Value() || !rooted || !rooted.Value() ||
        !world.FinishSpawning(block.Value())) {
        return {};
    }

    return block.Value();
}

bool Has(const Array<Vec3d>& points, double x, double y) noexcept {
    for (const Vec3d& point : points) {
        if (math::Abs(point.x - x) < Loose && math::Abs(point.y - y) < Loose) {
            return true;
        }
    }

    return false;
}

struct Scene {
    explicit Scene(bool perception = false) noexcept
        : extras{PhysicsWorldSubsystem::Type(), AiPerceptionSystem::Type()},
          world(Span<const WorldSubsystemType>(extras, perception ? 2 : 1)) {
        ResetClock(0.0);
        ready = world.Start().IsOk();
        if (ready) {
            World& current = world.Current();
            ready = !AddBlock(current, Vec3d(0.0, 0.0, -SlabHalfZ),
                              Vec3d(FloorHalf, FloorHalf, SlabHalfZ))
                         .IsNull() &&
                    !AddBlock(current, Vec3d(WallX, 0.0, WallHalf.z), WallHalf).IsNull();
            owner = world.ActorAt(Vec3d(0.0, 0.0, 50.0));
            Frames(SettleFrames);
        }
    }

    void Frames(int count) noexcept {
        for (int frame = 0; frame < count; ++frame) {
            CHECK(world.engine->RunFrame());
        }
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

    Name Intern(const char* text) noexcept {
        NamePool* names = scene.registry.Names();
        auto name = names != nullptr ? names->TryIntern(StringView(text))
                                     : Result<Name>::Failure(ErrorCode::NotReady);
        return name ? name.Value() : Name();
    }

    ai_bt_test::TreeLogs logs;
    LogInstallScope installed{logs.logs};
    EqsScene scene;
    WorldSubsystemType extras[2];
    EqsWorld world;
    ObjectHandle owner;
    ObjectHandle option;
    bool ready = false;
};

// root SceneComponent를 가진 Pawn이다(MakeNoise의 instigator가 자기다).
ObjectHandle PawnAt(World& world, const Vec3d& at) noexcept {
    auto pawn = world.SpawnActorDeferred<Pawn>();
    if (!pawn) {
        return {};
    }

    auto root = world.AddComponent<SceneComponent>(pawn.Value());
    if (!root) {
        return {};
    }

    (void)world.With<SceneComponent>(
        root.Value(), [&](SceneComponent& scene) noexcept { (void)scene.SetRelativeLocation(at); });
    auto rooted = world.With<Actor>(
        pawn.Value(), [&](Actor& actor) noexcept { return actor.SetRootComponent(root.Value()); });
    if (!rooted || !world.FinishSpawning(pawn.Value())) {
        return {};
    }

    return pawn.Value();
}

// Volume context가 낼 Actor다(시험이 정한다).
ObjectHandle& ContextVolume() noexcept {
    static ObjectHandle volume;
    return volume;
}

// ContextVolume() Actor 하나를 내는 context다.
class VolumeContextRuntime final : public EnvQueryRuntimeContext {
public:
    void ProvideContext(EnvQueryInstance& query, EnvQueryContextData& out) const noexcept override {
        (void)query;
        (void)EnvQueryItemTypeActor::SetContextHelper(out, ContextVolume());
    }
};

Result<UniquePtr<EnvQueryRuntimeContext>> MakeVolumeContext(Allocator& allocator) noexcept {
    auto made = UniquePtr<VolumeContextRuntime>::TryMake(allocator);
    if (!made) {
        return Result<UniquePtr<EnvQueryRuntimeContext>>::Failure(made.Error());
    }

    return Result<UniquePtr<EnvQueryRuntimeContext>>::Success(
        UniquePtr<EnvQueryRuntimeContext>(Move(made.Value())));
}

} // namespace

TEST(Eqs_GeometryProjection) {
    Scene s;
    REQUIRE(s.ready);
    // 바닥 위 300의 3 × 3 grid(간격 100)를 아래로 trace해 바닥 윗면(+ offset 10)에 놓는다.
    s.owner = s.world.ActorAt(Vec3d(-100.0, 0.0, 300.0));
    auto projected = s.Run(s.Query<EnvQueryGeneratorSimpleGrid>(1, [](auto& data) {
        data.gridSize.defaultValue = 100.0f;
        data.spaceBetween.defaultValue = 100.0f;
        data.projectionData.traceMode = EnvQueryTrace::GeometryByChannel;
        data.projectionData.postProjectionVerticalOffset = 10.0f;
    }));
    REQUIRE(projected);
    Array<Vec3d> points = s.Locations(*projected);
    CHECK(points.Size() == 9u);
    for (const Vec3d& point : points) {
        CHECK(math::Abs(point.z - 10.0) < PhysicsHeightSlack);
    }

    // 바닥 밖 점은 빠진다(Discard): grid 반 크기 400이면 x·y ±400 줄은 바닥 밖이다.
    auto wide = s.Run(s.Query<EnvQueryGeneratorSimpleGrid>(2, [](auto& data) {
        data.gridSize.defaultValue = 400.0f;
        data.spaceBetween.defaultValue = 400.0f;
        data.projectionData.traceMode = EnvQueryTrace::GeometryByChannel;
        data.projectionData.traceShape = EnvTraceShape::Box;
        // ProjectedPoints 기본 extentX는 0(UE)이라 얇은 상자다 — 정육면체로 둔다.
        data.projectionData.extentX = 10.0f;
    }));
    REQUIRE(wide);
    // owner (−100, 0): x {−500, −100, 300}·y {−400, 0, 400} 가운데 (−100, 0)은 바닥, (300, 0)은 벽
    // 윗면(200)에 놓인다. Box(반 크기 10) 중심은 윗면 + 10이다.
    Array<Vec3d> wideKept = s.Locations(*wide);
    REQUIRE(wideKept.Size() == 2u);
    for (const Vec3d& point : wideKept) {
        const double top = math::Abs(point.x - WallX) < Loose ? 2.0 * WallHalf.z : 0.0;
        CHECK(math::Abs(point.z - (top + 10.0)) < PhysicsHeightSlack);
    }

    CHECK(Has(wideKept, -100.0, 0.0));
    CHECK(Has(wideKept, WallX, 0.0));

    // 모르는 profile은 Error 뒤 모두 빠진다(Discard).
    auto unknown = s.Run(s.Query<EnvQueryGeneratorSimpleGrid>(3, [&](auto& data) {
        data.gridSize.defaultValue = 100.0f;
        data.spaceBetween.defaultValue = 100.0f;
        data.projectionData.traceMode = EnvQueryTrace::GeometryByProfile;
        data.projectionData.traceProfileName = s.Intern("NoSuchProfile");
    }));
    REQUIRE(unknown);
    CHECK(unknown->items.Size() == 0u);
    CHECK(s.logs.Count(LogLevel::Error, HelperProfileError) == 1);

    // Project(물리, Keep): 바닥 위 점만 통과하고 Point 값이 바뀐다.
    const Vec3d items[] = {Vec3d(-100.0, 0.0, 200.0), Vec3d(2000.0, 0.0, 200.0)};
    const ObjectHandle query = s.PointsQuery(4, Span<const Vec3d>(items, 2));
    auto* project = AddTestNode<EnvQueryTestProject>(s.scene, query, s.option);
    REQUIRE(project != nullptr);
    project->projectionData.traceMode = EnvQueryTrace::GeometryByChannel;
    auto kept = s.Run(query);
    REQUIRE(kept);
    REQUIRE(kept->items.Size() == 1u);
    CHECK(math::Abs(s.Locations(*kept)[0].z) < PhysicsHeightSlack);
}

TEST(Eqs_OnCircleGeometryTrace) {
    Scene s;
    REQUIRE(s.ready);
    // 중심 (0, 0, 50), 반지름 600 네 점: (600, 0)은 벽(x 280–320)에 막혀 벽 앞에 온다.
    auto traced = s.Run(s.Query<EnvQueryGeneratorOnCircle>(10, [](auto& data) {
        data.circleRadius.defaultValue = 600.0f;
        data.pointOnCircleSpacingMethod = EnvQueryPointSpacingMethod::ByNumberOfPoints;
        data.numberOfPoints.defaultValue = 4;
        data.traceData.traceMode = EnvQueryTrace::GeometryByChannel;
        data.projectionData.traceMode = EnvQueryTrace::None;
    }));
    REQUIRE(traced);
    Array<Vec3d> points = s.Locations(*traced);
    REQUIRE(points.Size() == 4u);
    CHECK(Has(points, WallX - WallHalf.x, 0.0));
    CHECK(Has(points, -600.0, 0.0));
    CHECK(Has(points, 0.0, 600.0));
    CHECK(Has(points, 0.0, -600.0));

    // Sphere 모양(반지름 30)은 벽 앞 30에서 멈춘다.
    auto sphere = s.Run(s.Query<EnvQueryGeneratorOnCircle>(11, [](auto& data) {
        data.circleRadius.defaultValue = 600.0f;
        data.pointOnCircleSpacingMethod = EnvQueryPointSpacingMethod::ByNumberOfPoints;
        data.numberOfPoints.defaultValue = 4;
        data.traceData.traceMode = EnvQueryTrace::GeometryByChannel;
        data.traceData.traceShape = EnvTraceShape::Sphere;
        data.traceData.extentX = 30.0f;
        data.projectionData.traceMode = EnvQueryTrace::None;
    }));
    REQUIRE(sphere);
    CHECK(Has(s.Locations(*sphere), WallX - WallHalf.x - 30.0, 0.0));
}

TEST(Eqs_TraceTest) {
    Scene s;
    REQUIRE(s.ready);
    // querier (0, 0, 50): (600, 0, 50)은 벽 뒤(막힘), (0, 200, 50)은 열림.
    const Vec3d points[] = {Vec3d(600.0, 0.0, 50.0), Vec3d(0.0, 200.0, 50.0)};
    const EnvTraceShape shapes[] = {EnvTraceShape::Line, EnvTraceShape::Box, EnvTraceShape::Sphere,
                                    EnvTraceShape::Capsule};
    uint64 id = 20;
    for (const EnvTraceShape shape : shapes) {
        for (int direction = 0; direction < 2; ++direction) {
            const ObjectHandle query = s.PointsQuery(id++, Span<const Vec3d>(points, 2));
            auto* trace = AddTestNode<EnvQueryTestTrace>(s.scene, query, s.option);
            REQUIRE(trace != nullptr);
            trace->traceData.traceShape = shape;
            trace->traceFromContext.defaultValue = direction == 0;
            // 바라는 값 참(기본): 막힌 점만 남는다.
            auto blocked = s.Run(query);
            REQUIRE(blocked);
            Array<Vec3d> kept = s.Locations(*blocked);
            CHECK(kept.Size() == 1u);
            CHECK(Has(kept, 600.0, 0.0));
        }
    }

    // 높이 offset: item·context를 벽 위(250)로 올리면 막히지 않는다.
    const ObjectHandle raised = s.PointsQuery(id++, Span<const Vec3d>(points, 2));
    auto* over = AddTestNode<EnvQueryTestTrace>(s.scene, raised, s.option);
    REQUIRE(over != nullptr);
    over->itemHeightOffset.defaultValue = 200.0f;
    over->contextHeightOffset.defaultValue = 200.0f;
    over->boolValue.defaultValue = false;
    auto clear = s.Run(raised);
    REQUIRE(clear);
    CHECK(clear->items.Size() == 2u);

    // 모르는 profile: Error 뒤 모든 item이 바라는 값의 반대라 빠진다.
    const ObjectHandle profiled = s.PointsQuery(id++, Span<const Vec3d>(points, 2));
    auto* byProfile = AddTestNode<EnvQueryTestTrace>(s.scene, profiled, s.option);
    REQUIRE(byProfile != nullptr);
    byProfile->traceData.traceMode = EnvQueryTrace::GeometryByProfile;
    byProfile->traceData.traceProfileName = s.Intern("NoSuchProfile");
    auto failed = s.Run(profiled);
    REQUIRE(failed);
    CHECK(failed->items.Size() == 0u);
    CHECK(s.logs.Count(LogLevel::Error, ProfileError) == 1);
}

TEST(Eqs_OverlapTest) {
    Scene s;
    REQUIRE(s.ready);
    // 벽 안 (300, 0, 100)은 겹치고, (0, 200, 100)은 비었다(바닥 윗면 위).
    const Vec3d points[] = {Vec3d(WallX, 0.0, 100.0), Vec3d(0.0, 200.0, 100.0)};
    const EnvOverlapShape shapes[] = {EnvOverlapShape::Box, EnvOverlapShape::Sphere,
                                      EnvOverlapShape::Capsule};
    uint64 id = 40;
    for (const EnvOverlapShape shape : shapes) {
        const ObjectHandle query = s.PointsQuery(id++, Span<const Vec3d>(points, 2));
        auto* overlap = AddTestNode<EnvQueryTestOverlap>(s.scene, query, s.option);
        REQUIRE(overlap != nullptr);
        overlap->overlapData.overlapShape = shape;
        auto hit = s.Run(query);
        REQUIRE(hit);
        Array<Vec3d> kept = s.Locations(*hit);
        CHECK(kept.Size() == 1u);
        CHECK(Has(kept, WallX, 0.0));
    }

    // shapeOffset으로 벽 위(z 400)로 옮기면 겹치지 않는다.
    const ObjectHandle lifted = s.PointsQuery(id++, Span<const Vec3d>(points, 2));
    auto* moved = AddTestNode<EnvQueryTestOverlap>(s.scene, lifted, s.option);
    REQUIRE(moved != nullptr);
    moved->overlapData.shapeOffset = Vec3d(0.0, 0.0, 300.0);
    auto none = s.Run(lifted);
    REQUIRE(none);
    CHECK(none->items.Size() == 0u);
}

TEST(Eqs_VolumeTest) {
    Scene s;
    REQUIRE(s.ready);
    World& world = s.world.Current();
    // 45도 돈 PhysicsVolume(반 크기 200): bounds 상자 반 크기는 약 283이다.
    auto volume = world.SpawnActor<PhysicsVolume>(
        SpawnParams::At(Transform(Rotator<double>(0.0, 45.0, 0.0).ToQuaternion(),
                                  Vec3d(0.0, 0.0, 0.0), Vec3d(2.0, 2.0, 2.0))));
    REQUIRE(volume);
    // (100, 0) 안, (180, 180) bounds 안·형상 밖, (600, 0) 밖.
    const Vec3d points[] = {Vec3d(100.0, 0.0, 0.0), Vec3d(180.0, 180.0, 0.0),
                            Vec3d(600.0, 0.0, 0.0)};
    auto run = [&](uint64 id, bool complex, Guid type, bool wanted, bool skip) -> Array<Vec3d> {
        const ObjectHandle query = s.PointsQuery(id, Span<const Vec3d>(points, 3));
        auto* test = AddTestNode<EnvQueryTestVolume>(s.scene, query, s.option);
        CHECK(test != nullptr);
        if (test == nullptr) {
            return Array<Vec3d>(s.world.allocator);
        }

        test->volumeClass = type;
        test->doComplexVolumeTest = complex;
        test->boolValue.defaultValue = wanted;
        test->skipTestIfNoVolumes = skip;
        auto result = s.Run(query);
        CHECK(static_cast<bool>(result));
        return result ? s.Locations(*result) : Array<Vec3d>(s.world.allocator);
    };

    const Guid physicsVolume = GeneratedType<PhysicsVolume>::Id();
    Array<Vec3d> bounds = run(50, false, physicsVolume, true, false);
    CHECK(bounds.Size() == 2u);
    CHECK(Has(bounds, 180.0, 180.0));
    Array<Vec3d> shape = run(51, true, physicsVolume, true, false);
    CHECK(shape.Size() == 1u);
    CHECK(Has(shape, 100.0, 0.0));
    Array<Vec3d> outside = run(52, true, physicsVolume, false, false);
    CHECK(outside.Size() == 2u);

    // 그 형식 Volume이 없을 때: 바라는 값 참이면 모두 실패, skip이면 모두 통과, 거짓이면 통과.
    REQUIRE(world.DestroyActor(volume.Value()));
    for (int frame = 0; frame < 2; ++frame) {
        CHECK(s.world.engine->RunFrame());
    }

    CHECK(run(53, false, physicsVolume, true, false).Size() == 0u);
    CHECK(run(54, false, physicsVolume, true, true).Size() == 3u);
    CHECK(run(55, false, physicsVolume, false, false).Size() == 3u);
}

TEST(Eqs_PerceivedActors) {

    Scene s(true);
    REQUIRE(s.ready);
    World& world = s.world.Current();

    // listener: AiController(perception hearing)가 원점 Pawn을 조종한다.
    auto pawn = world.SpawnActor<Pawn>();
    auto controller = world.SpawnActorDeferred<AiController>();
    REQUIRE(pawn);
    REQUIRE(controller);
    auto perception = world.AddComponent<AiPerceptionComponent>(controller.Value());
    REQUIRE(perception);
    REQUIRE(world.With<AiPerceptionComponent>(perception.Value(), [](AiPerceptionComponent& value) {
        AiSenseConfigHearing hearing;
        return value.ConfigureSense(hearing).IsOk();
    }));
    REQUIRE(world.With<AiController>(controller.Value(), [](AiController& value) noexcept {
        value.SetTeamId(GenericTeamId::FromId(ListenerTeam));
    }));
    REQUIRE(world.FinishSpawning(controller.Value()));
    REQUIRE(world.With<Controller>(controller.Value(), [&](Controller& value) noexcept {
        return value.Possess(pawn.Value());
    }));

    // 소음을 내는 Actor 둘: (500, 0)과 (0, 600).
    const ObjectHandle near = PawnAt(world, Vec3d(500.0, 0.0, 0.0));
    const ObjectHandle far = PawnAt(world, Vec3d(0.0, 600.0, 0.0));
    REQUIRE(!near.IsNull() && !far.IsNull());
    s.Frames(1);
    REQUIRE(world.With<Actor>(near, [](Actor& actor) noexcept { return actor.MakeNoise(1.0f); }));
    REQUIRE(world.With<Actor>(far, [](Actor& actor) noexcept { return actor.MakeNoise(1.0f); }));
    for (int frame = 0; frame < 3; ++frame) {
        CHECK(s.world.engine->RunFrame());
    }

    s.owner = controller.Value();
    auto all = s.Run(s.Query<EnvQueryGeneratorPerceivedActors>(60, [](auto&) {}));
    REQUIRE(all);
    REQUIRE(all->items.Size() == 2u);
    // 더한 차례(dataOffset)가 handle 순이다(점수가 모두 0이라 결과 차례는 거꾸로다).
    const bool firstAdded = all->items[0].dataOffset < all->items[1].dataOffset;
    const ObjectHandle earlier = all->ItemAsActor(firstAdded ? 0 : 1);
    const ObjectHandle later = all->ItemAsActor(firstAdded ? 1 : 0);
    CHECK(ObjectHandleLess(earlier, later));

    // 반경 550: (500, 0)만(listener Actor 위치 기준 — controller는 Pawn 자리).
    auto radius = s.Run(s.Query<EnvQueryGeneratorPerceivedActors>(
        61, [](auto& data) { data.searchRadius.defaultValue = 550.0f; }));
    REQUIRE(radius);
    REQUIRE(radius->items.Size() == 1u);
    CHECK(radius->ItemAsActor(0) == near);

    // 감각 이름은 template pool에서 World pool로 옮겨 찾는다.
    auto hearing = s.Run(s.Query<EnvQueryGeneratorPerceivedActors>(
        62, [&](auto& data) { data.senseToUse = s.Intern("Hearing"); }));
    REQUIRE(hearing);
    CHECK(hearing->items.Size() == 2u);
    auto unknown = s.Run(s.Query<EnvQueryGeneratorPerceivedActors>(
        63, [&](auto& data) { data.senseToUse = s.Intern("Smell"); }));
    REQUIRE(unknown);
    CHECK(unknown->items.Size() == 0u);
    CHECK(s.logs.Count(LogLevel::Error, SenseError) == 1);

    // Pawn querier는 그 Controller를 listener로 본다.
    s.owner = pawn.Value();
    auto byPawn = s.Run(s.Query<EnvQueryGeneratorPerceivedActors>(64, [](auto&) {}));
    REQUIRE(byPawn);
    CHECK(byPawn->items.Size() == 2u);

    // 클래스 거르기: AiController만이면 없다.
    s.owner = controller.Value();
    auto controllers = s.Run(s.Query<EnvQueryGeneratorPerceivedActors>(
        65, [](auto& data) { data.allowedActorClass = GeneratedType<AiController>::Id(); }));
    REQUIRE(controllers);
    CHECK(controllers->items.Size() == 0u);
    auto pawns = s.Run(s.Query<EnvQueryGeneratorPerceivedActors>(
        67, [](auto& data) { data.allowedActorClass = GeneratedType<Pawn>::Id(); }));
    REQUIRE(pawns);
    CHECK(pawns->items.Size() == 2u);

    // listener가 아니면 Error다.
    s.owner = near;
    auto notListener = s.Run(s.Query<EnvQueryGeneratorPerceivedActors>(66, [](auto&) {}));
    REQUIRE(notListener);
    CHECK(notListener->items.Size() == 0u);
    CHECK(s.logs.Count(LogLevel::Error, ListenerError) == 1);
}

TEST(Eqs_TraceShapesUseExtents) {
    Scene s;
    REQUIRE(s.ready);
    // 벽(y −200…200, 높이 0–200) 옆 y 225·높이 150을 +X로 지나는 trace: 선은 열리고, 반경 30은 닿고
    // 10은 닿지 않는다(바닥에는 닿지 않는 높이).
    s.owner = s.world.ActorAt(Vec3d(0.0, 225.0, 150.0));
    const Vec3d points[] = {Vec3d(600.0, 225.0, 150.0)};
    struct Case {
        EnvTraceShape shape;
        float x;
        float y;
        float z;
        bool blocked;
    };
    // Capsule 반경은 x, Box 옆 반 크기는 y다(바뀌면 결과가 달라진다).
    const Case cases[] = {{EnvTraceShape::Line, 30.0f, 30.0f, 30.0f, false},
                          {EnvTraceShape::Sphere, 30.0f, 10.0f, 10.0f, true},
                          {EnvTraceShape::Sphere, 10.0f, 30.0f, 30.0f, false},
                          {EnvTraceShape::Capsule, 30.0f, 10.0f, 40.0f, true},
                          {EnvTraceShape::Capsule, 10.0f, 10.0f, 60.0f, false},
                          {EnvTraceShape::Box, 10.0f, 30.0f, 10.0f, true},
                          {EnvTraceShape::Box, 30.0f, 10.0f, 10.0f, false}};
    uint64 id = 70;
    for (const Case& value : cases) {
        const ObjectHandle query = s.PointsQuery(id++, Span<const Vec3d>(points, 1));
        auto* trace = AddTestNode<EnvQueryTestTrace>(s.scene, query, s.option);
        REQUIRE(trace != nullptr);
        trace->traceData.traceShape = value.shape;
        trace->traceData.extentX = value.x;
        trace->traceData.extentY = value.y;
        trace->traceData.extentZ = value.z;
        auto result = s.Run(query);
        REQUIRE(result);
        CHECK((result->items.Size() == 1u) == value.blocked);
    }
}

TEST(Eqs_OverlapAnyAndQuerier) {
    Scene s;
    REQUIRE(s.ready);
    World& world = s.world.Current();
    // 겹침 응답만 있는 상자: Any는 닿고 Blocking은 닿지 않는다.
    REQUIRE(!AddBlock(world, Vec3d(-200.0, -200.0, 100.0), Vec3d(30.0, 30.0, 30.0),
                      CollisionResponse::Overlap)
                 .IsNull());
    // querier 자체가 충돌 상자다(skipOverlapQuerier로 뺀다).
    const ObjectHandle querier =
        AddBlock(world, Vec3d(-200.0, 200.0, 100.0), Vec3d(30.0, 30.0, 30.0));
    REQUIRE(!querier.IsNull());
    s.Frames(SettleFrames);
    s.owner = querier;
    const Vec3d soft[] = {Vec3d(-200.0, -200.0, 100.0)};
    const Vec3d self[] = {Vec3d(-200.0, 200.0, 100.0)};
    auto run = [&](uint64 id, const Vec3d* point, bool blocking, bool skip) -> usize {
        const ObjectHandle query = s.PointsQuery(id, Span<const Vec3d>(point, 1));
        auto* overlap = AddTestNode<EnvQueryTestOverlap>(s.scene, query, s.option);
        CHECK(overlap != nullptr);
        if (overlap == nullptr) {
            return 0;
        }

        overlap->overlapData.onlyBlockingHits = blocking;
        overlap->overlapData.skipOverlapQuerier = skip;
        auto result = s.Run(query);
        return result ? result->items.Size() : 0;
    };

    CHECK(run(80, soft, false, false) == 1u);
    CHECK(run(81, soft, true, false) == 0u);
    CHECK(run(82, self, true, false) == 1u);
    CHECK(run(83, self, true, true) == 0u);
}

TEST(Eqs_OnCircleIgnoresContextActors) {
    Scene s;
    REQUIRE(s.ready);
    World& world = s.world.Current();
    // 원 중심 querier가 충돌 상자다: Sphere trace는 시작에서 그 상자에 닿는다(시작 겹침).
    const ObjectHandle querier = AddBlock(world, Vec3d(-150.0, 0.0, 50.0), Vec3d(20.0, 20.0, 20.0));
    REQUIRE(!querier.IsNull());
    s.Frames(SettleFrames);
    s.owner = querier;
    auto run = [&](uint64 id, bool ignore) -> Array<Vec3d> {
        auto result = s.Run(s.Query<EnvQueryGeneratorOnCircle>(id, [ignore](auto& data) {
            data.circleRadius.defaultValue = 600.0f;
            data.pointOnCircleSpacingMethod = EnvQueryPointSpacingMethod::ByNumberOfPoints;
            data.numberOfPoints.defaultValue = 4;
            data.ignoreAnyContextActorsWhenGeneratingCircle = ignore;
            data.traceData.traceMode = EnvQueryTrace::GeometryByChannel;
            data.traceData.traceShape = EnvTraceShape::Sphere;
            data.projectionData.traceMode = EnvQueryTrace::None;
        }));
        return result ? s.Locations(*result) : Array<Vec3d>(s.world.allocator);
    };

    // 무시하면 (−750, 0)까지 간다. 무시하지 않으면 시작에서 막혀 그 점이 없다.
    CHECK(Has(run(90, true), -750.0, 0.0));
    CHECK(!Has(run(91, false), -750.0, 0.0));
}

TEST(Eqs_VolumeFromContext) {
    Scene s;
    REQUIRE(s.ready);
    World& world = s.world.Current();
    auto volume = world.SpawnActor<PhysicsVolume>(
        SpawnParams::At(Transform(Quatd::Identity(), Vec3d(0.0, 0.0, 0.0), Vec3d(2.0, 2.0, 2.0))));
    REQUIRE(volume);
    ContextVolume() = volume.Value();
    const TypeId context = GeneratedType<ai_fixture::TestEqsUnregisteredContext>::Id();
    REQUIRE(RegisterEnvQueryContext(context, &MakeVolumeContext));
    const Vec3d points[] = {Vec3d(100.0, 0.0, 0.0), Vec3d(600.0, 0.0, 0.0)};
    const ObjectHandle query = s.PointsQuery(95, Span<const Vec3d>(points, 2));
    auto* test = AddTestNode<EnvQueryTestVolume>(s.scene, query, s.option);
    REQUIRE(test != nullptr);
    test->volumeContext = context;
    auto result = s.Run(query);
    (void)UnregisterEnvQueryContext(context);
    REQUIRE(result);
    REQUIRE(result->items.Size() == 1u);
    CHECK(Has(s.Locations(*result), 100.0, 0.0));
}

} // namespace rocks::eqs_test::physics_file
