// Component 미뤄 추가 시험이다(Docs/Design/EngineRuntime 17.10절 — UE NewObject → 값 설정 →
// RegisterComponent, 지형 TN3c3 요청): 깨어 있는 Actor는 끝낼 때까지 hook이 없고 OnRegister가
// 넣은 값을 보며 순서가 AddComponent와 같다, Constructed Actor는 FinishSpawning이 진행한다, 두 번
// 끝내기(게임·편집 World)·장부 밖 handle·끝내기 전 파괴·소유 Actor 파괴 대기·OnRegister 실패.
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Move.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/Component.generated.h>
#include <World/World.h>
#include <stdio.h>
#include <string.h>

namespace rocks::test::world_deferred_add_component_tests_file {

namespace {

constexpr uint32 DeferredAddMaxEvents = 16;
constexpr double DeferredAddStep = 1.0 / 60.0;
constexpr uint64 DeferredAddContext = 0x44454641444400ull;
// 등록 전에 넣는 값이다(OnRegister가 본 값과 비교한다).
constexpr int32 DeferredAddPlacedValue = 42;
// OnRegister 실패 코드다(끝내기의 상태 검사 InvalidArgument와 구분한다).
constexpr ErrorCode DeferredAddRegisterFailure = ErrorCode::Unsupported;
const char* deferredAddEvents[DeferredAddMaxEvents] = {};
uint32 deferredAddEventCount = 0;

void DeferredAddRecord(const char* text) noexcept {
    if (deferredAddEventCount < DeferredAddMaxEvents) {
        deferredAddEvents[deferredAddEventCount++] = text;
    }
}

void DeferredAddReset() noexcept {
    deferredAddEventCount = 0;
}

template <usize Count>
bool DeferredAddEventsAre(const char* const (&expected)[Count]) noexcept {
    bool same = deferredAddEventCount == Count;
    for (uint32 index = 0; same && index < Count; ++index) {
        same = strcmp(deferredAddEvents[index], expected[index]) == 0;
    }

    if (!same) {
        for (uint32 index = 0; index < deferredAddEventCount; ++index) {
            printf("  event[%u] = %s\n", index, deferredAddEvents[index]);
        }
    }

    return same;
}

// 등록·깨우기·켜기를 기록하고 OnRegister가 본 값을 남긴다. 고르면 OnRegister가 실패한다.
class DeferredAddComponent final : public Component {
    ROCKS_NATIVE_TYPE(DeferredAddComponent, Component, 0x6b2e94d1c07a385full, 0xa41f73c95e0b2d68ull)

public:
    using Component::Component;

    int32 placed = 0;
    static inline int32 seenAtRegister = 0;
    static inline bool failRegister = false;

protected:
    Result<void> OnRegister() noexcept override {
        DeferredAddRecord("c.register");
        seenAtRegister = placed;
        if (failRegister) {
            return Result<void>::Failure(DeferredAddRegisterFailure);
        }

        return Result<void>::Success();
    }

    Result<void> OnAwake() noexcept override {
        DeferredAddRecord("c.awake");
        return Result<void>::Success();
    }

    void OnEnable() noexcept override {
        DeferredAddRecord("c.enable");
    }
};

// kind World다(Game — 게임 hook, Editor — 등록까지만).
struct DeferredAddWorld {
    explicit DeferredAddWorld(WorldKind kind = WorldKind::Game) noexcept
        : types(allocator), modules(types, allocator) {
        // 부모 Component가 먼저 있어야 등록된다.
        registered = RegisterWorldTypes(modules).IsOk();
        if (registered) {
            auto token = RegisterNativeClass<DeferredAddComponent>(types);
            registered = token.IsOk();
            if (token) {
                componentToken = token.Value();
                hasToken = true;
            }
        }

        WorldDesc desc;
        desc.name = "DeferredAdd";
        desc.context = {DeferredAddContext, 1};
        desc.timeStep = {DeferredAddStep, 0.25, 8};
        desc.kind = kind;
        auto created = UniquePtr<World>::TryMake(allocator, allocator, types, desc);
        if (created) {
            world = Move(created.Value());
        }
    }

    ~DeferredAddWorld() {
        world.Reset();
        if (hasToken) {
            CHECK(types.Unregister(componentToken).IsOk());
        }

        CHECK(modules.Unregister().IsOk());
        DeferredAddComponent::failRegister = false;
    }

    bool Ready() noexcept {
        return registered && world && world->Initialize().IsOk();
    }

    // Component의 상태다(읽지 못하면 시험 실패와 PendingDestroy).
    ComponentState StateOf(ObjectHandle component) noexcept {
        auto state = world->With<Component>(
            component, [](Component& value) noexcept { return value.GetState(); });
        CHECK(state);
        return state ? state.Value() : ComponentState::PendingDestroy;
    }

    SystemAllocator allocator;
    TypeRegistry types;
    ModuleRegistration modules;
    TypeRegistrationToken componentToken{};
    bool hasToken = false;
    bool registered = false;
    UniquePtr<World> world;
};

} // namespace

// 깨어 있는 Actor: 미뤄 추가는 hook을 부르지 않고, 넣은 값을 OnRegister가 보며, 끝낸 뒤 순서는
// AddComponent와 같다. 두 번 끝내기는 InvalidArgument다.
TEST(WorldDeferredAdd_AwakeActorRegistersPlacedValue) {
    DeferredAddWorld fixture;
    REQUIRE(fixture.Ready());
    World& world = *fixture.world;
    auto actor = world.SpawnActor<Actor>();
    REQUIRE(actor);

    DeferredAddReset();
    auto added = world.AddComponent<DeferredAddComponent>(actor.Value());
    REQUIRE(added);
    const char* const direct[] = {"c.register", "c.awake", "c.enable"};
    CHECK(DeferredAddEventsAre(direct));

    DeferredAddReset();
    DeferredAddComponent::seenAtRegister = 0;
    auto deferred = world.AddComponentDeferred<DeferredAddComponent>(actor.Value());
    REQUIRE(deferred);
    CHECK(deferredAddEventCount == 0u);
    CHECK(fixture.StateOf(deferred.Value()) == ComponentState::Constructed);
    REQUIRE(world.With<DeferredAddComponent>(deferred.Value(),
                                             [](DeferredAddComponent& component) noexcept {
                                                 component.placed = DeferredAddPlacedValue;
                                             }));

    REQUIRE(world.FinishAddingComponent(deferred.Value()));
    CHECK(DeferredAddEventsAre(direct));
    CHECK(DeferredAddComponent::seenAtRegister == DeferredAddPlacedValue);
    CHECK(fixture.StateOf(deferred.Value()) != ComponentState::Constructed);

    auto again = world.FinishAddingComponent(deferred.Value());
    REQUIRE(!again);
    CHECK(again.Error() == ErrorCode::InvalidArgument);
    CHECK(DeferredAddEventsAre(direct));
}

// Constructed Actor: 끝내기는 진행 없이 성공하고 FinishSpawning이 진행한다.
TEST(WorldDeferredAdd_ConstructedActorFinishesWithSpawning) {
    DeferredAddWorld fixture;
    REQUIRE(fixture.Ready());
    World& world = *fixture.world;
    auto actor = world.SpawnActorDeferred<Actor>();
    REQUIRE(actor);

    DeferredAddReset();
    auto deferred = world.AddComponentDeferred<DeferredAddComponent>(actor.Value());
    REQUIRE(deferred);
    REQUIRE(world.FinishAddingComponent(deferred.Value()));
    CHECK(deferredAddEventCount == 0u);
    CHECK(fixture.StateOf(deferred.Value()) == ComponentState::Constructed);

    REQUIRE(world.FinishSpawning(actor.Value()));
    const char* const spawned[] = {"c.register", "c.awake", "c.enable"};
    CHECK(DeferredAddEventsAre(spawned));
}

// 장부 밖 handle은 StaleHandle, 끝내기 전 파괴는 hook 없이 정리된다.
TEST(WorldDeferredAdd_StaleAndDestroyedBeforeFinish) {
    DeferredAddWorld fixture;
    REQUIRE(fixture.Ready());
    World& world = *fixture.world;
    auto actor = world.SpawnActor<Actor>();
    REQUIRE(actor);

    auto stale = world.FinishAddingComponent(actor.Value());
    REQUIRE(!stale);
    CHECK(stale.Error() == ErrorCode::StaleHandle);

    DeferredAddReset();
    auto deferred = world.AddComponentDeferred<DeferredAddComponent>(actor.Value());
    REQUIRE(deferred);
    REQUIRE(world.DestroyComponent(deferred.Value()));
    CHECK(fixture.StateOf(deferred.Value()) == ComponentState::PendingDestroy);
    auto finished = world.FinishAddingComponent(deferred.Value());
    REQUIRE(!finished);
    CHECK(finished.Error() == ErrorCode::InvalidArgument);
    CHECK(deferredAddEventCount == 0u);

    // 정리(Tick) 뒤에는 장부 밖이다.
    REQUIRE(world.Tick(DeferredAddStep));
    auto gone = world.FinishAddingComponent(deferred.Value());
    REQUIRE(!gone);
    CHECK(gone.Error() == ErrorCode::StaleHandle);
    CHECK(deferredAddEventCount == 0u);
}

// 소유 Actor가 파괴 대기면 끝내기는 Destroyed이고 hook을 부르지 않는다.
TEST(WorldDeferredAdd_DestroyedOwnerRefuses) {
    DeferredAddWorld fixture;
    REQUIRE(fixture.Ready());
    World& world = *fixture.world;
    auto actor = world.SpawnActor<Actor>();
    REQUIRE(actor);

    auto deferred = world.AddComponentDeferred<DeferredAddComponent>(actor.Value());
    REQUIRE(deferred);
    DeferredAddReset();
    REQUIRE(world.DestroyActor(actor.Value()));
    auto finished = world.FinishAddingComponent(deferred.Value());
    REQUIRE(!finished);
    CHECK(finished.Error() == ErrorCode::Destroyed);
    CHECK(deferredAddEventCount == 0u);
}

// 편집 World(게임 hook 없음): 끝내기는 등록만 하고 상태는 Constructed로 남지만 두 번 끝내기는
// InvalidArgument다.
TEST(WorldDeferredAdd_EditorWorldFinishesOnce) {
    DeferredAddWorld fixture(WorldKind::Editor);
    REQUIRE(fixture.Ready());
    World& world = *fixture.world;
    auto actor = world.SpawnActor<Actor>();
    REQUIRE(actor);

    DeferredAddReset();
    DeferredAddComponent::seenAtRegister = 0;
    auto deferred = world.AddComponentDeferred<DeferredAddComponent>(actor.Value());
    REQUIRE(deferred);
    REQUIRE(world.With<DeferredAddComponent>(deferred.Value(),
                                             [](DeferredAddComponent& component) noexcept {
                                                 component.placed = DeferredAddPlacedValue;
                                             }));
    REQUIRE(world.FinishAddingComponent(deferred.Value()));
    const char* const registered[] = {"c.register"};
    CHECK(DeferredAddEventsAre(registered));
    CHECK(DeferredAddComponent::seenAtRegister == DeferredAddPlacedValue);
    CHECK(fixture.StateOf(deferred.Value()) == ComponentState::Constructed);

    auto again = world.FinishAddingComponent(deferred.Value());
    REQUIRE(!again);
    CHECK(again.Error() == ErrorCode::InvalidArgument);
    CHECK(DeferredAddEventsAre(registered));
}

// OnRegister 실패: 끝내기가 그 오류이고 Component는 정리 대기다(AddComponent와 같다).
TEST(WorldDeferredAdd_RegisterFailureDestroys) {
    DeferredAddWorld fixture;
    REQUIRE(fixture.Ready());
    World& world = *fixture.world;
    auto actor = world.SpawnActor<Actor>();
    REQUIRE(actor);

    auto deferred = world.AddComponentDeferred<DeferredAddComponent>(actor.Value());
    REQUIRE(deferred);
    DeferredAddComponent::failRegister = true;
    DeferredAddReset();
    auto finished = world.FinishAddingComponent(deferred.Value());
    REQUIRE(!finished);
    CHECK(finished.Error() == DeferredAddRegisterFailure);
    const char* const failed[] = {"c.register"};
    CHECK(DeferredAddEventsAre(failed));
    CHECK(fixture.StateOf(deferred.Value()) == ComponentState::PendingDestroy);
    auto again = world.FinishAddingComponent(deferred.Value());
    REQUIRE(!again);
    CHECK(again.Error() == ErrorCode::InvalidArgument);
}

} // namespace rocks::test::world_deferred_add_component_tests_file
