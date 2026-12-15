// 재생성 native handle 옮기기 시험이다(Docs/Design/EngineRuntime 41장).
// World::RemapRegeneratedHandles에 옛 → 새 짝 함수를 넘긴다(새 객체는 같은 형식의 살아 있는 객체 —
// 값과 다시 걸기를 본다).
#include <Core/Memory/SystemAllocator.h>
#include <Engine/Engine.h>
#include <Gameplay/Ai/AiController.generated.h>
#include <Gameplay/Ai/AiController.h>
#include <Gameplay/Ai/PathFollowingComponent.generated.h>
#include <Gameplay/Ai/PathFollowingComponent.h>
#include <Gameplay/Character.generated.h>
#include <Gameplay/Character.h>
#include <Gameplay/Components/CharacterMovementComponent.generated.h>
#include <Gameplay/Components/CharacterMovementComponent.h>
#include <Gameplay/Controller.generated.h>
#include <Gameplay/Controller.h>
#include <Gameplay/GameInstance.generated.h>
#include <Gameplay/GameInstanceClient.h>
#include <Gameplay/Pawn.generated.h>
#include <Gameplay/LocalPlayer.generated.h>
#include <Gameplay/Pawn.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/Actor.h>
#include <World/Primitives/CapsuleComponent.generated.h>
#include <World/Primitives/CapsuleComponent.h>
#include <World/Primitives/PrimitiveComponent.generated.h>
#include <World/Primitives/PrimitiveComponent.h>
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

TEST(RegenerationHandles_LocalPlayerListener) {
    Fixture fixture;
    REQUIRE(fixture.ready);
    World& world = fixture.Current();
    auto player = fixture.client->WithInstance(
        [](GameInstance& instance) noexcept { return instance.LocalPlayerAt(0); });
    REQUIRE(player);
    auto controller = fixture.client->WithInstance([&](GameInstance& instance) noexcept {
        return instance.WithLocalPlayer(player.Value(), [](LocalPlayer& local) noexcept {
            return local.PlayerControllerHandle();
        });
    });
    REQUIRE(controller);
    REQUIRE(!controller.Value().IsNull());
    auto replacement = world.SpawnActor<AiController>();
    REQUIRE(replacement);

    // GameInstance listener가 LocalPlayer의 PlayerController handle을 옮긴다.
    RemapTable table;
    table.Add(controller.Value(), replacement.Value());
    CHECK(fixture.Remap(table) >= 1u);
    auto moved = fixture.client->WithInstance([&](GameInstance& instance) noexcept {
        return instance.WithLocalPlayer(player.Value(), [](LocalPlayer& local) noexcept {
            return local.PlayerControllerHandle();
        });
    });
    REQUIRE(moved);
    CHECK(moved.Value() == replacement.Value());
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
