#include <Base/InitializerList.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Engine/Engine.h>
#include <Gameplay/GameInstance.generated.h>
#include <Gameplay/GameInstanceClient.h>
#include <Gameplay/LocalPlayer.generated.h>
#include <Gameplay/Pawn.generated.h>
#include <Gameplay/PlayerController.generated.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/SceneComponent.generated.h>
#include <World/Streaming/StreamingSource.h>
#include <World/World.h>

// 시험 실행기(Programs/FoundationTests/Private/Main.cpp)가 정의한다.
namespace rocks::test {
ModuleLoader& ProcessModules() noexcept;
} // namespace rocks::test

// PlayerController가 내는 스트리밍 소스 시험이다(Docs/Design/WorldStreaming 2.6.3절): 보는 대상의
// 눈 시점이고, 설정 칸이 소스 값이 되며, 보는 것이 없거나 끄면 내지 않고, 끝난 뒤 등록이 남지
// 않는다.
using namespace rocks;
namespace player_controller_streaming_source_tests_file {

namespace {

constexpr double PawnX = 1500.0;
constexpr double OtherX = -700.0;
constexpr double LookYaw = 90.0;
constexpr double Tolerance = 1.0e-9;
constexpr float ShapeRadius = 321.0f;

struct Fixture {
    Fixture() noexcept {
        game.timeStep = {1.0 / 60.0, 0.25, 8};
        game.defaultMap.name = "Arena";
        config.modules = &test::ProcessModules();
        config.fixedFrameDeltaSeconds = 1.0 / 60.0;
    }

    Result<void> Start() noexcept {
        auto madeClient = UniquePtr<GameInstanceClient>::TryMake(allocator, allocator, game);
        if (!madeClient) {
            return Result<void>::Failure(madeClient.Error());
        }

        client = Move(madeClient.Value());
        config.client = client.Get();
        auto madeEngine = UniquePtr<Engine>::TryMake(allocator, allocator);
        if (!madeEngine) {
            return Result<void>::Failure(madeEngine.Error());
        }

        engine = Move(madeEngine.Value());
        if (auto started = engine->Initialize(config); !started) {
            return started;
        }

        (void)client->WithInstance([this](GameInstance& instance) noexcept {
            world = instance.CurrentWorld();
            (void)instance.WithLocalPlayer(instance.LocalPlayerAt(0),
                                           [this](LocalPlayer& local) noexcept {
                                               controller = local.PlayerControllerHandle();
                                           });
        });
        return world != nullptr && !controller.IsNull()
                   ? Result<void>::Success()
                   : Result<void>::Failure(ErrorCode::NotFound);
    }

    ~Fixture() {
        if (engine) {
            CHECK(engine->Shutdown().IsOk());
        }

        engine.Reset();
        client.Reset();
    }

    // controller에 fn을 부른다.
    template <class Function>
    bool Edit(Function&& fn) noexcept {
        return world->With<PlayerController>(controller, fn).IsOk();
    }

    // x에 Pawn을 만든다.
    ObjectHandle SpawnPawn(double x) noexcept {
        auto pawn = world->SpawnActor<Pawn>();
        if (!pawn) {
            return {};
        }

        auto root = world->AddComponent<SceneComponent>(pawn.Value());
        if (!root) {
            return {};
        }

        const bool placed =
            world
                ->With<SceneComponent>(root.Value(),
                                       [x](SceneComponent& scene) noexcept {
                                           (void)scene.SetRelativeLocation(Vec3d(x, 0.0, 0.0));
                                       })
                .IsOk();
        const bool rooted = world
                                ->With<Actor>(pawn.Value(),
                                              [&root](Actor& actor) noexcept {
                                                  (void)actor.SetRootComponent(root.Value());
                                              })
                                .IsOk();
        return placed && rooted ? pawn.Value() : ObjectHandle{};
    }

    SystemAllocator allocator;
    GameInstanceConfig game;
    EngineConfig config;
    UniquePtr<GameInstanceClient> client;
    UniquePtr<Engine> engine;
    World* world = nullptr;
    ObjectHandle controller;
};

} // namespace

TEST(PlayerControllerStreamingSource_FollowsViewTarget) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    World& world = *fixture.world;
    const ObjectHandle pawn = fixture.SpawnPawn(PawnX);
    const ObjectHandle other = fixture.SpawnPawn(OtherX);
    REQUIRE(!pawn.IsNull() && !other.IsNull());
    REQUIRE(fixture.Edit([pawn](PlayerController& value) noexcept {
        (void)value.Possess(pawn);
        value.SetControlRotation(Rotator<double>(0.0, LookYaw, 0.0));
    }));

    // 프레임을 돌리지 않아도(카메라 갱신 전) 지금 눈 위치와 보는 방향이다.
    Array<StreamingSource> sources(fixture.allocator);
    REQUIRE(world.CollectStreamingSources(sources));
    REQUIRE(sources.Size() == 1);
    CHECK(sources[0].location.x == PawnX);
    const Vec3d forward = sources[0].rotation.RotateVector(Vec3d(1.0, 0.0, 0.0));
    CHECK(math::Abs(forward.x) < Tolerance && math::Abs(forward.y - 1.0) < Tolerance);
    CHECK(sources[0].targetState == StreamingSourceTargetState::Activated);
    CHECK(sources[0].blockOnSlowLoading);
    CHECK(sources[0].priority == StreamingSourcePriority::Normal);
    CHECK(sources[0].shapes.IsEmpty() && sources[0].targetGrids.IsEmpty());

    // 다른 것을 보면 그 자리다.
    REQUIRE(fixture.Edit(
        [other](PlayerController& value) noexcept { value.SetViewTargetWithBlend(other); }));
    sources.Clear();
    REQUIRE(world.CollectStreamingSources(sources));
    REQUIRE(sources.Size() == 1);
    CHECK(sources[0].location.x == OtherX);
}

TEST(PlayerControllerStreamingSource_FieldsAndDisable) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    World& world = *fixture.world;
    const ObjectHandle pawn = fixture.SpawnPawn(PawnX);
    REQUIRE(!pawn.IsNull());
    bool shaped = false;
    REQUIRE(fixture.Edit([&](PlayerController& value) noexcept {
        (void)value.Possess(pawn);
        value.streamingSourceShouldActivate = false;
        value.streamingSourceShouldBlockOnSlowStreaming = false;
        value.streamingSourcePriority = StreamingSourcePriority::High;
        StreamingSourceShape shape;
        shape.useGridLoadingRange = false;
        shape.radius = ShapeRadius;
        shaped = value.streamingSourceShapes.TryPushBack(shape).IsOk();
    }));
    REQUIRE(shaped);
    Array<StreamingSource> sources(fixture.allocator);
    REQUIRE(world.CollectStreamingSources(sources));
    REQUIRE(sources.Size() == 1);
    CHECK(sources[0].targetState == StreamingSourceTargetState::Loaded);
    CHECK(!sources[0].blockOnSlowLoading);
    CHECK(sources[0].priority == StreamingSourcePriority::High);
    REQUIRE(sources[0].shapes.Size() == 1);
    CHECK(!sources[0].shapes[0].useGridLoadingRange && sources[0].shapes[0].radius == ShapeRadius);

    REQUIRE(fixture.Edit(
        [](PlayerController& value) noexcept { value.streamingSourceEnabled = false; }));
    sources.Clear();
    REQUIRE(world.CollectStreamingSources(sources));
    CHECK(sources.IsEmpty());
}

// 볼 Pawn이 없으면 소스가 없고, PlayerController가 끝나면 등록도 없다.
TEST(PlayerControllerStreamingSource_NoViewAndEnd) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    World& world = *fixture.world;
    REQUIRE(fixture.Edit([](PlayerController& value) noexcept { value.UnPossess(); }));
    Array<StreamingSource> sources(fixture.allocator);
    REQUIRE(world.CollectStreamingSources(sources));
    CHECK(sources.IsEmpty());

    auto extra = world.SpawnActor<PlayerController>();
    REQUIRE(extra);
    const ObjectHandle pawn = fixture.SpawnPawn(PawnX);
    REQUIRE(!pawn.IsNull());
    REQUIRE(world.With<PlayerController>(
        extra.Value(), [pawn](PlayerController& value) noexcept { (void)value.Possess(pawn); }));
    REQUIRE(world.CollectStreamingSources(sources));
    CHECK(sources.Size() == 1);
    REQUIRE(world.DestroyActor(extra.Value()));
    REQUIRE(world.Settle());
    sources.Clear();
    REQUIRE(world.CollectStreamingSources(sources));
    CHECK(sources.IsEmpty());
}

} // namespace player_controller_streaming_source_tests_file
