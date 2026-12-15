// 재생성 native handle 옮기기 시험이다(Docs/Design/EngineRuntime 41장).
// 앞 시험은 World::RemapRegeneratedHandles에 옛 → 새 짝 함수를 넘긴다(새 객체는 같은 형식의 살아
// 있는 객체 — 값과 다시 걸기를 본다). 뒤 시험은 실제 재생성 순서(Capture → 옛 객체 End → 새 객체
// 생성 → Restore → handle 옮기기 → Finish — 옛 객체의 End hook이 먼저 연결을 끊는다)를 지난다.
#include <Core/Memory/SystemAllocator.h>
#include <Engine/Engine.h>
#include <Gameplay/Ai/AiController.generated.h>
#include <Gameplay/Ai/AiController.h>
#include <Gameplay/Ai/PathFollowingComponent.generated.h>
#include <Gameplay/Ai/PathFollowingComponent.h>
#include <Gameplay/Camera/CameraDirector.generated.h>
#include <Gameplay/Camera/CameraDirector.h>
#include <Gameplay/Character.generated.h>
#include <Gameplay/Character.h>
#include <Gameplay/Components/CharacterMovementComponent.generated.h>
#include <Gameplay/Components/CharacterMovementComponent.h>
#include <Gameplay/Controller.generated.h>
#include <Gameplay/Controller.h>
#include <Gameplay/GameDirector.generated.h>
#include <Gameplay/GameDirector.h>
#include <Gameplay/GameInstance.generated.h>
#include <Gameplay/GameInstanceClient.h>
#include <Gameplay/GameState.generated.h>
#include <Gameplay/GameState.h>
#include <Gameplay/GameplayWorldSubsystem.h>
#include <Gameplay/Pawn.generated.h>
#include <Gameplay/LocalPlayer.generated.h>
#include <Gameplay/Pawn.h>
#include <Gameplay/PlayerController.generated.h>
#include <Gameplay/PlayerController.h>
#include <GameplayTasks/GameplayTasksComponent.generated.h>
#include <GameplayTasks/GameplayTasksComponent.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/Actor.h>
#include <World/Primitives/CapsuleComponent.generated.h>
#include <World/Primitives/CapsuleComponent.h>
#include <World/Primitives/PrimitiveComponent.generated.h>
#include <World/Primitives/PrimitiveComponent.h>
#include <World/ActorRegeneration.h>
#include <World/World.h>

// 시험 실행기(Programs/FoundationTests/Private/Main.cpp)가 정의한다.
namespace rocks::test {
ModuleLoader& ProcessModules() noexcept;
} // namespace rocks::test

namespace rocks::test::regeneration_handle_tests_file {

namespace {

constexpr double FrameSeconds = 1.0 / 60.0;
constexpr usize MaxPairs = 4;

// 옛 → 새 짝 표다.
struct RemapTable {
    ObjectHandle from[MaxPairs];
    ObjectHandle to[MaxPairs];
    usize count = 0;

    void Add(ObjectHandle oldHandle, ObjectHandle newHandle) noexcept {
        if (count < MaxPairs) {
            from[count] = oldHandle;
            to[count] = newHandle;
            ++count;
        }
    }
};

ObjectHandle RemapByTable(void* user, ObjectHandle old) noexcept {
    const RemapTable& table = *static_cast<const RemapTable*>(user);
    for (usize index = 0; index < table.count; ++index) {
        if (table.from[index] == old) {
            return table.to[index];
        }
    }

    return old;
}

struct Fixture {
    Fixture() noexcept {
        game.timeStep = {FrameSeconds, 0.25, 8};
        game.defaultMap.name = "Regeneration";
        config.modules = &test::ProcessModules();
        config.fixedFrameDeltaSeconds = FrameSeconds;
        ready = Start().IsOk();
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
        return engine->Initialize(config);
    }

    ~Fixture() {
        if (engine) {
            CHECK(engine->Shutdown().IsOk());
        }

        engine.Reset();
        client.Reset();
    }

    World& Current() noexcept {
        auto world = client->WithInstance([](GameInstance& instance) noexcept {
            return reinterpret_cast<uptr>(instance.CurrentWorld());
        });
        return *reinterpret_cast<World*>(world.Value());
    }

    uint32 Remap(RemapTable& table) noexcept {
        auto changed = Current().RemapRegeneratedHandles(&RemapByTable, &table);
        CHECK(static_cast<bool>(changed));
        return changed ? changed.Value() : 0u;
    }

    SystemAllocator allocator;
    GameInstanceConfig game;
    EngineConfig config;
    UniquePtr<GameInstanceClient> client;
    UniquePtr<Engine> engine;
    bool ready = false;
};

bool HitBound(World& world, ObjectHandle actor) noexcept {
    auto bound =
        world.With<Actor>(actor, [](Actor& value) noexcept { return value.actorHit.IsBound(); });
    return bound && bound.Value();
}

// 실제 재생성 순서로 actor를 같은 형식의 새 Actor로 바꾼다(실패하면 null).
ObjectHandle RegenerateActor(Fixture& fixture, ObjectHandle actor) noexcept {
    World& world = fixture.Current();
    ActorRegenerationRecord record(fixture.allocator);
    const ObjectHandle ended[] = {actor};
    if (!world.CaptureActorRegeneration(actor, record) ||
        !world.EndActorsForRegeneration(Span<const ObjectHandle>(ended, 1))) {
        return {};
    }

    auto fresh = world.SpawnActorForRegeneration(record.type, record);
    if (!fresh) {
        return {};
    }

    RemapTable table;
    table.Add(actor, fresh.Value());
    if (!world.RestoreActorRegeneration(fresh.Value(), record, &RemapByTable, &table) ||
        !world.RemapRegeneratedHandles(&RemapByTable, &table) ||
        !world.FinishSpawning(fresh.Value())) {
        return {};
    }

    return fresh.Value();
}

// 실제 재생성 순서로 owner의 component를 같은 형식의 새 component로 바꾼다(실패하면 null).
ObjectHandle RegenerateComponent(Fixture& fixture, ObjectHandle owner,
                                 ObjectHandle component) noexcept {
    World& world = fixture.Current();
    ComponentRegenerationRecord record(fixture.allocator);
    const ObjectHandle ended[] = {component};
    if (!world.CaptureComponentRegeneration(component, record) ||
        !world.EndComponentsForRegeneration(Span<const ObjectHandle>(ended, 1))) {
        return {};
    }

    auto fresh = world.AddComponentForRegeneration(owner, record.type, record);
    if (!fresh) {
        return {};
    }

    RemapTable table;
    table.Add(component, fresh.Value());
    if (!world.RestoreComponentRegeneration(fresh.Value(), record, &RemapByTable, &table) ||
        !world.RemapRegeneratedHandles(&RemapByTable, &table) ||
        !world.FinishComponentRegeneration(fresh.Value())) {
        return {};
    }

    return fresh.Value();
}

ObjectHandle LocalPlayerController(Fixture& fixture, ObjectHandle player) noexcept {
    auto controller = fixture.client->WithInstance([&](GameInstance& instance) noexcept {
        return instance.WithLocalPlayer(
            player, [](LocalPlayer& local) noexcept { return local.PlayerControllerHandle(); });
    });
    return controller ? controller.Value() : ObjectHandle();
}

bool OverlapBound(World& world, ObjectHandle primitive) noexcept {
    auto bound = world.With<PrimitiveComponent>(primitive, [](PrimitiveComponent& value) noexcept {
        return value.componentOverlapBegan.IsBound();
    });
    return bound && bound.Value();
}

} // namespace

TEST(RegenerationHandles_ControllerPawnAndPathFollowing) {
    Fixture fixture;
    REQUIRE(fixture.ready);
    World& world = fixture.Current();
    auto ai = world.SpawnActor<AiController>();
    auto otherAi = world.SpawnActor<AiController>();
    auto first = world.SpawnActor<Pawn>();
    auto second = world.SpawnActor<Pawn>();
    REQUIRE(ai && otherAi && first && second);
    REQUIRE(world.With<Controller>(
        ai.Value(), [&](Controller& value) noexcept { return value.Possess(first.Value()); }));
    // 경로 추종은 Pawn 부딪힘을 구독한다.
    CHECK(HitBound(world, first.Value()));
    CHECK(!HitBound(world, second.Value()));

    RemapTable table;
    table.Add(first.Value(), second.Value());
    CHECK(fixture.Remap(table) >= 2u);
    auto pawn = world.With<Controller>(
        ai.Value(), [](Controller& value) noexcept { return value.PawnHandle(); });
    REQUIRE(pawn);
    CHECK(pawn.Value() == second.Value());
    // 새 Pawn에 부딪힘 구독이 다시 걸린다.
    CHECK(HitBound(world, second.Value()));

    // Pawn의 controller_도 옮는다(짝 밖 handle은 그대로).
    RemapTable controllers;
    controllers.Add(ai.Value(), otherAi.Value());
    CHECK(fixture.Remap(controllers) >= 1u);
    auto controller = world.With<Pawn>(
        first.Value(), [](Pawn& value) noexcept { return value.ControllerHandle(); });
    REQUIRE(controller);
    CHECK(controller.Value() == otherAi.Value());
    RemapTable none;
    CHECK(fixture.Remap(none) == 0u);
}

TEST(RegenerationHandles_PlayerControllerRelinksLocalPlayer) {
    Fixture fixture;
    REQUIRE(fixture.ready);
    World& world = fixture.Current();
    auto player = fixture.client->WithInstance(
        [](GameInstance& instance) noexcept { return instance.LocalPlayerAt(0); });
    REQUIRE(player);
    const ObjectHandle controller = LocalPlayerController(fixture, player.Value());
    REQUIRE(!controller.IsNull());

    // 옛 PlayerController의 EndPlay는 ClearPlayer한다 — listener가 LocalPlayer 칸을 옮기고 새
    // 객체에 SetPlayer로 다시 잇는다(H-1, 41.6절).
    const ObjectHandle fresh = RegenerateActor(fixture, controller);
    REQUIRE(!fresh.IsNull());
    CHECK(LocalPlayerController(fixture, player.Value()) == fresh);
    auto linked = world.With<PlayerController>(
        fresh, [](PlayerController& value) noexcept { return value.LocalPlayerHandle(); });
    REQUIRE(linked);
    CHECK(linked.Value() == player.Value());
}

TEST(RegenerationHandles_GameStateRelinksDirector) {
    Fixture fixture;
    REQUIRE(fixture.ready);
    World& world = fixture.Current();
    auto* gameplay = world.GetSubsystem<GameplayWorldSubsystem>();
    REQUIRE(gameplay != nullptr);
    const ObjectHandle state = gameplay->GameStateHandle();
    REQUIRE(!state.IsNull());

    // 옛 GameState의 EndPlay가 Director 칸을 비운다 — 새 GameState가 PostAwake에서 다시
    // 채운다(M-2).
    const ObjectHandle fresh = RegenerateActor(fixture, state);
    REQUIRE(!fresh.IsNull());
    CHECK(gameplay->GameStateHandle() == fresh);
    auto directed = world.With<GameDirector>(
        gameplay->Director(), [](GameDirector& value) noexcept { return value.GameStateHandle(); });
    REQUIRE(directed);
    CHECK(directed.Value() == fresh);
}

TEST(RegenerationHandles_ViewTargetFollowsRegeneratedActor) {
    Fixture fixture;
    REQUIRE(fixture.ready);
    World& world = fixture.Current();
    auto player = fixture.client->WithInstance(
        [](GameInstance& instance) noexcept { return instance.LocalPlayerAt(0); });
    REQUIRE(player);
    const ObjectHandle controller = LocalPlayerController(fixture, player.Value());
    auto camera = world.With<PlayerController>(
        controller, [](PlayerController& value) noexcept { return value.CameraDirectorHandle(); });
    REQUIRE(camera);
    REQUIRE(!camera.Value().IsNull());
    auto target = world.SpawnActor<Actor>();
    REQUIRE(target);
    REQUIRE(world.With<CameraDirector>(camera.Value(), [&](CameraDirector& value) noexcept {
        value.SetViewTarget(target.Value());
    }));
    REQUIRE(world.Tick(FrameSeconds));

    // 대상 칸이 새 Actor로 옮아 다음 갱신이 대상을 바꾸지 않는다(M-1).
    const ObjectHandle fresh = RegenerateActor(fixture, target.Value());
    REQUIRE(!fresh.IsNull());
    const auto viewTarget = [&]() noexcept {
        auto viewed = world.With<CameraDirector>(
            camera.Value(), [](CameraDirector& value) noexcept { return value.ViewTarget(); });
        return viewed ? viewed.Value() : ObjectHandle();
    };
    CHECK(viewTarget() == fresh);
    REQUIRE(world.Tick(FrameSeconds));
    CHECK(viewTarget() == fresh);
}

TEST(RegenerationHandles_MovementComponentRelinksController) {
    Fixture fixture;
    REQUIRE(fixture.ready);
    World& world = fixture.Current();
    auto ai = world.SpawnActor<AiController>();
    auto character = world.SpawnActor<Character>();
    REQUIRE(ai && character);
    REQUIRE(world.With<Controller>(
        ai.Value(), [&](Controller& value) noexcept { return value.Possess(character.Value()); }));
    auto movement = world.With<Character>(character.Value(), [](Character& value) noexcept {
        return value.CharacterMovementHandle();
    });
    auto pathFollowing = world.With<AiController>(
        ai.Value(), [](AiController& value) noexcept { return value.PathFollowingHandle(); });
    REQUIRE(movement && pathFollowing);

    // 이동 component만 재생성한다 — 경로 추종 양방향 연결과 Tick 간선 둘이 새 component에 다시
    // 걸린다(M-3).
    const ObjectHandle fresh = RegenerateComponent(fixture, character.Value(), movement.Value());
    REQUIRE(!fresh.IsNull());
    auto followed = world.With<PathFollowingComponent>(
        pathFollowing.Value(),
        [](PathFollowingComponent& value) noexcept { return value.NavMovement(); });
    REQUIRE(followed);
    CHECK(followed.Value() == fresh);
    auto agent = world.With<CharacterMovementComponent>(
        fresh,
        [](CharacterMovementComponent& value) noexcept { return value.PathFollowingAgent(); });
    REQUIRE(agent);
    CHECK(agent.Value() == pathFollowing.Value());
    // 간선이 있으면 뗄 수 있다(없으면 NotFound).
    CHECK(world.RemoveTickPrerequisite(TickPoint{fresh}, TickPoint{ai.Value()},
                                       TickEdgeSource::Framework));
    CHECK(world.RemoveTickPrerequisite(TickPoint{fresh}, TickPoint{pathFollowing.Value()},
                                       TickEdgeSource::Framework));
}

TEST(RegenerationHandles_GameplayTasksResubscribes) {
    Fixture fixture;
    REQUIRE(fixture.ready);
    World& world = fixture.Current();
    auto ai = world.SpawnActor<AiController>();
    auto pawn = world.SpawnActor<Pawn>();
    REQUIRE(ai && pawn);
    REQUIRE(world.With<Controller>(
        ai.Value(), [&](Controller& value) noexcept { return value.Possess(pawn.Value()); }));
    const ObjectHandle tasks = world.FindComponent<GameplayTasksComponent>(pawn.Value());
    REQUIRE(!tasks.IsNull());

    // 주장 Event 구독이 새 component에 다시 걸린다(M-4).
    const ObjectHandle fresh = RegenerateComponent(fixture, pawn.Value(), tasks);
    REQUIRE(!fresh.IsNull());
    auto bound =
        world.With<GameplayTasksComponent>(fresh, [](GameplayTasksComponent& value) noexcept {
            return value.claimedResourcesChanged.IsBound();
        });
    REQUIRE(bound);
    CHECK(bound.Value());
}

TEST(RegenerationHandles_CharacterMovementResubscribes) {
    Fixture fixture;
    REQUIRE(fixture.ready);
    World& world = fixture.Current();
    auto character = world.SpawnActor<Character>();
    REQUIRE(character);
    auto movement = world.With<Character>(character.Value(), [](Character& value) noexcept {
        return value.CharacterMovementHandle();
    });
    auto capsule = world.With<Actor>(character.Value(),
                                     [](Actor& value) noexcept { return value.RootComponent(); });
    REQUIRE(movement && capsule);
    CHECK(OverlapBound(world, capsule.Value()));

    // 다른 Actor의 capsule을 새 갱신 대상으로 삼는다(재생성된 대상 대신).
    auto holder = world.SpawnActor<Actor>();
    REQUIRE(holder);
    auto fresh = world.AddComponent<CapsuleComponent>(holder.Value());
    REQUIRE(fresh);
    REQUIRE(world.With<Actor>(holder.Value(), [&](Actor& value) noexcept {
        return value.SetRootComponent(fresh.Value());
    }));
    CHECK(!OverlapBound(world, fresh.Value()));

    // base도 옮는다(NotifyBaseChanged 없이 값과 간선만).
    auto oldBase = world.SpawnActor<Actor>();
    auto newBase = world.SpawnActor<Actor>();
    REQUIRE(oldBase && newBase);
    auto oldBox = world.AddComponent<CapsuleComponent>(oldBase.Value());
    auto newBox = world.AddComponent<CapsuleComponent>(newBase.Value());
    REQUIRE(oldBox && newBox);
    (void)world.With<CharacterMovementComponent>(
        movement.Value(),
        [&](CharacterMovementComponent& value) noexcept { value.SetBase(oldBox.Value()); });

    RemapTable table;
    table.Add(capsule.Value(), fresh.Value());
    table.Add(oldBox.Value(), newBox.Value());
    CHECK(fixture.Remap(table) >= 2u);
    auto state = world.With<CharacterMovementComponent>(
        movement.Value(),
        [](CharacterMovementComponent& value) noexcept { return value.UpdatedComponent(); });
    REQUIRE(state);
    CHECK(state.Value() == fresh.Value());
    CHECK(OverlapBound(world, fresh.Value()));
    auto base = world.With<CharacterMovementComponent>(
        movement.Value(),
        [](CharacterMovementComponent& value) noexcept { return value.MovementBase(); });
    REQUIRE(base);
    CHECK(base.Value() == newBox.Value());
}

} // namespace rocks::test::regeneration_handle_tests_file
