// Component 등록 hook 짝 시험이다(Docs/Design/EngineRuntime 17.8절 — UE PostRegisterAllComponents·
// UnregisterAllComponents, 지형 TN2c1 요청): 게임 World와 편집 World의 순서, 등록 안 파괴는 둘 다
// 없음, hook 안 파괴, 나중에 더한·따로 파괴한 Component에는 없음, hook이 보는 Spawn Transform.
#include <Core/Math/Transform.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Move.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/Component.generated.h>
#include <World/SceneComponent.generated.h>
#include <World/World.h>
#include <stdio.h>
#include <string.h>

namespace rocks::test::world_component_registration_hook_tests_file {

namespace {

constexpr uint32 RegistrationHookMaxEvents = 32;
constexpr double RegistrationHookStep = 1.0 / 60.0;
constexpr uint64 RegistrationHookContext = 0x52454748ull;
constexpr double RegistrationHookSpawnX = 250.0;
const char* registrationHookEvents[RegistrationHookMaxEvents] = {};
uint32 registrationHookEventCount = 0;

void RegistrationHookRecord(const char* text) noexcept {
    if (registrationHookEventCount < RegistrationHookMaxEvents) {
        registrationHookEvents[registrationHookEventCount++] = text;
    }
}

void RegistrationHookReset() noexcept {
    registrationHookEventCount = 0;
}

template <usize Count>
bool RegistrationHookEventsAre(const char* const (&expected)[Count]) noexcept {
    bool same = registrationHookEventCount == Count;
    for (uint32 index = 0; same && index < Count; ++index) {
        same = strcmp(registrationHookEvents[index], expected[index]) == 0;
    }

    if (!same) {
        for (uint32 index = 0; index < registrationHookEventCount; ++index) {
            printf("  event[%u] = %s\n", index, registrationHookEvents[index]);
        }
    }

    return same;
}

// 등록·해제를 기록하고, 고르면 OnRegister 안에서 소유 Actor 파괴를 요청한다.
class RegistrationHookComponent final : public Component {
    ROCKS_NATIVE_TYPE(RegistrationHookComponent, Component, 0x7a31c95e0d4b2f86ull,
                      0x93e05b7c21d84a6full)

public:
    using Component::Component;

    static inline bool destroyOwnerOnRegister = false;

protected:
    Result<void> OnRegister() noexcept override {
        RegistrationHookRecord("c.register");
        if (destroyOwnerOnRegister) {
            CHECK(GetWorld().DestroyActor(GetOwner()).IsOk());
        }

        return Result<void>::Success();
    }

    void OnUnregister() noexcept override {
        RegistrationHookRecord("c.unregister");
    }
};

// 등록 hook 짝과 깨우기·정리 hook을 기록하고, 고르면 등록 hook 안에서 자기 파괴를 요청한다.
class RegistrationHookActor final : public Actor {
    ROCKS_NATIVE_TYPE(RegistrationHookActor, Actor, 0x1f6d48b2a07c3e95ull, 0xc2a9e4170b5d86f3ull)

public:
    explicit RegistrationHookActor(Allocator& allocator) noexcept : Actor(allocator) {
    }

    Result<void> OnAwake() noexcept override {
        RegistrationHookRecord("a.awake");
        return Result<void>::Success();
    }

    void OnDestroy(EndPlayReason) noexcept override {
        RegistrationHookRecord("a.destroy");
    }

    static inline bool destroyInRegistered = false;
    // 등록 hook이 본 Actor 위치다(Spawn Transform 시험).
    static inline Vec3d locationInRegistered{};

protected:
    void OnFrameworkComponentsRegistered() noexcept override {
        RegistrationHookRecord("r.registered");
        locationInRegistered = ActorLocation();
        if (destroyInRegistered) {
            CHECK(GetWorld().DestroyActor(Handle()).IsOk());
        }
    }

    void OnFrameworkComponentsUnregistering() noexcept override {
        RegistrationHookRecord("r.unregistering");
    }

    Result<void> OnFrameworkPreAwake() noexcept override {
        RegistrationHookRecord("r.pre");
        return Result<void>::Success();
    }

    void OnFrameworkEndPlay(EndPlayReason) noexcept override {
        RegistrationHookRecord("r.end");
    }
};

struct RegistrationHookWorld {
    explicit RegistrationHookWorld(WorldKind kind) noexcept
        : types(allocator), modules(types, allocator) {
        registered = RegisterWorldTypes(modules).IsOk() && Register<RegistrationHookComponent>() &&
                     Register<RegistrationHookActor>();
        WorldDesc desc;
        desc.name = "RegistrationHooks";
        desc.context = {RegistrationHookContext, static_cast<uint64>(kind) + 1};
        desc.timeStep = {RegistrationHookStep, 0.25, 8};
        desc.kind = kind;
        auto created = UniquePtr<World>::TryMake(allocator, allocator, types, desc);
        if (created) {
            world = Move(created.Value());
        }
    }

    ~RegistrationHookWorld() {
        world.Reset();
        while (tokenCount != 0) {
            CHECK(types.Unregister(tokens[--tokenCount]).IsOk());
        }

        CHECK(modules.Unregister().IsOk());
    }

    template <class T>
    bool Register() noexcept {
        auto token = RegisterNativeClass<T>(types);
        if (!token || tokenCount == TokenCapacity) {
            return false;
        }

        tokens[tokenCount++] = token.Value();
        return true;
    }

    bool Ready() noexcept {
        return registered && world && world->Initialize().IsOk();
    }

    // Component 하나를 가진 Actor를 만든다(FinishSpawning 결과를 돌려준다).
    Result<void> SpawnPair(ObjectHandle& actor) noexcept {
        auto spawned = world->SpawnActorDeferred<RegistrationHookActor>();
        if (!spawned) {
            return Result<void>::Failure(spawned.Error());
        }

        actor = spawned.Value();
        auto added = world->AddComponent<RegistrationHookComponent>(actor);
        if (!added) {
            return Result<void>::Failure(added.Error());
        }

        return world->FinishSpawning(actor);
    }

    // SceneComponent root를 가진 Actor를 spawn Transform at으로 만들고 등록 hook이 본 위치를 준다.
    Result<Vec3d> SpawnPlacedAt(const Transform& at) noexcept {
        auto spawned = world->SpawnActorDeferred<RegistrationHookActor>(SpawnParams::At(at));
        if (!spawned) {
            return Result<Vec3d>::Failure(spawned.Error());
        }

        auto root = world->AddComponent<SceneComponent>(spawned.Value());
        if (!root) {
            return Result<Vec3d>::Failure(root.Error());
        }

        if (auto rooted = world->With<Actor>(
                spawned.Value(),
                [&](Actor& actor) noexcept { return actor.SetRootComponent(root.Value()); });
            !rooted) {
            return Result<Vec3d>::Failure(rooted.Error());
        }

        RegistrationHookActor::locationInRegistered = Vec3d::Zero();
        if (auto finished = world->FinishSpawning(spawned.Value()); !finished) {
            return Result<Vec3d>::Failure(finished.Error());
        }

        return Result<Vec3d>::Success(RegistrationHookActor::locationInRegistered);
    }

    static constexpr uint32 TokenCapacity = 2;
    SystemAllocator allocator;
    TypeRegistry types;
    ModuleRegistration modules;
    TypeRegistrationToken tokens[TokenCapacity];
    uint32 tokenCount = 0;
    bool registered = false;
    UniquePtr<World> world;
};

} // namespace

// 게임 World: 등록 hook은 Component OnRegister 모두 뒤·PreAwake 전, 해제 hook은 OnDestroy 뒤·
// Component OnUnregister 전이다.
TEST(WorldRegistrationHooks_GameWorldOrder) {
    RegistrationHookWorld fixture(WorldKind::Game);
    REQUIRE(fixture.Ready());
    World& world = *fixture.world;
    RegistrationHookReset();
    ObjectHandle actor;
    REQUIRE(fixture.SpawnPair(actor));
    const char* const created[] = {"c.register", "r.registered", "r.pre", "a.awake"};
    CHECK(RegistrationHookEventsAre(created));

    RegistrationHookReset();
    REQUIRE(world.DestroyActor(actor));
    REQUIRE(world.Tick(RegistrationHookStep));
    const char* const destroyed[] = {"r.end", "a.destroy", "r.unregistering", "c.unregister"};
    CHECK(RegistrationHookEventsAre(destroyed));
    REQUIRE(world.Shutdown());
}

// 편집 World는 게임 hook(PreAwake·OnAwake·EndPlay·OnDestroy)을 부르지 않지만 등록 hook 짝은
// 부른다. World 종료 정리도 해제 hook을 부른다.
TEST(WorldRegistrationHooks_EditorWorldCallsThePair) {
    RegistrationHookWorld fixture(WorldKind::Editor);
    REQUIRE(fixture.Ready());
    World& world = *fixture.world;
    RegistrationHookReset();
    ObjectHandle actor;
    REQUIRE(fixture.SpawnPair(actor));
    const char* const created[] = {"c.register", "r.registered"};
    CHECK(RegistrationHookEventsAre(created));

    RegistrationHookReset();
    REQUIRE(world.DestroyActor(actor));
    REQUIRE(world.Tick(RegistrationHookStep));
    const char* const destroyed[] = {"r.unregistering", "c.unregister"};
    CHECK(RegistrationHookEventsAre(destroyed));

    ObjectHandle second;
    REQUIRE(fixture.SpawnPair(second));
    RegistrationHookReset();
    REQUIRE(world.Shutdown());
    CHECK(RegistrationHookEventsAre(destroyed));
}

// 게임 World 종료 정리도 해제 hook을 부른다(EndPlay·OnDestroy 뒤).
TEST(WorldRegistrationHooks_GameWorldShutdownCallsUnregistering) {
    RegistrationHookWorld fixture(WorldKind::Game);
    REQUIRE(fixture.Ready());
    World& world = *fixture.world;
    ObjectHandle actor;
    REQUIRE(fixture.SpawnPair(actor));
    RegistrationHookReset();
    REQUIRE(world.Shutdown());
    const char* const destroyed[] = {"r.end", "a.destroy", "r.unregistering", "c.unregister"};
    CHECK(RegistrationHookEventsAre(destroyed));
}

// 편집 World의 등록 hook은 Spawn Transform 뒤라 옮긴 위치를 본다(UE PostSpawnInitialize). 게임
// World는 Spawn Transform을 Actor OnAwake 뒤에 쓰므로(17.3절) PreAwake 전의 hook은 옮기기 전
// 위치를 본다.
TEST(WorldRegistrationHooks_SpawnTransformOrder) {
    const Transform at(Quatd::Identity(), Vec3d(RegistrationHookSpawnX, 0.0, 0.0), Vec3d::One());
    {
        RegistrationHookWorld fixture(WorldKind::Editor);
        REQUIRE(fixture.Ready());
        auto seen = fixture.SpawnPlacedAt(at);
        REQUIRE(seen);
        CHECK(seen.Value() == Vec3d(RegistrationHookSpawnX, 0.0, 0.0));
        REQUIRE(fixture.world->Shutdown());
    }

    RegistrationHookWorld fixture(WorldKind::Game);
    REQUIRE(fixture.Ready());
    auto seen = fixture.SpawnPlacedAt(at);
    REQUIRE(seen);
    CHECK(seen.Value() == Vec3d::Zero());
    REQUIRE(fixture.world->Shutdown());
}

// Component OnRegister 안에서 Actor 파괴가 요청되면 등록 hook도 해제 hook도 없다(Component
// OnUnregister만).
TEST(WorldRegistrationHooks_DestroyDuringRegisterSkipsBoth) {
    RegistrationHookWorld fixture(WorldKind::Editor);
    REQUIRE(fixture.Ready());
    World& world = *fixture.world;
    RegistrationHookReset();
    RegistrationHookComponent::destroyOwnerOnRegister = true;
    ObjectHandle actor;
    const Result<void> spawned = fixture.SpawnPair(actor);
    RegistrationHookComponent::destroyOwnerOnRegister = false;
    CHECK(!spawned && spawned.Error() == ErrorCode::Destroyed);
    REQUIRE(world.Tick(RegistrationHookStep));
    const char* const events[] = {"c.register", "c.unregister"};
    CHECK(RegistrationHookEventsAre(events));
    REQUIRE(world.Shutdown());
}

// 등록 hook 안 파괴 요청은 OnRegister 안 파괴와 같다: Spawn은 Destroyed로 실패하고 깨우지 않으며,
// 정리 때 해제 hook을 받는다(게임 World — PreAwake·OnAwake·EndPlay·OnDestroy가 모두 없다).
TEST(WorldRegistrationHooks_DestroyInsideRegisteredHook) {
    RegistrationHookWorld fixture(WorldKind::Game);
    REQUIRE(fixture.Ready());
    World& world = *fixture.world;
    RegistrationHookReset();
    RegistrationHookActor::destroyInRegistered = true;
    ObjectHandle actor;
    const Result<void> spawned = fixture.SpawnPair(actor);
    RegistrationHookActor::destroyInRegistered = false;
    CHECK(!spawned && spawned.Error() == ErrorCode::Destroyed);
    REQUIRE(world.Tick(RegistrationHookStep));
    const char* const events[] = {"c.register", "r.registered", "r.unregistering", "c.unregister"};
    CHECK(RegistrationHookEventsAre(events));
    REQUIRE(world.Shutdown());
}

// 나중에 더한 Component와 따로 파괴한 Component에는 등록 hook 짝이 없다(그 Component의
// OnRegister·OnUnregister만).
TEST(WorldRegistrationHooks_LaterComponentsUseTheirOwnHooks) {
    RegistrationHookWorld fixture(WorldKind::Editor);
    REQUIRE(fixture.Ready());
    World& world = *fixture.world;
    ObjectHandle actor;
    REQUIRE(fixture.SpawnPair(actor));
    RegistrationHookReset();
    auto later = world.AddComponent<RegistrationHookComponent>(actor);
    REQUIRE(later);
    const char* const added[] = {"c.register"};
    CHECK(RegistrationHookEventsAre(added));

    RegistrationHookReset();
    REQUIRE(world.DestroyComponent(later.Value()));
    REQUIRE(world.Tick(RegistrationHookStep));
    const char* const removed[] = {"c.unregister"};
    CHECK(RegistrationHookEventsAre(removed));
    REQUIRE(world.Shutdown());
}

} // namespace rocks::test::world_component_registration_hook_tests_file
