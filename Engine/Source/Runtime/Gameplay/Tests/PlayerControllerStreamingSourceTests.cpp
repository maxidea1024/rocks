#include <Base/InitializerList.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Engine/Engine.h>
#include <Gameplay/GameDirector.generated.h>
#include <Gameplay/GameDirector.h>
#include <Gameplay/GameInstance.generated.h>
#include <Gameplay/GameInstanceClient.h>
#include <Gameplay/GameState.generated.h>
#include <Gameplay/GameplayWorldSubsystem.h>
#include <Gameplay/LocalPlayer.generated.h>
#include <Gameplay/Pawn.generated.h>
#include <Gameplay/PlayerController.generated.h>
#include <Platform/PlatformMath.h>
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
constexpr double StartX = 4200.0;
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

// 볼 것도 정한 자리도 없으면 소스가 없고, PlayerController가 끝나면 등록도 없다. 기본 Pawn은 루트가
// 없어 자리를 남기지 않는다.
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

// 구경만 하는 플레이어도 시작 자리에서 본다(Docs/Design/GameNetworking 6.67절).
TEST(PlayerControllerStreamingSource_SpectatorsBeginAtAStart) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    World& world = *fixture.world;
    const ObjectHandle controller = fixture.controller;
    ObjectHandle state;
    REQUIRE(fixture.Edit([&state](PlayerController& value) noexcept {
        value.UnPossess();
        state = value.PlayerStateHandle();
    }));
    REQUIRE(world.With<PlayerState>(
        state, [](PlayerState& value) noexcept { value.SetIsOnlySpectator(true); }));
    const auto start = [&]() noexcept {
        REQUIRE(world.With<GameDirector>(world.GetSubsystem<GameplayWorldSubsystem>()->Director(),
                                         [controller](GameDirector& value) noexcept {
                                             value.HandleStartingNewPlayer(controller);
                                         }));
    };
    // 시작 자리가 없으면 정하지 않은 채다.
    start();
    CHECK(
        fixture.Edit([](PlayerController& value) noexcept { CHECK(!value.HasStreamingOrigin()); }));

    const Transform at(Quatd::Identity(), Vec3d(StartX, 0.0, 0.0), Vec3d::One());
    REQUIRE(world.SpawnActor<PlayerStart>(SpawnParams::At(at)));
    start();
    CHECK(fixture.Edit([](PlayerController& value) noexcept {
        CHECK((value.PawnHandle().IsNull() && value.StreamingOrigin().x == StartX));
    }));
    Array<StreamingSource> sources(fixture.allocator);
    REQUIRE(world.CollectStreamingSources(sources));
    CHECK((sources.Size() == 1 && sources[0].location.x == StartX));
}

// Pawn이 없는 동안에는 정한 자리에 낸다: 시작 자리, 조종을 놓은 자리, 게임이 정한 자리
// (Docs/Design/GameNetworking 6.67절).
TEST(PlayerControllerStreamingSource_KeepsAPlaceWithoutAPawn) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    World& world = *fixture.world;
    const auto sourceX = [&](double expected) noexcept {
        Array<StreamingSource> sources(fixture.allocator);
        CHECK(world.CollectStreamingSources(sources));
        return sources.Size() == 1 && sources[0].location.x == expected;
    };
    const auto origin = [&fixture]() noexcept {
        double x = 0.0;
        CHECK(fixture.Edit([&x](PlayerController& value) noexcept {
            CHECK(value.HasStreamingOrigin());
            x = value.StreamingOrigin().x;
        }));
        return x;
    };
    REQUIRE(fixture.Edit([](PlayerController& value) noexcept {
        CHECK(!value.HasStreamingOrigin());
        value.UnPossess();
    }));

    const Transform at(Quatd::Identity(), Vec3d(StartX, 0.0, 0.0), Vec3d::One());
    REQUIRE(world.SpawnActor<PlayerStart>(SpawnParams::At(at)));
    const ObjectHandle controller = fixture.controller;
    REQUIRE(world.With<GameDirector>(
        world.GetSubsystem<GameplayWorldSubsystem>()->Director(),
        [controller](GameDirector& value) noexcept { value.RestartPlayer(controller); }));
    CHECK(origin() == StartX);
    REQUIRE(fixture.Edit([](PlayerController& value) noexcept { value.UnPossess(); }));
    CHECK(sourceX(StartX));

    // 조종하는 동안에는 Pawn의 자리다. 놓으면 그때의 자리에 남는다.
    const ObjectHandle pawn = fixture.SpawnPawn(PawnX);
    REQUIRE(!pawn.IsNull());
    REQUIRE(fixture.Edit([pawn](PlayerController& value) noexcept { CHECK(value.Possess(pawn)); }));
    CHECK((origin() == PawnX && sourceX(PawnX)));
    REQUIRE(world.With<Actor>(pawn, [](Actor& actor) noexcept {
        CHECK(actor.SetActorLocation(Vec3d(OtherX, 0.0, 0.0)));
    }));
    CHECK((origin() == PawnX && sourceX(OtherX)));
    REQUIRE(fixture.Edit([](PlayerController& value) noexcept { value.UnPossess(); }));
    REQUIRE(world.DestroyActor(pawn));
    REQUIRE(world.Settle());
    CHECK((origin() == OtherX && sourceX(OtherX)));

    REQUIRE(fixture.Edit([](PlayerController& value) noexcept {
        CHECK(value.SetStreamingOrigin(Vec3d(LookYaw, 0.0, 0.0)));
        const double infinity = platform::PlatformMath::Infinity<double>();
        for (const Vec3d& bad : {Vec3d(infinity, 0.0, 0.0), Vec3d(0.0, -infinity, 0.0),
                                 Vec3d(0.0, 0.0, infinity - infinity)}) {
            CHECK(value.SetStreamingOrigin(bad).Error() == ErrorCode::InvalidArgument);
        }
    }));
    CHECK((origin() == LookYaw && sourceX(LookYaw)));
}

} // namespace player_controller_streaming_source_tests_file
