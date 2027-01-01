#include <Core/Memory/SystemAllocator.h>
#include <Core/Math/Rotator.h>
#include <Core/Memory/UniquePtr.h>
#include <Object/EditObjects.h>
#include <Object/PropertyPath.h>
#include <ObjectSerialization/ObjectGraph.h>
#include <Platform/PlatformMath.h>
#include <TestSupport/Test.h>
#include <World/Level.generated.h>
#include <World/Private/WorldInternal.h>
#include <World/SceneComponent.h>
#include <World/World.h>
#include <World/WorldCreationPermit.h>
#include <World/Actor.generated.h>
#include <World/Component.generated.h>
#include <World/SceneComponent.generated.h>
#include <stdio.h>
#include <string.h>

using namespace rocks;
namespace world_tests_file {

namespace {

// --- hook 기록 ---

// 기록은 문자열 리터럴(정적 수명)만 받는다.
constexpr uint32 MaxEvents = 128;
const char* events[MaxEvents] = {};
uint32 eventCount = 0;

void Record(const char* text) noexcept {
    if (eventCount < MaxEvents) {
        events[eventCount++] = text;
    }
}

void ResetEvents() noexcept {
    eventCount = 0;
}

// 기록된 순서가 expected와 같은지 본다. 다르면 실제 기록을 출력한다.
template <usize Count>
bool EventsAre(const char* const (&expected)[Count]) noexcept {
    bool same = eventCount == Count;
    for (uint32 index = 0; same && index < Count; ++index) {
        same = strcmp(events[index], expected[index]) == 0;
    }

    if (!same) {
        for (uint32 index = 0; index < eventCount; ++index) {
            printf("  event[%u] = %s\n", index, events[index]);
        }
    }

    return same;
}

uint32 CountEvent(const char* text) noexcept {
    uint32 count = 0;
    for (uint32 index = 0; index < eventCount; ++index) {
        count += strcmp(events[index], text) == 0 ? 1u : 0u;
    }

    return count;
}

// --- 시험용 타입 ---

class LoggingComponent : public Component {
    ROCKS_NATIVE_TYPE(LoggingComponent, Component, 0xfb5782f76d854126ull, 0x931d5877944c5b96ull)

public:
    explicit LoggingComponent(Allocator& allocator) noexcept : Component(allocator) {
        PrimaryTick().tick = true;
    }

    Result<void> OnAwake() noexcept override {
        Record("c.awake");
        return Result<void>::Success();
    }

    void OnEnable() noexcept override {
        Record("c.enable");
    }

    void OnStart() noexcept override {
        Record("c.start");
    }

    void OnTick(const TickContext&) noexcept override {
        Record("c.tick");
    }

    void OnDisable() noexcept override {
        Record("c.disable");
    }

    void OnDestroy(EndPlayReason) noexcept override {
        Record("c.destroy");
    }

protected:
    Result<void> OnRegister() noexcept override {
        Record("c.register");
        return Result<void>::Success();
    }

    void OnUnregister() noexcept override {
        Record("c.unregister");
    }
};

class LoggingActor : public Actor {
    ROCKS_NATIVE_TYPE(LoggingActor, Actor, 0xf15fcef171ac4370ull, 0xa61f10f1f070605aull)

public:
    explicit LoggingActor(Allocator& allocator) noexcept : Actor(allocator) {
        PrimaryTick().tick = true;
    }

    Result<void> OnAwake() noexcept override {
        Record("a.awake");
        if (failAwake) {
            return Result<void>::Failure(ErrorCode::DependencyFailed);
        }

        return Result<void>::Success();
    }

    void OnEnable() noexcept override {
        Record("a.enable");
    }

    void OnStart() noexcept override {
        Record("a.start");
    }

    void OnTick(const TickContext&) noexcept override {
        Record("a.tick");
        ++ticks;
        if (!victim.IsNull()) {
            CHECK(GetWorld().DestroyActor(victim).IsOk());
            victim = {};
        }

        if (destroySelf) {
            CHECK(Destroy().IsOk());
        }

        // hook 안에서 World API를 거치지 않고 파괴한다(계약 위반 — 복구 시험).
        if (!bypassVictim.IsNull()) {
            CHECK(GetWorld().Objects().RequestDestroy(GetWorld().Access(), bypassVictim).IsOk());
            bypassVictim = {};
        }
    }

    void OnDisable() noexcept override {
        Record("a.disable");
    }

    void OnDestroy(EndPlayReason) noexcept override {
        Record("a.destroy");
        if (!destroyBypassVictim.IsNull()) {
            CHECK(GetWorld()
                      .Objects()
                      .RequestDestroy(GetWorld().Access(), destroyBypassVictim)
                      .IsOk());
            destroyBypassVictim = {};
        }
    }

    bool IsReadyToStart() const noexcept override {
        return ready;
    }

    static inline bool failAwake = false;
    uint32 ticks = 0;
    ObjectHandle victim;
    ObjectHandle bypassVictim;
    ObjectHandle destroyBypassVictim;
    bool destroySelf = false;
    bool ready = true;
};

// 고정·Late Tick과 pause 정책 시험용이다.
class PhaseActor final : public Actor {
    ROCKS_NATIVE_TYPE(PhaseActor, Actor, 0xbc5246fdc7e44d63ull, 0xa642a8413ec8877eull)

public:
    explicit PhaseActor(Allocator& allocator) noexcept : Actor(allocator) {
        PrimaryTick().tick = true;
        PrimaryTick().fixedTick = true;
        PrimaryTick().lateTick = true;
    }

    void OnTick(const TickContext&) noexcept override {
        ++updates;
    }

    void OnFixedTick(const TickContext& context) noexcept override {
        ++fixedUpdates;
        lastFixedDelta = context.deltaSeconds;
    }

    void OnLateTick(const TickContext&) noexcept override {
        ++lateUpdates;
    }

    uint32 updates = 0;
    uint32 fixedUpdates = 0;
    uint32 lateUpdates = 0;
    double lastFixedDelta = 0.0;
};

class PausedTicker final : public Actor {
    ROCKS_NATIVE_TYPE(PausedTicker, Actor, 0x0d081e2bd12d4e0bull, 0x86101adb6a8f75f8ull)

public:
    explicit PausedTicker(Allocator& allocator) noexcept : Actor(allocator) {
        PrimaryTick().tick = true;
        PrimaryTick().tickWhenPaused = true;
    }

    void OnTick(const TickContext& context) noexcept override {
        ++ticks;
        lastDelta = context.deltaSeconds;
    }

    uint32 ticks = 0;
    double lastDelta = 0.0;
};

// 시작하면 Tick하는 SceneComponent다(우회 파괴된 root의 수리 경로 시험용).
class TickingScene final : public SceneComponent {
    ROCKS_NATIVE_TYPE(TickingScene, SceneComponent, 0xd61e180bbd6a41e4ull, 0x82ed25723bf13553ull)

public:
    explicit TickingScene(Allocator& allocator) noexcept : SceneComponent(allocator) {
        PrimaryTick().tick = true;
    }
};

// 가시성 효과 횟수를 기록한다(WorldEdit 시험 — 미룬 편집 효과).
class VisibilityScene final : public SceneComponent {
    ROCKS_NATIVE_TYPE(VisibilityScene, SceneComponent, 0xbc573e8d5d23462bull, 0xa128bfbab96c0aa6ull)

public:
    explicit VisibilityScene(Allocator& allocator) noexcept : SceneComponent(allocator) {
    }

protected:
    void OnVisibilityChanged() noexcept override {
        Record("s.visibility");
    }
};

struct OrderLog {
    char names[8] = {};
    uint32 count = 0;
};

OrderLog subsystemLog;

class FirstSubsystem final : public WorldSubsystem {
public:
    Result<void> Initialize(World&) noexcept override {
        subsystemLog.names[subsystemLog.count++] = 'F';
        return Result<void>::Success();
    }

    void Deinitialize(World&) noexcept override {
        subsystemLog.names[subsystemLog.count++] = 'f';
    }
};

class SecondSubsystem final : public WorldSubsystem {
public:
    Result<void> Initialize(World& world) noexcept override {
        // 의존 Subsystem은 먼저 초기화되어 있다.
        CHECK(world.GetSubsystem<FirstSubsystem>() != nullptr);
        subsystemLog.names[subsystemLog.count++] = 'S';
        return Result<void>::Success();
    }

    void OnWorldBeginPlay(World&) noexcept override {
        subsystemLog.names[subsystemLog.count++] = 'B';
    }

    void Deinitialize(World&) noexcept override {
        subsystemLog.names[subsystemLog.count++] = 's';
    }
};

// 시험마다 같은 순서로 만드는 환경이다. 수명 순서는 Engine과 같다(Docs/Design/
// ReflectionFoundations.ko.md 9.1절): World(ObjectRegistry) -> native 토큰 해제 ->
// ModuleRegistration -> TypeRegistry. 멤버 선언 역순으로 소멸하므로 ModuleRegistration을
// TypeRegistry 뒤에 둔다. native 파생은 리플렉션 base(Actor·Component)의 dependent이므로 등록
// 역순으로 먼저 해제해야 World 타입의 Unregister가 Busy로 멈추지 않는다.
struct Fixture {
    static constexpr uint32 MaxTokens = 16;

    explicit Fixture(uint64 context = 1, Span<const WorldSubsystemType> subsystems = {},
                     const GcBudget* gcBudget = nullptr) noexcept
        : types(allocator), modules(types, allocator) {
        registered = RegisterWorldTypes(modules).IsOk() && Register<LoggingComponent>() &&
                     Register<LoggingActor>() && Register<PhaseActor>() &&
                     Register<PausedTicker>() && Register<TickingScene>() &&
                     Register<VisibilityScene>();
        WorldDesc desc;
        desc.name = "Test";
        desc.context = {0x574f524c44ull, context};
        desc.timeStep = {1.0 / 60.0, 0.25, 8};
        desc.subsystems = subsystems;
        if (gcBudget != nullptr) {
            desc.gcBudget = *gcBudget;
        }

        // Debug에서 GC cycle마다 Level 클러스터 장부와 소속 불변식(고아 소속)을 검증한다(GC-S7).
        desc.objects.verifyClusterLedger = true;
        desc.objects.verifyClusterOwnership = true;
        auto created = UniquePtr<World>::TryMake(allocator, allocator, types, desc);
        if (created) {
            world = Move(created.Value());
        }
    }

    ~Fixture() {
        world.Reset();
        while (tokenCount != 0) {
            CHECK(types.Unregister(tokens[--tokenCount]).IsOk());
        }

        CHECK(modules.Unregister().IsOk());
    }

    // native 시험 타입을 등록하고 토큰을 남긴다(소멸자가 역순으로 해제한다).
    template <class T>
    bool Register() noexcept {
        if (tokenCount == MaxTokens) {
            return false;
        }

        auto token = RegisterNativeClass<T>(types);
        if (!token) {
            return false;
        }

        tokens[tokenCount++] = token.Value();
        return true;
    }

    template <class T>
    T* Pointer(ObjectHandle handle, Borrow<T>& borrow) noexcept {
        auto resolved = world->Resolve<T>(handle);
        if (!resolved) {
            return nullptr;
        }

        borrow = Move(resolved.Value());
        auto pointer = borrow.Get();
        return pointer ? pointer.Value() : nullptr;
    }

    SystemAllocator allocator;
    TypeRegistry types;
    ModuleRegistration modules;
    TypeRegistrationToken tokens[MaxTokens];
    uint32 tokenCount = 0;
    bool registered = false;
    UniquePtr<World> world;
};

} // namespace

TEST(World_LifecycleHooksFollowDocumentedOrder) {
    ResetEvents();
    Fixture fixture;
    REQUIRE(fixture.registered && fixture.world.Get() != nullptr);
    World& world = *fixture.world;
    REQUIRE(world.Initialize());
    auto actor = world.SpawnActorDeferred<LoggingActor>();
    REQUIRE(actor);
    auto component = world.AddComponent<LoggingComponent>(actor.Value());
    REQUIRE(component);
    // 지연 Spawn 중에는 hook이 없다.
    CHECK(eventCount == 0);
    CHECK(world.GetActorState(actor.Value()).Value() == ActorState::Constructed);
    REQUIRE(world.FinishSpawning(actor.Value()));
    CHECK(world.GetActorState(actor.Value()).Value() == ActorState::Initialized);
    REQUIRE(world.BeginPlay());
    CHECK(world.GetActorState(actor.Value()).Value() == ActorState::Playing);
    REQUIRE(world.Tick(1.0 / 60.0));
    REQUIRE(world.DestroyActor(actor.Value()));
    CHECK(world.DestroyActor(actor.Value()).IsOk()); // 중복 요청은 성공
    REQUIRE(world.Tick(1.0 / 60.0));
    const char* const expected[] = {"c.register", "a.awake",     "c.awake",   "a.enable",
                                    "c.enable",   "c.start",     "a.start",   "a.tick",
                                    "c.tick",     "c.disable",   "a.disable", "c.destroy",
                                    "a.destroy",  "c.unregister"};
    CHECK(EventsAre(expected));
    CHECK(!world.HasActor(actor.Value()));
    // persistent Level의 WorldSettings만 남는다.
    CHECK(world.Stats().actors == 1 && world.Stats().components == 0);
    REQUIRE(world.Shutdown());
}

TEST(World_DeferredActorDoesNotTickUntilFinishedAndStarted) {
    ResetEvents();
    Fixture fixture;
    World& world = *fixture.world;
    REQUIRE(world.Initialize());
    REQUIRE(world.BeginPlay());
    auto actor = world.SpawnActorDeferred<LoggingActor>();
    REQUIRE(actor);
    REQUIRE(world.Tick(0.016));
    CHECK(CountEvent("a.tick") == 0);
    REQUIRE(world.FinishSpawning(actor.Value()));
    CHECK(world.FinishSpawning(actor.Value()).Error() == ErrorCode::InvalidArgument);
    // FinishSpawning 직후에는 아직 시작 전이다. 다음 프레임 시작에서 OnStart 후 Tick한다.
    CHECK(world.GetActorState(actor.Value()).Value() == ActorState::Initialized);
    REQUIRE(world.Tick(0.016));
    CHECK(CountEvent("a.start") == 1 && CountEvent("a.tick") == 1);
    REQUIRE(world.Shutdown());
}

TEST(World_DestroyDuringTickSkipsLaterTicksAndReclaimsStorage) {
    ResetEvents();
    Fixture fixture;
    World& world = *fixture.world;
    REQUIRE(world.Initialize());
    REQUIRE(world.BeginPlay());
    auto killer = world.SpawnActor<LoggingActor>();
    auto victim = world.SpawnActor<LoggingActor>();
    auto selfDestroyer = world.SpawnActor<LoggingActor>();
    REQUIRE(killer && victim && selfDestroyer);
    {
        Borrow<LoggingActor> borrow;
        LoggingActor* pointer = fixture.Pointer(killer.Value(), borrow);
        REQUIRE(pointer != nullptr);
        pointer->victim = victim.Value();
        Borrow<LoggingActor> selfBorrow;
        LoggingActor* self = fixture.Pointer(selfDestroyer.Value(), selfBorrow);
        REQUIRE(self != nullptr);
        self->destroySelf = true;
    }

    REQUIRE(world.Tick(0.016));
    // killer가 먼저 등록되어 먼저 실행되고, 같은 단계의 뒤쪽 victim은 Tick하지 않는다.
    CHECK(CountEvent("a.tick") == 2);
    CHECK(world.HasActor(killer.Value()));
    CHECK(!world.HasActor(victim.Value()) && !world.HasActor(selfDestroyer.Value()));
    CHECK(world.Stats().destroyedTotal == 2);
    // 증분 GC가 몇 프레임에 걸쳐 저장소를 회수한다.
    for (int frame = 0; frame < 20; ++frame) {
        REQUIRE(world.Tick(0.016));
    }

    // 영구 Level·그 WorldSettings와 killer만 남는다.
    CHECK(world.Objects().Stats().liveObjects == 3);
    CHECK(world.Resolve<Actor>(victim.Value()).Error() == ErrorCode::StaleHandle);
    REQUIRE(world.Shutdown());
}

TEST(World_ComponentAddedToPlayingActorStartsNextFrame) {
    ResetEvents();
    Fixture fixture;
    World& world = *fixture.world;
    REQUIRE(world.Initialize());
    REQUIRE(world.BeginPlay());
    auto actor = world.SpawnActor<LoggingActor>();
    REQUIRE(actor);
    REQUIRE(world.Tick(0.016));
    ResetEvents();
    auto component = world.AddComponent<LoggingComponent>(actor.Value());
    REQUIRE(component);
    const char* const added[] = {"c.register", "c.awake", "c.enable"};
    CHECK(EventsAre(added));
    CHECK(world.GetComponentState(component.Value()).Value() == ComponentState::Initialized);
    REQUIRE(world.Tick(0.016));
    CHECK(CountEvent("c.start") == 1 && CountEvent("c.tick") == 1);
    CHECK(world.FindComponent<LoggingComponent>(actor.Value()) == component.Value());
    CHECK(world.FindComponent<SceneComponent>(actor.Value()).IsNull());
    // Component만 파괴하면 Actor는 남는다.
    ResetEvents();
    REQUIRE(world.DestroyComponent(component.Value()));
    REQUIRE(world.Tick(0.016));
    const char* const removed[] = {"a.tick", "c.disable", "c.destroy", "c.unregister"};
    CHECK(EventsAre(removed));
    CHECK(world.Stats().components == 0 && world.HasActor(actor.Value()));
    REQUIRE(world.Shutdown());
}

TEST(World_ComponentsAreOwnedByActorThroughGcEdges) {
    Fixture fixture;
    World& world = *fixture.world;
    REQUIRE(world.Initialize());
    auto actor = world.SpawnActorDeferred<Actor>();
    REQUIRE(actor);
    auto first = world.AddComponent<SceneComponent>(actor.Value());
    auto second = world.AddComponent<Component>(actor.Value());
    REQUIRE(first && second);
    // World는 Level 루트만 보유한다. Actor는 Level의, Component는 Actor의 간선으로 살아 있어야
    // 한다(persistent Level의 WorldSettings 하나를 더 센다).
    REQUIRE(world.Objects().Collect(world.Access()));
    CHECK(world.Objects().Stats().liveObjects == 5);
    CHECK(world.Objects().Stats().roots == 1);
    ObjectHandle handles[4];
    auto listed = world.GetComponents(actor.Value(), handles);
    REQUIRE(listed);
    CHECK(listed.Value() == 2 && handles[0] == first.Value() && handles[1] == second.Value());
    REQUIRE(world.Shutdown());
    CHECK(fixture.world->State() == WorldState::Destroyed);
}

TEST(World_AwakeFailureFailsSpawnWithoutOnDestroy) {
    ResetEvents();
    Fixture fixture;
    World& world = *fixture.world;
    REQUIRE(world.Initialize());
    LoggingActor::failAwake = true;
    auto spawned = world.SpawnActor<LoggingActor>();
    LoggingActor::failAwake = false;
    CHECK(spawned.Error() == ErrorCode::DependencyFailed);
    REQUIRE(world.Tick(0.016));
    CHECK(CountEvent("a.awake") == 1 && CountEvent("a.destroy") == 0);
    // persistent Level의 WorldSettings만 남는다.
    CHECK(world.Stats().actors == 1);
    REQUIRE(world.Shutdown());
}

TEST(World_NotReadyActorWaitsWithoutBlocking) {
    ResetEvents();
    Fixture fixture;
    World& world = *fixture.world;
    REQUIRE(world.Initialize());
    REQUIRE(world.BeginPlay());
    auto actor = world.SpawnActorDeferred<LoggingActor>();
    REQUIRE(actor);
    {
        Borrow<LoggingActor> borrow;
        LoggingActor* pointer = fixture.Pointer(actor.Value(), borrow);
        REQUIRE(pointer != nullptr);
        pointer->ready = false;
    }

    REQUIRE(world.FinishSpawning(actor.Value()));
    for (int frame = 0; frame < 3; ++frame) {
        REQUIRE(world.Tick(0.016));
    }

    CHECK(CountEvent("a.start") == 0 && world.Stats().waitingToStart == 1);
    {
        Borrow<LoggingActor> borrow;
        LoggingActor* pointer = fixture.Pointer(actor.Value(), borrow);
        REQUIRE(pointer != nullptr);
        pointer->ready = true;
    }

    REQUIRE(world.Tick(0.016));
    CHECK(CountEvent("a.start") == 1 && world.Stats().waitingToStart == 0);
    REQUIRE(world.Shutdown());
}

TEST(World_FixedAndLateTicksFollowClock) {
    Fixture fixture;
    World& world = *fixture.world;
    REQUIRE(world.Initialize());
    REQUIRE(world.BeginPlay());
    auto actor = world.SpawnActor<PhaseActor>();
    REQUIRE(actor);
    // 첫 Tick 시작에서 OnStart 후 같은 프레임부터 Tick한다. 30FPS 프레임 3번 = 60Hz 고정 스텝 6번.
    REQUIRE(world.Tick(1.0 / 30.0));
    REQUIRE(world.Tick(1.0 / 30.0));
    REQUIRE(world.Tick(1.0 / 30.0));
    Borrow<PhaseActor> borrow;
    PhaseActor* pointer = fixture.Pointer(actor.Value(), borrow);
    REQUIRE(pointer != nullptr);
    CHECK(pointer->updates == 3 && pointer->lateUpdates == 3);
    CHECK(pointer->fixedUpdates == 6);
    CHECK(pointer->lastFixedDelta > 0.0166 && pointer->lastFixedDelta < 0.0167);
    borrow.Reset();
    REQUIRE(world.Shutdown());
}

TEST(World_PauseRunsOnlyPausedTickersAndSingleStepRunsGameplay) {
    Fixture fixture;
    World& world = *fixture.world;
    REQUIRE(world.Initialize());
    REQUIRE(world.BeginPlay());
    auto normal = world.SpawnActor<PhaseActor>();
    auto ticker = world.SpawnActor<PausedTicker>();
    REQUIRE(normal && ticker);
    REQUIRE(world.Tick(0.016));
    world.SetPaused(true);
    REQUIRE(world.Tick(0.016));
    REQUIRE(world.Tick(0.016));
    {
        Borrow<PhaseActor> phaseBorrow;
        Borrow<PausedTicker> tickerBorrow;
        PhaseActor* phase = fixture.Pointer(normal.Value(), phaseBorrow);
        PausedTicker* paused = fixture.Pointer(ticker.Value(), tickerBorrow);
        REQUIRE(phase != nullptr && paused != nullptr);
        // 첫 프레임(0.016초 < 고정 스텝)에는 가변 Tick만 돌고, pause 프레임 두 번은 아무것도 돌지
        // 않는다.
        CHECK(phase->updates == 1 && phase->fixedUpdates == 0);
        CHECK(paused->ticks == 3 && paused->lastDelta > 0.0159);
    }

    // 단일 스텝 프레임은 pause가 아닌 것처럼 일반 Tick과 고정 스텝 한 번을 실행한다.
    REQUIRE(world.Clock().RequestSingleStep());
    REQUIRE(world.Tick(0.016));
    {
        Borrow<PhaseActor> phaseBorrow;
        PhaseActor* phase = fixture.Pointer(normal.Value(), phaseBorrow);
        REQUIRE(phase != nullptr);
        CHECK(phase->updates == 2 && phase->fixedUpdates == 1);
    }

    REQUIRE(world.Shutdown());
}

// 디버그 pause(에디터 Tryout)는 게임 pause와 따로 있어 에디터 Resume이 게임 pause를 풀지 않는다.
// 단일 스텝 프레임은 두 pause가 모두 켜져 있어도 일반 Tick을 실행한다(엔진 런타임 5.1절).
TEST(World_DebugPauseKeepsGamePauseAndSingleStepIgnoresBoth) {
    Fixture fixture;
    World& world = *fixture.world;
    REQUIRE(world.Initialize());
    REQUIRE(world.BeginPlay());
    auto normal = world.SpawnActor<PhaseActor>();
    auto ticker = world.SpawnActor<PausedTicker>();
    REQUIRE(normal && ticker);
    // 값마다 따로 CHECK해 실패한 값이 보이게 한다.
    const auto counts = [&fixture, &normal, &ticker](uint32 updates, uint32 fixedUpdates,
                                                     uint32 ticks) noexcept {
        Borrow<PhaseActor> phaseBorrow;
        Borrow<PausedTicker> tickerBorrow;
        PhaseActor* phase = fixture.Pointer(normal.Value(), phaseBorrow);
        PausedTicker* paused = fixture.Pointer(ticker.Value(), tickerBorrow);
        REQUIRE(phase != nullptr && paused != nullptr);
        CHECK(phase->updates == updates);
        CHECK(phase->fixedUpdates == fixedUpdates);
        CHECK(paused->ticks == ticks);
        // pause 중 실행 Tick은 늘 unscaled delta를 받는다(디버그 pause도 같다).
        CHECK(paused->lastDelta > 0.0159);
    };

    REQUIRE(world.Tick(0.016));
    counts(1, 0, 1);
    world.SetDebugPaused(true);
    CHECK(world.IsPaused() && world.IsDebugPaused() && !world.IsGamePaused());
    REQUIRE(world.Tick(0.016));
    counts(1, 0, 2);

    // 게임이 스스로 pause한 뒤 에디터가 Resume해도 게임 pause는 남는다.
    world.SetPaused(true);
    world.SetDebugPaused(false);
    CHECK(world.IsPaused() && world.IsGamePaused() && !world.IsDebugPaused());
    REQUIRE(world.Tick(0.016));
    counts(1, 0, 3);

    // 두 pause가 모두 켜져 있어도 단일 스텝 프레임은 일반 Tick과 고정 스텝 한 번을 실행하고,
    // 다음 프레임은 다시 멈춘다.
    world.SetDebugPaused(true);
    REQUIRE(world.Clock().RequestSingleStep());
    REQUIRE(world.Tick(0.016));
    counts(2, 1, 4);
    REQUIRE(world.Tick(0.016));
    counts(2, 1, 5);
    CHECK(world.IsGamePaused() && world.IsDebugPaused());

    // 두 pause를 모두 풀어야 일반 Tick이 돈다.
    world.SetPaused(false);
    REQUIRE(world.Tick(0.016));
    counts(2, 1, 6);
    // 첫 프레임의 누적 0.016초에 이번 0.016초가 더해져 고정 스텝이 한 번 돈다(단일 스텝은 누적을
    // 바꾸지 않는다).
    world.SetDebugPaused(false);
    REQUIRE(world.Tick(0.016));
    counts(3, 2, 7);

    REQUIRE(world.Shutdown());
}

TEST(World_DisabledActorStopsTickingAndGetsEnableHooks) {
    ResetEvents();
    Fixture fixture;
    World& world = *fixture.world;
    REQUIRE(world.Initialize());
    REQUIRE(world.BeginPlay());
    auto actor = world.SpawnActorDeferred<LoggingActor>();
    REQUIRE(actor);
    REQUIRE(world.AddComponent<LoggingComponent>(actor.Value()));
    REQUIRE(world.FinishSpawning(actor.Value()));
    REQUIRE(world.Tick(0.016));
    ResetEvents();
    auto disabled = world.With<Actor>(
        actor.Value(), [](Actor& value) noexcept { return value.SetEnabled(false); });
    REQUIRE(disabled);
    REQUIRE(world.Tick(0.016));
    const char* const off[] = {"c.disable", "a.disable"};
    CHECK(EventsAre(off));
    ResetEvents();
    auto enabled = world.With<Actor>(actor.Value(),
                                     [](Actor& value) noexcept { return value.SetEnabled(true); });
    REQUIRE(enabled);
    REQUIRE(world.Tick(0.016));
    const char* const on[] = {"a.enable", "c.enable", "a.tick", "c.tick"};
    CHECK(EventsAre(on));
    REQUIRE(world.Shutdown());
}

TEST(World_TransformHierarchyComposesAndRejectsCycles) {
    Fixture fixture;
    World& world = *fixture.world;
    REQUIRE(world.Initialize());
    auto actor = world.SpawnActorDeferred<Actor>();
    REQUIRE(actor);
    auto root = world.AddComponent<SceneComponent>(actor.Value());
    auto child = world.AddComponent<SceneComponent>(actor.Value());
    auto grandchild = world.AddComponent<SceneComponent>(actor.Value());
    REQUIRE(root && child && grandchild);
    auto setRoot = world.With<Actor>(
        actor.Value(), [&](Actor& value) noexcept { return value.SetRootComponent(root.Value()); });
    REQUIRE(setRoot);
    auto attach = [&](ObjectHandle node, ObjectHandle parent) noexcept {
        return world.With<SceneComponent>(
            node, [parent](SceneComponent& scene) noexcept { return scene.AttachTo(parent); });
    };
    auto move = [&](ObjectHandle node, double x, double y, double z) noexcept {
        return world.With<SceneComponent>(node, [=](SceneComponent& scene) noexcept {
            return scene.SetRelativeLocation(Vec3d(x, y, z));
        });
    };
    auto location = [&](ObjectHandle node) noexcept {
        return world
            .With<SceneComponent>(
                node, [](SceneComponent& scene) noexcept { return scene.WorldLocation(); })
            .Value();
    };
    REQUIRE(attach(child.Value(), root.Value()));
    REQUIRE(attach(grandchild.Value(), child.Value()));
    REQUIRE(move(root.Value(), 10.0, 0.0, 0.0));
    REQUIRE(move(child.Value(), 0.0, 5.0, 0.0));
    REQUIRE(move(grandchild.Value(), 0.0, 0.0, 1.0));
    CHECK(location(grandchild.Value()) == Vec3d(10.0, 5.0, 1.0));
    // 조상을 옮기면 이미 계산된 자손도 다시 계산된다(dirty 전파).
    REQUIRE(move(root.Value(), 20.0, 0.0, 0.0));
    CHECK(location(grandchild.Value()) == Vec3d(20.0, 5.0, 1.0));
    // 순환과 자기 자신 부착은 거부하고 계층을 유지한다.
    CHECK(attach(root.Value(), grandchild.Value()).Error() == ErrorCode::InvalidArgument);
    CHECK(attach(root.Value(), root.Value()).Error() == ErrorCode::InvalidArgument);
    CHECK(location(grandchild.Value()) == Vec3d(20.0, 5.0, 1.0));
    // SceneComponent가 아닌 대상은 TypeMismatch다.
    auto plain = world.AddComponent<Component>(actor.Value());
    REQUIRE(plain);
    CHECK(attach(child.Value(), plain.Value()).Error() == ErrorCode::TypeMismatch);
    // 중간 노드를 파괴하면 자식은 월드 자리를 지키며 그 위의 노드에 붙는다(ERD210).
    REQUIRE(world.FinishSpawning(actor.Value()));
    REQUIRE(world.DestroyComponent(child.Value()));
    REQUIRE(world.Tick(0.016));
    CHECK(location(grandchild.Value()) == Vec3d(20.0, 5.0, 1.0));
    auto parent = world.With<SceneComponent>(
        grandchild.Value(), [](SceneComponent& scene) noexcept { return scene.Parent(); });
    CHECK(parent && parent.Value() == root.Value());
    REQUIRE(world.Shutdown());
}

// UE 5.8 대조 golden(cm): 부모 상대 Transform = yaw +90°(FRotator(0, 90, 0)), 이동 (0, 0, 50) cm,
// scale 2, 자식 상대 위치 (100, 0, 0) cm. UE 컴포넌트 월드 = NewRelativeTransform * ParentToWorld
// (SceneComponent.cpp:732)이므로 자식 원점은 scale 2 → yaw +90(+X → +Y) → 이동 순으로
// (0, 200, 50) cm다(UE 식 probe — ue-coords 차이표 1.5절). 허용 오차는 quaternion 반올림이 200 cm에
// 곱해지는 크기(C2 Transform 합성 점 오차 1e-12와 같다).
TEST(World_SceneComponentMatchesUeChildTimesParentInCentimeters) {
    Fixture fixture;
    World& world = *fixture.world;
    REQUIRE(world.Initialize());
    auto actor = world.SpawnActorDeferred<Actor>();
    REQUIRE(actor);
    auto parent = world.AddComponent<SceneComponent>(actor.Value());
    auto child = world.AddComponent<SceneComponent>(actor.Value());
    REQUIRE(parent && child);
    auto parentSet = world.With<SceneComponent>(parent.Value(), [](SceneComponent& scene) noexcept {
        const Transform transform(Rotator<double>(0.0, 90.0, 0.0).ToQuaternion(),
                                  Vec3d(0.0, 0.0, 50.0), Vec3d(2.0, 2.0, 2.0));
        return scene.SetRelativeTransform(transform);
    });
    REQUIRE(parentSet);
    auto childSet = world.With<SceneComponent>(child.Value(), [&](SceneComponent& scene) noexcept {
        if (auto attached = scene.AttachTo(parent.Value()); !attached) {
            return attached;
        }
        return scene.SetRelativeLocation(Vec3d(100.0, 0.0, 0.0));
    });
    REQUIRE(childSet);
    auto location = world.With<SceneComponent>(
        child.Value(), [](SceneComponent& scene) noexcept { return scene.WorldLocation(); });
    REQUIRE(location);
    CHECK(location.Value().Equals(Vec3d(0.0, 200.0, 50.0), 1.0e-12));
    auto worldTransform = world.With<SceneComponent>(
        child.Value(), [](SceneComponent& scene) noexcept { return scene.TryWorldTransform(); });
    REQUIRE(worldTransform);
    // 자식의 전방(+X)은 부모 yaw +90에 따라 월드 오른쪽(+Y)을 향하고 scale은 부모의 2다.
    CHECK(worldTransform.Value().rotation.GetForwardVector().Equals(Vec3d::Right(), 1.0e-15));
    CHECK(worldTransform.Value().scale.Equals(Vec3d(2.0, 2.0, 2.0), 1.0e-14));
    REQUIRE(world.Shutdown());
}

TEST(World_MultipleWorldsAreIsolated) {
    ResetEvents();
    Fixture first(10);
    SystemAllocator allocator;
    WorldDesc desc;
    desc.name = "Second";
    desc.context = {0x574f524c44ull, 11};
    auto created = UniquePtr<World>::TryMake(allocator, allocator, first.types, desc);
    REQUIRE(created);
    World& a = *first.world;
    World& b = *created.Value();
    REQUIRE(a.Initialize() && b.Initialize());
    REQUIRE(a.BeginPlay() && b.BeginPlay());
    auto inA = a.SpawnActor<LoggingActor>();
    REQUIRE(inA);
    // 다른 World의 handle은 그 World의 레코드·Registry에 없다.
    CHECK(!b.HasActor(inA.Value()));
    CHECK(b.DestroyActor(inA.Value()).Error() == ErrorCode::StaleHandle);
    CHECK(b.Resolve<Actor>(inA.Value()).Error() == ErrorCode::StaleHandle);
    REQUIRE(b.Tick(0.016));
    CHECK(CountEvent("a.tick") == 0);
    REQUIRE(a.Tick(0.016));
    CHECK(CountEvent("a.tick") == 1);
    REQUIRE(b.Shutdown());
    created.Value().Reset();
    REQUIRE(a.Shutdown());
}

TEST(World_SubsystemsInitializeInDependencyOrderAndShutdownReversed) {
    subsystemLog = {};
    static const SubsystemKey secondDependencies[] = {SubsystemKeyOf<FirstSubsystem>()};
    const WorldSubsystemType types[] = {
        MakeSubsystemType<WorldSubsystem, SecondSubsystem>("Second", secondDependencies),
        MakeSubsystemType<WorldSubsystem, FirstSubsystem>("First")};
    Fixture fixture(20, types);
    World& world = *fixture.world;
    REQUIRE(world.Initialize());
    REQUIRE(world.BeginPlay());
    REQUIRE(world.Shutdown());
    CHECK(subsystemLog.count == 5);
    CHECK(memcmp(subsystemLog.names, "FSBsf", 5) == 0);
}

TEST(World_ShutdownRejectsSpawnAndReleasesAllMemory) {
    SystemAllocator outer;
    {
        Fixture fixture;
        World& world = *fixture.world;
        REQUIRE(world.Initialize());
        REQUIRE(world.BeginPlay());
        for (int index = 0; index < 50; ++index) {
            auto actor = world.SpawnActor<LoggingActor>();
            REQUIRE(actor);
            REQUIRE(world.AddComponent<SceneComponent>(actor.Value()));
        }

        REQUIRE(world.Tick(0.016));
        REQUIRE(world.Shutdown());
        CHECK(world.State() == WorldState::Destroyed);
        CHECK(world.SpawnActor<LoggingActor>().Error() == ErrorCode::ShuttingDown);
        CHECK(world.Tick(0.016).Error() == ErrorCode::ShuttingDown);
        CHECK(world.Shutdown().IsOk());
        fixture.world.Reset();
        CHECK(fixture.allocator.Stats().liveAllocations != 0); // TypeRegistry는 아직 살아 있다
    }

    (void)outer;
}

TEST(World_LevelsOwnActorsAndDestroyingLevelDestroysItsActors) {
    ResetEvents();
    Fixture fixture;
    World& world = *fixture.world;
    CHECK(world.PersistentLevel().IsNull());
    REQUIRE(world.Initialize());
    REQUIRE(world.BeginPlay());
    const ObjectHandle persistent = world.PersistentLevel();
    REQUIRE(!persistent.IsNull());
    auto dungeon = world.CreateLevel("Dungeon");
    REQUIRE(dungeon);
    SpawnParams inDungeon;
    inDungeon.level = dungeon.Value();
    auto orc = world.SpawnActor<LoggingActor>(inDungeon);
    auto goblin = world.SpawnActor<LoggingActor>(inDungeon);
    auto hero = world.SpawnActor<LoggingActor>();
    REQUIRE(orc && goblin && hero);
    CHECK(world.GetActorLevel(orc.Value()).Value() == dungeon.Value());
    CHECK(world.GetActorLevel(hero.Value()).Value() == persistent);
    // BeginPlay 뒤 spawn은 Runtime이라 실행 중 생성 목록에 든다(Docs/Design/Prefab 14.4절).
    auto names = world.With<Level>(dungeon.Value(), [](Level& level) noexcept {
        return level.Name() == StringView("Dungeon") && level.Actors().IsEmpty() &&
               level.SpawnedActors().Size() == 2 && !level.IsPersistent();
    });
    CHECK(names && names.Value());
    CHECK(world.Stats().levels == 2);
    REQUIRE(world.Tick(0.016));

    CHECK(world.DestroyLevel(persistent).Error() == ErrorCode::InvalidArgument);
    REQUIRE(world.DestroyLevel(dungeon.Value()));
    CHECK(world.DestroyLevel(dungeon.Value()).IsOk());
    // 파괴 대기 Level에는 Spawn할 수 없고, 소속 Actor는 즉시 Tick에서 빠진다.
    CHECK(world.SpawnActor<LoggingActor>(inDungeon).Error() == ErrorCode::Destroyed);
    ResetEvents();
    REQUIRE(world.Tick(0.016));
    CHECK(CountEvent("a.tick") == 1 && CountEvent("a.destroy") == 2);
    CHECK(!world.HasActor(orc.Value()) && !world.HasActor(goblin.Value()));
    CHECK(world.HasActor(hero.Value()));
    CHECK(!world.HasLevel(dungeon.Value()) && world.Stats().levels == 1);
    CHECK(world.SpawnActor<LoggingActor>(inDungeon).Error() == ErrorCode::StaleHandle);
    for (int frame = 0; frame < 20; ++frame) {
        REQUIRE(world.Tick(0.016));
    }

    // 영구 Level 루트 하나와 Level·그 WorldSettings·hero만 남는다.
    CHECK(world.Objects().Stats().roots == 1);
    CHECK(world.Objects().Stats().liveObjects == 3);
    REQUIRE(world.Shutdown());
    CHECK(world.PersistentLevel().IsNull() && world.Stats().levels == 0);
}

TEST(World_EmptyLevelIsReleasedImmediatelyOutsideTick) {
    Fixture fixture;
    World& world = *fixture.world;
    REQUIRE(world.Initialize());
    auto empty = world.CreateLevel("Empty");
    REQUIRE(empty);
    REQUIRE(world.DestroyLevel(empty.Value()));
    CHECK(!world.HasLevel(empty.Value()));
    REQUIRE(world.Shutdown());
}

namespace {

// OnAwake·OnStart에서 Component를 추가하는 Actor다.
class BuilderActor final : public Actor {
    ROCKS_NATIVE_TYPE(BuilderActor, Actor, 0x9c3a144c0c4d4505ull, 0xb41cb2d5455ce56full)

public:
    explicit BuilderActor(Allocator& allocator) noexcept : Actor(allocator) {
        PrimaryTick().tick = true;
    }

    Result<void> OnAwake() noexcept override {
        Record("b.awake");
        auto added = GetWorld().AddComponent<LoggingComponent>(Handle());
        if (!added) {
            return Result<void>::Failure(added.Error());
        }

        awakeComponent = added.Value();
        return Result<void>::Success();
    }

    void OnStart() noexcept override {
        Record("b.start");
        auto added = GetWorld().AddComponent<LoggingComponent>(Handle());
        CHECK(added.IsOk());
        if (added) {
            startComponent = added.Value();
        }
    }

    void OnTick(const TickContext&) noexcept override {
        Record("b.tick");
        if (tryReenter) {
            CHECK(GetWorld().Tick(0.016).Error() == ErrorCode::Busy);
            CHECK(GetWorld().Shutdown().Error() == ErrorCode::Busy);
            CHECK(GetWorld().BeginPlay().Error() != ErrorCode::None);
            tryReenter = false;
        }
    }

    ObjectHandle awakeComponent;
    ObjectHandle startComponent;
    bool tryReenter = false;
};

// 잘못된 Tick 설정(OnTick을 Physics 단계로)을 가진 Actor다.
class BadTickActor final : public Actor {
    ROCKS_NATIVE_TYPE(BadTickActor, Actor, 0xc21acd5377604e47ull, 0xa8d34f284a9bd3a5ull)

public:
    explicit BadTickActor(Allocator& allocator) noexcept : Actor(allocator) {
        PrimaryTick().tick = true;
        PrimaryTick().phase = TickPhase::Physics;
    }
};

bool RegisterExtraTypes(Fixture& fixture) noexcept {
    return fixture.Register<BuilderActor>() && fixture.Register<BadTickActor>();
}

} // namespace

TEST(World_ComponentsAddedInsideAwakeAndStartRunFullLifecycle) {
    ResetEvents();
    Fixture fixture;
    REQUIRE(RegisterExtraTypes(fixture));
    World& world = *fixture.world;
    REQUIRE(world.Initialize());
    REQUIRE(world.BeginPlay());
    auto actor = world.SpawnActor<BuilderActor>();
    REQUIRE(actor);
    // OnAwake에서 추가한 Component는 Actor OnAwake 뒤에 등록·Awake·Enable을 받는다.
    const char* const spawned[] = {"b.awake", "c.register", "c.awake", "c.enable"};
    CHECK(EventsAre(spawned));
    ResetEvents();
    REQUIRE(world.Tick(0.016));
    // 시작 단계: 기존 Component -> Actor OnStart -> OnStart 안에서 추가한 Component가 같은 프레임에
    // 시작. Tick은 Actor 뒤에 두 Component(선행 의존).
    const char* const started[] = {"c.start", "b.start", "c.register", "c.awake", "c.enable",
                                   "c.start", "b.tick",  "c.tick",     "c.tick"};
    CHECK(EventsAre(started));
    Borrow<BuilderActor> borrow;
    BuilderActor* builder = fixture.Pointer(actor.Value(), borrow);
    REQUIRE(builder != nullptr);
    const ObjectHandle first = builder->awakeComponent;
    const ObjectHandle second = builder->startComponent;
    borrow.Reset();
    CHECK(world.GetComponentState(first).Value() == ComponentState::Playing);
    CHECK(world.GetComponentState(second).Value() == ComponentState::Playing);
    REQUIRE(world.Shutdown());
}

TEST(World_HooksCannotReenterTickShutdownOrBeginPlay) {
    Fixture fixture;
    REQUIRE(RegisterExtraTypes(fixture));
    World& world = *fixture.world;
    REQUIRE(world.Initialize());
    REQUIRE(world.BeginPlay());
    auto actor = world.SpawnActor<BuilderActor>();
    REQUIRE(actor);
    {
        Borrow<BuilderActor> borrow;
        BuilderActor* builder = fixture.Pointer(actor.Value(), borrow);
        REQUIRE(builder != nullptr);
        builder->tryReenter = true;
    }

    REQUIRE(world.Tick(0.016));
    CHECK(world.State() == WorldState::Playing);
    REQUIRE(world.Shutdown());
}

TEST(World_DisabledActorDefersStartUntilEnabled) {
    ResetEvents();
    Fixture fixture;
    World& world = *fixture.world;
    REQUIRE(world.Initialize());
    REQUIRE(world.BeginPlay());
    auto actor = world.SpawnActorDeferred<LoggingActor>();
    REQUIRE(actor);
    auto disabled = world.With<Actor>(
        actor.Value(), [](Actor& value) noexcept { return value.SetEnabled(false); });
    REQUIRE(disabled);
    REQUIRE(world.FinishSpawning(actor.Value()));
    REQUIRE(world.Tick(0.016));
    CHECK(CountEvent("a.start") == 0 && CountEvent("a.tick") == 0);
    CHECK(world.GetActorState(actor.Value()).Value() == ActorState::Initialized);
    auto enabled = world.With<Actor>(actor.Value(),
                                     [](Actor& value) noexcept { return value.SetEnabled(true); });
    REQUIRE(enabled);
    REQUIRE(world.Tick(0.016));
    CHECK(CountEvent("a.enable") == 1 && CountEvent("a.start") == 1 && CountEvent("a.tick") == 1);
    REQUIRE(world.Shutdown());
}

TEST(World_UnregisteredSceneParentDestructionOrphansChildren) {
    Fixture fixture;
    World& world = *fixture.world;
    REQUIRE(world.Initialize());
    auto actor = world.SpawnActorDeferred<Actor>();
    REQUIRE(actor);
    auto parent = world.AddComponent<SceneComponent>(actor.Value());
    auto child = world.AddComponent<SceneComponent>(actor.Value());
    REQUIRE(parent && child);
    auto attached = world.With<SceneComponent>(child.Value(), [&](SceneComponent& scene) noexcept {
        return scene.AttachTo(parent.Value());
    });
    REQUIRE(attached);
    auto moved = world.With<SceneComponent>(parent.Value(), [](SceneComponent& scene) noexcept {
        return scene.SetRelativeLocation(Vec3d(5.0, 0.0, 0.0));
    });
    REQUIRE(moved);
    auto before = world.With<SceneComponent>(
        child.Value(), [](SceneComponent& scene) noexcept { return scene.WorldLocation(); });
    REQUIRE(before);
    CHECK(before.Value() == Vec3d(5.0, 0.0, 0.0));
    // FinishSpawning 전(OnRegister 전) 파괴여도 계층은 엔진이 정리한다.
    REQUIRE(world.DestroyComponent(parent.Value()));
    REQUIRE(world.Tick(0.016));
    auto after = world.With<SceneComponent>(child.Value(), [](SceneComponent& scene) noexcept {
        return scene.Parent().IsNull() && scene.WorldLocation() == Vec3d(5.0, 0.0, 0.0);
    });
    CHECK(after && after.Value());
    REQUIRE(world.Shutdown());
}

TEST(World_InvalidTickSettingsFailSpawn) {
    Fixture fixture;
    REQUIRE(RegisterExtraTypes(fixture));
    World& world = *fixture.world;
    REQUIRE(world.Initialize());
    CHECK(world.SpawnActor<BadTickActor>().Error() == ErrorCode::InvalidArgument);
    REQUIRE(world.Tick(0.016));
    // persistent Level의 WorldSettings만 남는다.
    CHECK(world.Stats().actors == 1);
    REQUIRE(world.Shutdown());
}

TEST(World_BypassedObjectDestroyIsRepairedByTick) {
    ResetEvents();
    Fixture fixture;
    World& world = *fixture.world;
    REQUIRE(world.Initialize());
    REQUIRE(world.BeginPlay());
    auto actor = world.SpawnActor<LoggingActor>();
    REQUIRE(actor);
    REQUIRE(world.Tick(0.016));
    // 계약 위반: Registry로 직접 파괴한다. World는 다음 Tick에서 레코드를 정리한다(hook 없이).
    REQUIRE(world.Objects().RequestDestroy(world.Access(), actor.Value()));
    REQUIRE(world.Tick(0.016));
    CHECK(!world.HasActor(actor.Value()));
    CHECK(world.Stats().repairedBypasses == 1);
    REQUIRE(world.Shutdown());
}

// Level 클러스터(GC-S7, Docs/Design/GarbageCollectionScale.ko.md 13.3절): 리플렉션
// Actor·Component는 Level 클러스터에 가입하고, 파괴하면 이탈해 회수된다.
TEST(World_LevelClusterJoinsActorsAndComponents) {
    Fixture fixture;
    World& world = *fixture.world;
    REQUIRE(world.Initialize());
    REQUIRE(world.BeginPlay());
    const ObjectStats before = world.Objects().Stats();
    auto actor = world.SpawnActor<Actor>();
    REQUIRE(actor);
    auto scene = world.AddComponent<SceneComponent>(actor.Value());
    REQUIRE(scene);
    CHECK(world.Objects().Stats().clusterMembers == before.clusterMembers + 2);
    for (uint32 frame = 0; frame < 8; ++frame) {
        REQUIRE(world.Tick(0.016));
    }

    CHECK(world.HasActor(actor.Value()));
    REQUIRE(world.DestroyActor(actor.Value()));
    for (uint32 frame = 0; frame < 16; ++frame) {
        REQUIRE(world.Tick(0.016));
    }

    CHECK(world.Objects().Stats().clusterMembers == before.clusterMembers);
    CHECK(!world.Objects().InspectLifecycle(world.Access(), actor.Value()));
    CHECK(!world.Objects().InspectLifecycle(world.Access(), scene.Value()));
    REQUIRE(world.Shutdown());
}

// World API 밖에서 파괴된 Actor(틱 없음)의 Component도 다음 GC cycle 전에 빠짐없이 정리된다
// (Actor 레코드의 Component 목록 — 고아 소속이 남으면 Debug 소속 불변식 검증이 멈춘다).
TEST(World_BypassedActorComponentsLeaveLevelCluster) {
    Fixture fixture;
    World& world = *fixture.world;
    REQUIRE(world.Initialize());
    REQUIRE(world.BeginPlay());
    const ObjectStats before = world.Objects().Stats();
    auto actor = world.SpawnActor<Actor>();
    REQUIRE(actor);
    auto first = world.AddComponent<SceneComponent>(actor.Value());
    auto second = world.AddComponent<SceneComponent>(actor.Value());
    REQUIRE(first && second);
    auto other = world.SpawnActor<Actor>();
    REQUIRE(other);
    REQUIRE(world.Tick(0.016));
    REQUIRE(world.Objects().RequestDestroy(world.Access(), actor.Value()));
    // 틱이 없는 Actor는 Tick이 발견하지 못한다. World API 파괴가 GC cycle을 부르면 그 Begin 전에
    // 정리한다.
    REQUIRE(world.DestroyActor(other.Value()));
    for (uint32 frame = 0; frame < 16; ++frame) {
        REQUIRE(world.Tick(0.016));
    }

    CHECK(!world.HasActor(actor.Value()));
    CHECK(world.Stats().components == 0);
    CHECK(world.Objects().Stats().clusterMembers == before.clusterMembers);
    CHECK(!world.Objects().InspectLifecycle(world.Access(), first.Value()));
    CHECK(!world.Objects().InspectLifecycle(world.Access(), second.Value()));
    REQUIRE(world.Shutdown());
}

namespace {

// Level의 Actor 목록이 기대한 살아 있는 Actor만 정확히 담는지 본다(순서는 정하지 않는다).
// Level 소유 목록 둘(영속 actors·실행 중 생성 spawnedActors — 게임 실행 중 spawn은 뒤에 든다,
// Docs/Design/Prefab 14.4절)을 합쳐 expected와 같은 집합인지 본다.
bool LevelHoldsExactly(World& world, ObjectHandle level,
                       Span<const ObjectHandle> expected) noexcept {
    // 0번 WorldSettings(그 Level의 것)는 빼고 비교한다.
    const ObjectHandle settings = world.LevelWorldSettings(level);
    auto held = world.With<Level>(level, [&](Level& value) noexcept {
        const Span<const ObjectHandle> placed = value.Actors();
        const usize skip =
            !settings.IsNull() && placed.Size() != 0 && placed[0] == settings ? 1 : 0;
        const Span<const ObjectHandle> lists[] = {
            Span<const ObjectHandle>(placed.Data() + skip, placed.Size() - skip),
            value.SpawnedActors()};
        if (lists[0].Size() + lists[1].Size() != expected.Size()) {
            return false;
        }

        for (const ObjectHandle& wanted : expected) {
            uint32 found = 0;
            for (const Span<const ObjectHandle> actors : lists) {
                for (const ObjectHandle& actor : actors) {
                    found += actor == wanted ? 1u : 0u;
                }
            }

            if (found != 1) {
                return false;
            }
        }

        return true;
    });
    return held && held.Value();
}

} // namespace

// 같은 Level에서 끝 원소를 포함해 여럿을 World 밖에서 파괴한다. 바꿔 떼기가 옮기는 끝 원소도 파괴
// 요청 상태이므로, 옮긴 칸을 다시 검증하면 떼기가 실패해 목록에 좀비 handle이 남는다
// (EngineRuntime 4.5절 RemoveReferenceAtSwap).
TEST(World_SeveralBypassedActorsIncludingLastLeaveLevelArray) {
    Fixture fixture;
    World& world = *fixture.world;
    REQUIRE(world.Initialize());
    REQUIRE(world.BeginPlay());
    const ObjectHandle level = world.PersistentLevel();
    constexpr uint32 Count = 6;
    ObjectHandle actors[Count];
    for (uint32 index = 0; index < Count; ++index) {
        // 틱 있는 Actor(Tick이 발견)와 틱 없는 Actor(파괴 요청 목록만 발견)를 섞는다.
        auto spawned =
            index % 2 == 0 ? world.SpawnActor<LoggingActor>() : world.SpawnActor<Actor>();
        REQUIRE(spawned);
        actors[index] = spawned.Value();
    }

    REQUIRE(LevelHoldsExactly(world, level, Span<const ObjectHandle>(actors, Count)));
    REQUIRE(world.Tick(0.016));
    // 처음 파괴하는 칸을 떼면 끝 원소(5번)가 그 자리로 옮겨지고, 5번 자신도 파괴 요청 상태다.
    const uint32 bypassed[] = {1, 5, 4, 2};
    for (uint32 index : bypassed) {
        REQUIRE(world.Objects().RequestDestroy(world.Access(), actors[index]));
    }

    REQUIRE(world.Tick(0.016));
    const ObjectHandle survivors[] = {actors[0], actors[3]};
    CHECK(LevelHoldsExactly(world, level, survivors));
    for (uint32 index : bypassed) {
        CHECK(!world.HasActor(actors[index]));
    }

    for (uint32 frame = 0; frame < 16; ++frame) {
        REQUIRE(world.Tick(0.016));
    }

    for (uint32 index : bypassed) {
        CHECK(!world.Objects().InspectLifecycle(world.Access(), actors[index]));
    }

    CHECK(LevelHoldsExactly(world, level, survivors));
    CHECK(world.HasActor(actors[0]) && world.HasActor(actors[3]));
    REQUIRE(world.Shutdown());
}

// 우회 파괴와 DestroyActor가 같은 프레임에 겹친다. DestroyActor가 떼는 칸에 우회 파괴된 끝 원소가
// 옮겨 와도 두 Actor 모두 목록에서 빠지고 회수된다.
TEST(World_BypassedAndWorldDestroyInSameFrameLeaveLevelArray) {
    Fixture fixture;
    World& world = *fixture.world;
    REQUIRE(world.Initialize());
    REQUIRE(world.BeginPlay());
    auto dungeon = world.CreateLevel("Dungeon");
    REQUIRE(dungeon);
    SpawnParams inDungeon;
    inDungeon.level = dungeon.Value();
    constexpr uint32 Count = 5;
    ObjectHandle actors[Count];
    for (uint32 index = 0; index < Count; ++index) {
        auto spawned = world.SpawnActor<LoggingActor>(inDungeon);
        REQUIRE(spawned);
        actors[index] = spawned.Value();
    }

    REQUIRE(world.Tick(0.016));
    // 끝 원소(4번)를 우회 파괴한 뒤 첫 원소(0번)를 World로 파괴한다. 실행 중 파괴(Tick 안)도
    // 겹치도록 1번 Tick이 3번을 파괴한다.
    REQUIRE(world.Objects().RequestDestroy(world.Access(), actors[4]));
    REQUIRE(world.DestroyActor(actors[0]));
    {
        Borrow<LoggingActor> borrow;
        LoggingActor* killer = fixture.Pointer(actors[1], borrow);
        REQUIRE(killer != nullptr);
        killer->victim = actors[3];
    }

    REQUIRE(world.Tick(0.016));
    const ObjectHandle survivors[] = {actors[1], actors[2]};
    CHECK(LevelHoldsExactly(world, dungeon.Value(), survivors));
    for (uint32 frame = 0; frame < 16; ++frame) {
        REQUIRE(world.Tick(0.016));
    }

    const uint32 destroyed[] = {0, 3, 4};
    for (uint32 index : destroyed) {
        CHECK(!world.HasActor(actors[index]));
        CHECK(!world.Objects().InspectLifecycle(world.Access(), actors[index]));
    }

    CHECK(LevelHoldsExactly(world, dungeon.Value(), survivors));
    // Level 파괴도 남은 목록만 정리한다(좀비 handle이 있으면 파괴할 Actor를 찾지 못한다).
    REQUIRE(world.DestroyLevel(dungeon.Value()));
    for (uint32 frame = 0; frame < 16; ++frame) {
        REQUIRE(world.Tick(0.016));
    }

    CHECK(!world.HasLevel(dungeon.Value()));
    CHECK(!world.Objects().InspectLifecycle(world.Access(), actors[1]));
    CHECK(!world.Objects().InspectLifecycle(world.Access(), actors[2]));
    REQUIRE(world.Shutdown());
}

namespace {

// OnStart에서 다른 Actor를 활성화하는 Actor다(시작 처리 중 hook이 시작 큐를 바꾸는 경로).
class EnablerActor final : public Actor {
    ROCKS_NATIVE_TYPE(EnablerActor, Actor, 0x5d0e3a7f1c2b4e91ull, 0x8f4a6b2c9d1e7a35ull)

public:
    explicit EnablerActor(Allocator& allocator) noexcept : Actor(allocator) {
    }

    void OnStart() noexcept override {
        Record("e.start");
        auto enabled = GetWorld().With<Actor>(
            target, [](Actor& value) noexcept { return value.SetEnabled(true); });
        CHECK(enabled.IsOk());
    }

    static inline ObjectHandle target;
};

} // namespace

// 꺼진 채 시작을 미룬 Actor를 같은 시작 처리의 다른 Actor OnStart가 켜면, 시작 큐에 다시 들어가
// 다음 프레임에 시작한다(큐에서 빠진 채 남지 않는다).
TEST(World_ActorEnabledInsideStartHookIsRequeued) {
    ResetEvents();
    Fixture fixture;
    REQUIRE(fixture.Register<EnablerActor>());
    World& world = *fixture.world;
    REQUIRE(world.Initialize());
    REQUIRE(world.BeginPlay());
    auto sleeper = world.SpawnActorDeferred<LoggingActor>();
    REQUIRE(sleeper);
    auto disabled = world.With<Actor>(
        sleeper.Value(), [](Actor& value) noexcept { return value.SetEnabled(false); });
    REQUIRE(disabled);
    REQUIRE(world.FinishSpawning(sleeper.Value()));
    // 시작 큐 순서: sleeper(꺼져 있어 미룬다) -> enabler(OnStart가 sleeper를 켠다).
    EnablerActor::target = sleeper.Value();
    auto enabler = world.SpawnActor<EnablerActor>();
    REQUIRE(enabler);
    REQUIRE(world.Tick(0.016));
    CHECK(CountEvent("e.start") == 1);
    CHECK(CountEvent("a.enable") == 1 && CountEvent("a.start") == 0);
    CHECK(world.GetActorState(sleeper.Value()).Value() == ActorState::Initialized);
    CHECK(world.Stats().waitingToStart == 1);
    REQUIRE(world.Tick(0.016));
    CHECK(CountEvent("a.start") == 1 && CountEvent("a.tick") == 1);
    CHECK(world.GetActorState(sleeper.Value()).Value() == ActorState::Playing);
    CHECK(world.Stats().waitingToStart == 0);
    EnablerActor::target = {};
    REQUIRE(world.Shutdown());
}

// Level 객체 자체를 World API 밖에서 파괴한다(GC idle 중, GC cycle 진행 중, 같은 프레임에 그
// Level의 Actor를 DestroyActor). World는 그 Level을 파괴 대기로 정리하고 소속 Actor를 모두
// 정리한다(엔진 런타임 7.4절 — 복구는 매 프레임 GC step 전).
TEST(World_BypassedLevelDestroyIsRepaired) {
    for (uint32 mode = 0; mode < 3; ++mode) {
        // slice마다 객체 하나만 처리해 GC cycle이 여러 Tick에 걸치게 한다.
        GcBudget budget;
        budget.maxObjects = 1;
        budget.maxNanoseconds = 0;
        Fixture fixture(1, {}, &budget);
        World& world = *fixture.world;
        REQUIRE(world.Initialize());
        REQUIRE(world.BeginPlay());
        auto dungeon = world.CreateLevel("Dungeon");
        REQUIRE(dungeon);
        SpawnParams inDungeon;
        inDungeon.level = dungeon.Value();
        ObjectHandle actors[4];
        for (ObjectHandle& actor : actors) {
            auto spawned = world.SpawnActor<LoggingActor>(inDungeon);
            REQUIRE(spawned);
            actor = spawned.Value();
        }

        auto hero = world.SpawnActor<LoggingActor>();
        REQUIRE(hero);
        REQUIRE(world.Tick(0.016));
        if (mode == 1) {
            // 다른 Actor 파괴로 GC cycle을 시작시키고 Marking 중에 Level을 우회 파괴한다.
            auto extra = world.SpawnActor<Actor>();
            REQUIRE(extra);
            REQUIRE(world.DestroyActor(extra.Value()));
            for (uint32 frame = 0; frame < 64 && world.Objects().CollectionPhase() == GcPhase::Idle;
                 ++frame) {
                REQUIRE(world.Tick(0.016));
            }

            REQUIRE(world.Objects().CollectionPhase() != GcPhase::Idle);
        }

        REQUIRE(world.Objects().RequestDestroy(world.Access(), dungeon.Value()));
        if (mode == 2) {
            // 복구 전에 그 Level의 Actor를 World로 파괴한다(Level 배열을 빌릴 수 없어도 정리된다).
            REQUIRE(world.DestroyActor(actors[3]));
            REQUIRE(world.DestroyActor(actors[0]));
        }

        for (uint32 frame = 0; frame < 32; ++frame) {
            REQUIRE(world.Tick(0.016));
        }

        for (const ObjectHandle& actor : actors) {
            CHECK(!world.HasActor(actor));
            CHECK(!world.Objects().InspectLifecycle(world.Access(), actor));
        }

        CHECK(!world.HasLevel(dungeon.Value()));
        CHECK(world.HasActor(hero.Value()));
        CHECK(world.Stats().levels == 1);
        REQUIRE(world.Shutdown());
    }
}

// Tick hook과 OnDestroy hook 안에서도 World API 밖 파괴가 일어난다. 대상(틱 없는 Actor)은 Level
// 배열이 붙잡고 있어 World 정리 전에는 회수되지 않으므로, 다음 복구(같은 프레임 끝 GC step 전)가
// 정리한다.
TEST(World_BypassInsideHooksIsRepaired) {
    Fixture fixture;
    World& world = *fixture.world;
    REQUIRE(world.Initialize());
    REQUIRE(world.BeginPlay());
    auto ticker = world.SpawnActor<LoggingActor>();
    auto dying = world.SpawnActor<LoggingActor>();
    auto first = world.SpawnActor<Actor>();
    auto second = world.SpawnActor<Actor>();
    REQUIRE(ticker && dying && first && second);
    REQUIRE(world.Tick(0.016));
    {
        Borrow<LoggingActor> borrow;
        LoggingActor* actor = fixture.Pointer(ticker.Value(), borrow);
        REQUIRE(actor != nullptr);
        actor->bypassVictim = first.Value();
    }

    {
        Borrow<LoggingActor> borrow;
        LoggingActor* actor = fixture.Pointer(dying.Value(), borrow);
        REQUIRE(actor != nullptr);
        actor->destroyBypassVictim = second.Value();
    }

    REQUIRE(world.DestroyActor(dying.Value()));
    REQUIRE(world.Tick(0.016));
    CHECK(!world.HasActor(first.Value()) && !world.HasActor(second.Value()));
    for (uint32 frame = 0; frame < 16; ++frame) {
        REQUIRE(world.Tick(0.016));
    }

    CHECK(!world.Objects().InspectLifecycle(world.Access(), first.Value()));
    CHECK(!world.Objects().InspectLifecycle(world.Access(), second.Value()));
    const ObjectHandle survivors[] = {ticker.Value()};
    CHECK(LevelHoldsExactly(world, world.PersistentLevel(), survivors));
    REQUIRE(world.Shutdown());
}

// Component만 World API 밖에서 파괴한다(틱 없는 SceneComponent와 틱 있는 Component). 소유 Actor는
// 살아 있다. 복구가 그 Component를 소유 Actor 목록·클러스터에서 떼어 회수한다.
TEST(World_BypassedComponentIsRepaired) {
    Fixture fixture;
    World& world = *fixture.world;
    REQUIRE(world.Initialize());
    REQUIRE(world.BeginPlay());
    const ObjectStats before = world.Objects().Stats();
    auto actor = world.SpawnActor<Actor>();
    REQUIRE(actor);
    auto kept = world.AddComponent<SceneComponent>(actor.Value());
    auto quiet = world.AddComponent<SceneComponent>(actor.Value());
    auto ticking = world.AddComponent<LoggingComponent>(actor.Value());
    auto removed = world.AddComponent<SceneComponent>(actor.Value());
    REQUIRE(kept && quiet && ticking && removed);
    REQUIRE(world.Tick(0.016));
    const uint32 repairedBefore = world.Stats().repairedBypasses;
    REQUIRE(world.Objects().RequestDestroy(world.Access(), quiet.Value()));
    REQUIRE(world.Objects().RequestDestroy(world.Access(), ticking.Value()));
    // World API 파괴는 우회 파괴로 세지 않는다(정리가 회수 요청 전에 Component 색인에서 뺀다).
    REQUIRE(world.DestroyComponent(removed.Value()));
    for (uint32 frame = 0; frame < 16; ++frame) {
        REQUIRE(world.Tick(0.016));
    }

    ObjectHandle listed[4];
    auto count = world.GetComponents(actor.Value(), listed);
    REQUIRE(count);
    CHECK(count.Value() == 1 && listed[0] == kept.Value());
    CHECK(world.Stats().components == 1);
    CHECK(!world.Objects().InspectLifecycle(world.Access(), quiet.Value()));
    CHECK(!world.Objects().InspectLifecycle(world.Access(), ticking.Value()));
    CHECK(!world.Objects().InspectLifecycle(world.Access(), removed.Value()));
    CHECK(world.Objects().Stats().clusterMembers == before.clusterMembers + 2);
    CHECK(world.Stats().repairedBypasses == repairedBefore + 2);
    REQUIRE(world.Shutdown());
}

// Level을 PinForEncode로 고정한 채 Tick하면 그 프레임의 Actor 정리에서 Level 배열 떼기가 Busy이고
// World는 Fatal한다. 그 메시지는 계약(고정도 Tick 전에 반환)을 밝혀야 한다(판정 함수 — 매 프레임
// Level을 훑지 않고 떼기 시점의 Busy로만 판정한다). Busy가 실제로 고정에서 오는 것은 Registry 시험
// ObjectRefArray_RemoveAtSwapMovesLastWithoutRevalidating이 본다.
TEST(World_LevelEncodePinDetachFailureNamesTheContract) {
    const char* const pinned = detail::LevelDetachFailureMessage(ErrorCode::Busy);
    const char* const other = detail::LevelDetachFailureMessage(ErrorCode::InvalidArgument);
    REQUIRE(pinned != nullptr && other != nullptr);
    CHECK(strstr(pinned, "PinForEncode") != nullptr);
    CHECK(strstr(pinned, "before Tick") != nullptr);
    CHECK(strstr(other, "PinForEncode") == nullptr);
    CHECK(strcmp(pinned, other) != 0);
}

TEST(World_MassShutdownReleasesThousandsOfActors) {
    Fixture fixture;
    World& world = *fixture.world;
    REQUIRE(world.Initialize());
    REQUIRE(world.BeginPlay());
    auto level = world.CreateLevel("Bulk");
    REQUIRE(level);
    SpawnParams params;
    params.level = level.Value();
    for (uint32 index = 0; index < 3000; ++index) {
        auto actor = world.SpawnActor<Actor>(index % 2 == 0 ? SpawnParams{} : params);
        REQUIRE(actor);
        REQUIRE(world.AddComponent<SceneComponent>(actor.Value()));
    }

    REQUIRE(world.Tick(0.016));
    // persistent Level의 WorldSettings 하나를 더 센다.
    CHECK(world.Stats().actors == 3001 && world.Stats().components == 3000);
    REQUIRE(world.DestroyLevel(level.Value()));
    REQUIRE(world.Tick(0.016));
    CHECK(world.Stats().actors == 1501 && !world.HasLevel(level.Value()));
    REQUIRE(world.Shutdown());
    CHECK(world.Stats().actors == 0 && world.Stats().components == 0);
}

namespace {

// Trace가 방문한 handle 수를 센다.
struct TraceCount {
    ObjectHandle target;
    uint32 total = 0;
    uint32 hits = 0;

    static void Record(void* state, ObjectHandle handle) noexcept {
        auto& count = *static_cast<TraceCount*>(state);
        ++count.total;
        count.hits += handle == count.target ? 1u : 0u;
    }
};

// 진행 중인 증분 수집을 끝내고 회수할 것이 없을 때까지 전체 수집한다.
bool CollectNow(World& world) noexcept {
    ObjectRegistry& objects = world.Objects();
    if (objects.CollectionPhase() == GcPhase::Marking &&
        !objects.CancelCollection(world.Access())) {
        return false;
    }

    for (uint32 attempt = 0; attempt < 64 && objects.CollectionPhase() != GcPhase::Idle;
         ++attempt) {
        if (!objects.StepCollection(world.Access(), GcBudget{1u << 20, 0})) {
            return false;
        }
    }

    for (uint32 attempt = 0; attempt < 8; ++attempt) {
        auto collected = objects.Collect(world.Access());
        if (!collected) {
            return false;
        }

        if (collected.Value().reclaimed == 0) {
            return true;
        }
    }

    return false;
}

} // namespace

// native 시험 파생(ROCKS_NATIVE_TYPE)은 리플렉션 base(Actor·Component·SceneComponent)를 B8a 경로로
// 등록한다: base의 WorldOnly와 필드를 물려받고, 자기 C++ 상태를 모르므로 completeFieldLayout·
// parallelTraceSafe는 거짓이다(Docs/Design/ReflectionFoundations.ko.md 9.1절).
TEST(World_NativeDerivedTypesInheritReflectedBase) {
    Fixture fixture;
    REQUIRE(fixture.registered);
    REQUIRE(RegisterExtraTypes(fixture));
    struct Expected {
        TypeId id;
        TypeId base;
        usize fields;
    };

    // 에디터 데이터 빌드는 Actor에 편집 전용 필드가 일곱 더 있다(label —
    // LevelPackage 6.1절, runtimeGrid·spatiallyLoaded·worldLayers — WorldStreaming 2.3절, folderId
    // — RocksStrata 46.3절).
    // HLOD 값 둘(includeInHlod·hlodLayer — Hlod 2.3절)도 편집 전용이다.
    constexpr usize ActorEditorFields = ROCKS_WITH_EDITOR_DATA ? 7 : 0;
    // Component에도 편집 전용 이름(componentLabel)이 하나 더 있다(Docs/Design/RocksStrata 47장
    // CT3).
    constexpr usize ComponentEditorFields = ROCKS_WITH_EDITOR_DATA ? 1 : 0;
    const Expected expected[] = {
        // 상속 필드 수다(Actor 16·Component 4·SceneComponent 17 — 태그 31.4절·Actor 이벤트 셋
        // PhysicsModule 7.1.14절·영속 Entity ID WorldEditing 2.1절·Actor 마커 셋
        // WorldSettings 3.4.1절 포함).
        {NativeTypeIdOf<LoggingComponent>(), ObjectTypeIdOf<Component>(),
         4 + ComponentEditorFields},
        {NativeTypeIdOf<LoggingActor>(), ObjectTypeIdOf<Actor>(), 21 + ActorEditorFields},
        {NativeTypeIdOf<PhaseActor>(), ObjectTypeIdOf<Actor>(), 21 + ActorEditorFields},
        {NativeTypeIdOf<PausedTicker>(), ObjectTypeIdOf<Actor>(), 21 + ActorEditorFields},
        {NativeTypeIdOf<BuilderActor>(), ObjectTypeIdOf<Actor>(), 21 + ActorEditorFields},
        {NativeTypeIdOf<BadTickActor>(), ObjectTypeIdOf<Actor>(), 21 + ActorEditorFields},
        {NativeTypeIdOf<TickingScene>(), ObjectTypeIdOf<SceneComponent>(),
         17 + ComponentEditorFields},
    };
    for (const Expected& entry : expected) {
        auto lease = fixture.types.Acquire(entry.id);
        REQUIRE(lease);
        const TypeSchema& schema = lease.Value().Schema();
        CHECK(HasFlag(schema.flags, TypeFlags::WorldOnly));
        CHECK(schema.baseType == entry.base);
        CHECK(schema.fields.Size() == entry.fields);
        CHECK(!lease.Value().Ops().completeFieldLayout);
        CHECK(!lease.Value().Ops().parallelTraceSafe);
    }
}

// native 파생 Actor의 Component는 리플렉션 base의 생성 Trace(RegisterNativeClass 사슬이 Actor에서
// 멈춘다)로 살아 있다: World 루트(Level) 외에 아무것도 붙잡지 않아도 전체 수집에서 회수되지 않고,
// 등록된 trace가 components와 root를 방문한다.
TEST(World_NativeDerivedActorKeepsComponentsAliveThroughGeneratedTrace) {
    Fixture fixture;
    World& world = *fixture.world;
    REQUIRE(world.Initialize());
    auto actor = world.SpawnActorDeferred<LoggingActor>();
    REQUIRE(actor);
    auto scene = world.AddComponent<TickingScene>(actor.Value());
    auto logging = world.AddComponent<LoggingComponent>(actor.Value());
    REQUIRE(scene && logging);
    auto rooted = world.With<Actor>(actor.Value(), [&](Actor& value) noexcept {
        return value.SetRootComponent(scene.Value());
    });
    REQUIRE(rooted);
    REQUIRE(CollectNow(world));
    // Level·WorldSettings·Actor·Component 둘이다.
    CHECK(world.Objects().Stats().liveObjects == 5);
    CHECK(world.Resolve<TickingScene>(scene.Value()).IsOk());
    CHECK(world.Resolve<LoggingComponent>(logging.Value()).IsOk());
    {
        auto lease = fixture.types.Acquire(NativeTypeIdOf<LoggingActor>());
        Borrow<LoggingActor> borrow;
        LoggingActor* pointer = fixture.Pointer(actor.Value(), borrow);
        REQUIRE(lease && pointer != nullptr);
        TraceCount count;
        count.target = scene.Value();
        TraceVisitor visitor(&count, &TraceCount::Record);
        lease.Value().Ops().trace(*pointer, visitor);
        // root 한 번 + components 둘(root는 components 안에도 있다).
        CHECK(count.total == 3 && count.hits == 2);
    }

    REQUIRE(world.Shutdown());
}

// native 파생 Actor·Component가 든 Level 그래프는 리플렉션 조상 배치로 저장된다(native 파생은 영속
// 상태를 더하지 않는다 — RuntimeTypeOps::ancestorFieldLayout, LevelPackage 3.6절). 다시 읽으면
// 같은 native 타입이다.
TEST(World_NativeDerivedActorLevelSavesWithAncestorLayout) {
    Fixture fixture;
    World& world = *fixture.world;
    REQUIRE(world.Initialize());
    auto level = world.CreateLevel("Mixed");
    REQUIRE(level);
    SpawnParams params;
    params.level = level.Value();
    auto reflected = world.SpawnActorDeferred<Actor>(params);
    auto native = world.SpawnActorDeferred<LoggingActor>(params);
    REQUIRE(reflected && native);
    REQUIRE(world.AddComponent<LoggingComponent>(reflected.Value()));
    auto saved = SaveObjectGraph(fixture.allocator, world.Objects(), world.Access(), level.Value());
    REQUIRE(saved);
    {
        auto permit = world.BeginExternalCreation();
        REQUIRE(permit);
        ObjectGraphLoadOptions loadOptions;
        loadOptions.worldOnlyCreationKey = permit.Value().CreationKey();
        auto loaded = LoadObjectGraph(fixture.allocator, world.Objects(), fixture.types,
                                      world.Access(), saved.Value().View(), loadOptions);
        permit.Value().Release();
        REQUIRE(loaded);
        // 읽은 Level의 Actor 둘 가운데 하나가 native 타입이고, Component도 native 타입을 유지한다.
        ObjectHandle actors[2];
        usize actorCount = 0;
        REQUIRE(world.With<Level>(loaded.Value().Handle(), [&](Level& value) noexcept {
            actorCount = value.Actors().Size();
            for (usize index = 0; index < actorCount && index < 2; ++index) {
                actors[index] = value.Actors()[index];
            }

            return Result<void>::Success();
        }));
        REQUIRE(actorCount == 2);
        usize nativeActors = 0;
        usize nativeComponents = 0;
        for (const ObjectHandle actor : actors) {
            nativeActors += world.Objects().Resolve<LoggingActor>(world.Access(), actor) ? 1 : 0;
            REQUIRE(world.With<Actor>(actor, [&](Actor& value) noexcept {
                for (const ObjectHandle component : value.Components()) {
                    nativeComponents +=
                        world.Objects().Resolve<LoggingComponent>(world.Access(), component) ? 1
                                                                                             : 0;
                }

                return Result<void>::Success();
            }));
        }

        CHECK(nativeActors == 1);
        CHECK(nativeComponents == 1);
    }

    REQUIRE(world.Shutdown());
}

// Registry로 직접 파괴(우회)된 root Component는 Tick의 수리 경로가 목록 간선과 함께 대표도 비운다:
// 강한 참조 root가 파괴된 객체의 저장소를 붙잡지 않아 회수된다(좀비가 남지 않는다).
TEST(World_BypassedRootComponentDestroyClearsRoot) {
    Fixture fixture;
    World& world = *fixture.world;
    REQUIRE(world.Initialize());
    REQUIRE(world.BeginPlay());
    auto actor = world.SpawnActorDeferred<Actor>();
    REQUIRE(actor);
    auto scene = world.AddComponent<TickingScene>(actor.Value());
    REQUIRE(scene);
    auto rooted = world.With<Actor>(actor.Value(), [&](Actor& value) noexcept {
        return value.SetRootComponent(scene.Value());
    });
    REQUIRE(rooted);
    REQUIRE(world.FinishSpawning(actor.Value()));
    REQUIRE(world.Tick(0.016));
    REQUIRE(world.GetComponentState(scene.Value()).Value() == ComponentState::Playing);
    REQUIRE(world.Objects().RequestDestroy(world.Access(), scene.Value()));
    REQUIRE(world.Tick(0.016));
    CHECK(world.Stats().repairedBypasses == 1);
    auto root = world.With<Actor>(actor.Value(),
                                  [](Actor& value) noexcept { return value.RootComponent(); });
    CHECK(root && root.Value().IsNull());
    ObjectHandle listed[2];
    auto count = world.GetComponents(actor.Value(), listed);
    CHECK(count && count.Value() == 0);
    REQUIRE(CollectNow(world));
    CHECK(world.Resolve<SceneComponent>(scene.Value()).Error() == ErrorCode::StaleHandle);
    REQUIRE(world.Shutdown());
}

// World 공통 필드 편집 경로(Docs/Design/WorldEditing.ko.md 3장 WE3b): enabled·tickSettings·가시성·
// 절대 플래그 편집이 setter를 지나 효과(활성 전환·Tick 다시 등록·가시성·변환 전파)를 미뤘다가
// FlushDeferredEditEffects가 하고, 실행 중 API는 같은 setter를 지나 바로 하며 대기열을 쓰지 않는다.
// 무효 Tick 설정과 게임 World Static의 절대 플래그 편집, Registry 참조 필드 쓰기는 거부한다.
TEST(WorldEdit_CommonFieldsDeferEffectsAndMatchRuntimeApis) {
    ResetEvents();
    Fixture fixture;
    REQUIRE(fixture.registered && fixture.world.Get() != nullptr);
    World& world = *fixture.world;
    REQUIRE(world.Initialize());
    auto actor = world.SpawnActor<LoggingActor>();
    REQUIRE(actor);
    auto scene = world.AddComponent<VisibilityScene>(actor.Value());
    REQUIRE(scene);
    REQUIRE(world.BeginPlay());
    ResetEvents();
    auto actorType = fixture.types.Acquire(ObjectTypeIdOf<Actor>());
    auto sceneType = fixture.types.Acquire(ObjectTypeIdOf<SceneComponent>());
    REQUIRE(actorType && sceneType);
    const ObjectHandle actors[] = {actor.Value()};
    const ObjectHandle scenes[] = {scene.Value()};
    PropertyPathBuffer path;
    auto boolValue = [&](bool value) noexcept {
        FieldValue result(fixture.allocator);
        result.kind = ValueKind::Bool;
        result.boolean = value;
        return result;
    };
    auto edit = [&](Span<const ObjectHandle> targets, const FieldValue& value) noexcept {
        return EditField(world.Objects(), world.Access(), targets, path.View(), value,
                         EditChangeKind::Committed, EditOrigin::User);
    };

    // enabled: 쓰기 동안 OnDisable이 돌지 않고 flush가 한 번 부른다. 같은 값은 대기열에 넣지
    // 않는다.
    REQUIRE(ParsePropertyPath(actorType.Value(), StringView("enabled"), path));
    auto edited = edit(actors, boolValue(false));
    REQUIRE(edited);
    CHECK(edited.Value().written == 1);
    CHECK(CountEvent("a.disable") == 0);
    CHECK(world.DeferredEditEffectCount() == 1);
    world.FlushDeferredEditEffects();
    CHECK(CountEvent("a.disable") == 1);
    CHECK(world.DeferredEditEffectCount() == 0);
    REQUIRE(edit(actors, boolValue(false)));
    CHECK(world.DeferredEditEffectCount() == 0);
    // undo는 상자를 되쓰고 Apply가 전환을 미룬다(편집 전 값 true로 돌아간다).
    {
        REQUIRE(world.With<Actor>(actor.Value(),
                                  [](Actor& value) noexcept { return value.SetEnabled(true); }));
        CHECK(CountEvent("a.enable") == 1);
        DetachedValue before(world.Objects().ObjectAllocator());
        const Guid field = path.View().steps[0].fieldId;
        REQUIRE(CaptureUndoValue(world.Objects(), world.Access(), actor.Value(), field, before));
        REQUIRE(edit(actors, boolValue(false)));
        world.FlushDeferredEditEffects();
        CHECK(CountEvent("a.disable") == 2);
        const Guid fields[] = {field};
        DetachedValue* const boxes[] = {&before};
        const UndoTarget targets[] = {
            {actor.Value(), Span<const Guid>(fields, 1), Span<DetachedValue* const>(boxes, 1)}};
        auto undone =
            ApplyUndo(world.Objects(), world.Access(), Span<const UndoTarget>(targets, 1));
        REQUIRE(undone);
        CHECK(world.DeferredEditEffectCount() == 1);
        CHECK(CountEvent("a.enable") == 1);
        world.FlushDeferredEditEffects();
        CHECK(CountEvent("a.enable") == 2);
        REQUIRE(world.With<Actor>(actor.Value(),
                                  [](Actor& value) noexcept { return value.SetEnabled(false); }));
        ResetEvents();
    }

    // 실행 중 API는 같은 setter를 지나 바로 전환한다.
    REQUIRE(world.With<Actor>(actor.Value(),
                              [](Actor& value) noexcept { return value.SetEnabled(true); }));
    CHECK(CountEvent("a.enable") == 1);
    CHECK(world.DeferredEditEffectCount() == 0);

    // tickSettings: tick을 끄면 flush가 Update Tick 등록을 푼다.
    const TickPoint update{actor.Value(), TickHook::Update};
    CHECK(world.GetTickEffectivePhase(update).IsOk());
    REQUIRE(ParsePropertyPath(actorType.Value(), StringView("tickSettings.tick"), path));
    edited = edit(actors, boolValue(false));
    REQUIRE(edited);
    CHECK(edited.Value().written == 1);
    CHECK(world.GetTickEffectivePhase(update).IsOk());
    world.FlushDeferredEditEffects();
    CHECK(!world.GetTickEffectivePhase(update));
    edited = edit(actors, boolValue(true));
    REQUIRE(edited);
    world.FlushDeferredEditEffects();
    CHECK(world.GetTickEffectivePhase(update).IsOk());
    // 무효 설정(음수 간격)은 TickSettings Validate가 거부한다(대기열 그대로).
    REQUIRE(ParsePropertyPath(actorType.Value(), StringView("tickSettings.intervalSeconds"), path));
    FieldValue negative(fixture.allocator);
    negative.kind = ValueKind::Float64;
    negative.float64 = -1.0;
    auto rejected = edit(actors, negative);
    CHECK(!rejected || rejected.Value().failed == 1);
    CHECK(world.DeferredEditEffectCount() == 0);
    // 실행 중 API(SetTickPriority)는 등록을 직접 고치고 다시 등록을 미루지 않는다.
    REQUIRE(world.SetTickPriority(actor.Value(), 5));
    CHECK(world.DeferredEditEffectCount() == 0);
    auto priority = world.With<Actor>(
        actor.Value(), [](Actor& value) noexcept { return value.GetTickSettings().priority; });
    CHECK(priority && priority.Value() == 5);

    // visible: Render 상태·OnVisibilityChanged를 미뤘다가 flush가 한다. 편집이 대기 중일 때 값이
    // 그대로인 실행 중 호출(SetHiddenInGame(false))이 와도 미룬 효과를 잃지 않는다.
    ResetEvents();
    REQUIRE(ParsePropertyPath(sceneType.Value(), StringView("visible"), path));
    edited = edit(scenes, boolValue(false));
    REQUIRE(edited);
    CHECK(world.DeferredEditEffectCount() == 1);
    CHECK(CountEvent("s.visibility") == 0);
    REQUIRE(world.With<SceneComponent>(
        scene.Value(), [](SceneComponent& value) noexcept { value.SetHiddenInGame(false); }));
    world.FlushDeferredEditEffects();
    CHECK(CountEvent("s.visibility") == 1);
    auto visible = world.With<SceneComponent>(
        scene.Value(), [](SceneComponent& value) noexcept { return value.IsVisible(); });
    CHECK(visible && !visible.Value());
    // hiddenInGame도 같은 길이고, 실행 중 SetVisibility는 바로 효과를 낸다.
    REQUIRE(ParsePropertyPath(sceneType.Value(), StringView("hiddenInGame"), path));
    REQUIRE(edit(scenes, boolValue(true)));
    world.FlushDeferredEditEffects();
    CHECK(CountEvent("s.visibility") == 2);
    REQUIRE(world.With<SceneComponent>(
        scene.Value(), [](SceneComponent& value) noexcept { value.SetVisibility(true); }));
    CHECK(CountEvent("s.visibility") == 3);
    CHECK(world.DeferredEditEffectCount() == 0);

    // Component enabled: 전환을 미뤘다가 flush가 한다(Component는 OnDisable 기록이 없어 값으로
    // 본다).
    REQUIRE(ParsePropertyPath(sceneType.Value(), StringView("enabled"), path));
    REQUIRE(edit(scenes, boolValue(false)));
    CHECK(world.DeferredEditEffectCount() == 1);
    world.FlushDeferredEditEffects();
    auto componentEnabled = world.With<SceneComponent>(
        scene.Value(), [](SceneComponent& value) noexcept { return value.IsEnabled(); });
    CHECK(componentEnabled && !componentEnabled.Value());

    // 절대 플래그: 변환 전파를 미루고, 실행 중 SetAbsolute는 같은 값을 쓴다.
    REQUIRE(ParsePropertyPath(sceneType.Value(), StringView("absoluteScale"), path));
    edited = edit(scenes, boolValue(true));
    REQUIRE(edited);
    CHECK(world.DeferredEditEffectCount() == 1);
    world.FlushDeferredEditEffects();
    REQUIRE(world.With<SceneComponent>(scene.Value(), [](SceneComponent& value) noexcept {
        CHECK(value.IsAbsoluteScale());
        return value.SetAbsolute(false, false, false);
    }));
    CHECK(world.DeferredEditEffectCount() == 0);
    // 게임 World에서 시작한 Static Component의 절대 플래그 편집은 BeforeEdit가 거부한다.
    REQUIRE(world.With<SceneComponent>(scene.Value(), [](SceneComponent& value) noexcept {
        value.SetMobility(ComponentMobility::Static);
    }));
    CHECK(!edit(scenes, boolValue(true)));
    CHECK(world.DeferredEditEffectCount() == 0);

    // Registry 참조 필드(rootComponent)는 setter가 없어 쓰기가 거부된다.
    REQUIRE(ParsePropertyPath(actorType.Value(), StringView("rootComponent"), path));
    FieldValue reference(fixture.allocator);
    reference.kind = ValueKind::ObjectReference;
    reference.reference = scene.Value();
    auto blocked = edit(actors, reference);
    CHECK(!blocked || blocked.Value().failed == 1);

    // 파괴 요청된 Actor의 편집은 BeforeEdit가 거부한다(실행 중 API와 같다).
    REQUIRE(world.DestroyActor(actor.Value()));
    CHECK(world.GetActorState(actor.Value()).Value() == ActorState::PendingDestroy);
    REQUIRE(ParsePropertyPath(actorType.Value(), StringView("enabled"), path));
    auto destroyedEdit = edit(actors, boolValue(false));
    CHECK(!destroyedEdit || destroyedEdit.Value().written == 0);
    auto stillEnabled =
        world.With<Actor>(actor.Value(), [](Actor& value) noexcept { return value.IsEnabled(); });
    CHECK(stillEnabled && stillEnabled.Value());
    CHECK(world.DeferredEditEffectCount() == 0);
    REQUIRE(world.Shutdown());
}

// Rocks Strata 37.14절 4b STD232: Tick하지 않는 편집 World(Initialize만 함)는 UpdateEditorFrame
// 한 번으로 미룬 편집 효과를 끝낸다. 남은 일 판정이 참에서 거짓이 되고, Created World는 거부한다.
TEST(WorldEdit_UpdateEditorFrameFlushesWithoutTick) {
    ResetEvents();
    Fixture fixture;
    REQUIRE(fixture.registered && fixture.world.Get() != nullptr);
    World& world = *fixture.world;
    auto early = world.UpdateEditorFrame(0.0);
    REQUIRE(!early);
    CHECK(early.Error() == ErrorCode::InvalidArgument);

    REQUIRE(world.Initialize());
    auto actor = world.SpawnActor<LoggingActor>();
    REQUIRE(actor);
    auto scene = world.AddComponent<VisibilityScene>(actor.Value());
    REQUIRE(scene);
    REQUIRE(world.UpdateEditorFrame(0.0));
    ResetEvents();
    CHECK(!world.HasPendingFrameUpdates());

    auto sceneType = fixture.types.Acquire(ObjectTypeIdOf<SceneComponent>());
    REQUIRE(sceneType);
    PropertyPathBuffer path;
    REQUIRE(ParsePropertyPath(sceneType.Value(), StringView("visible"), path));
    FieldValue hidden(fixture.allocator);
    hidden.kind = ValueKind::Bool;
    hidden.boolean = false;
    const ObjectHandle scenes[] = {scene.Value()};
    auto edited = EditField(world.Objects(), world.Access(), scenes, path.View(), hidden,
                            EditChangeKind::Committed, EditOrigin::User);
    REQUIRE(edited);
    CHECK(edited.Value().written == 1);
    CHECK(CountEvent("s.visibility") == 0);
    CHECK(world.HasPendingFrameUpdates());

    REQUIRE(world.UpdateEditorFrame(0.0));
    CHECK(CountEvent("s.visibility") == 1);
    CHECK(world.DeferredEditEffectCount() == 0);
    CHECK(!world.HasPendingFrameUpdates());
    // 할 일이 없으면 다시 불러도 아무것도 하지 않는다.
    REQUIRE(world.UpdateEditorFrame(0.0));
    CHECK(CountEvent("s.visibility") == 1);
    REQUIRE(world.Shutdown());
}

// Rocks Strata 37.18절 STD278: 편집 World의 프레임 갱신은 시계만 진행한다(UE LEVELTICK_TimeOnly).
// LastStep이 그 프레임 delta가 되고 Tick 함수는 불리지 않는다. 음수 delta는 시계를 그대로 둔다.
TEST(WorldEdit_UpdateEditorFrameAdvancesClockWithoutTicks) {
    ResetEvents();
    Fixture fixture;
    REQUIRE(fixture.registered && fixture.world.Get() != nullptr);
    World& world = *fixture.world;
    REQUIRE(world.Initialize());
    REQUIRE(world.SpawnActor<LoggingActor>());
    constexpr double FrameSeconds = 0.125;
    REQUIRE(world.UpdateEditorFrame(FrameSeconds));
    REQUIRE(world.UpdateEditorFrame(FrameSeconds));
    CHECK(world.Clock().UnscaledTimeSeconds() == FrameSeconds * 2.0);
    CHECK(world.LastStep().unscaledDeltaSeconds == FrameSeconds);
    CHECK(CountEvent("a.tick") == 0);

    auto negative = world.UpdateEditorFrame(-1.0);
    REQUIRE(!negative);
    CHECK(negative.Error() == ErrorCode::InvalidArgument);
    CHECK(world.Clock().UnscaledTimeSeconds() == FrameSeconds * 2.0);
    CHECK(world.LastStep().unscaledDeltaSeconds == FrameSeconds);
    REQUIRE(world.Shutdown());
}

// 17.3절 ERD236: 편집 World에서도 저장하지 않는 Actor는 Level의 실행 중 생성 목록에 든다.
TEST(WorldEdit_TransientActorsStayOutOfTheSavedList) {
    Fixture fixture;
    REQUIRE(fixture.registered && fixture.world.Get() != nullptr);
    World& world = *fixture.world;
    REQUIRE(world.Initialize());
    const auto counts = [&](usize& saved, usize& spawned) noexcept {
        return world
            .With<Level>(world.PersistentLevel(),
                         [&](Level& level) noexcept {
                             saved = level.Actors().Size();
                             spawned = level.SpawnedActors().Size();
                         })
            .IsOk();
    };
    usize savedBefore = 0;
    usize spawnedBefore = 0;
    REQUIRE(counts(savedBefore, spawnedBefore));
    SpawnParams params;
    params.transient = true;
    auto actor = world.SpawnActor<Actor>(params);
    REQUIRE(actor);
    usize saved = 0;
    usize spawned = 0;
    REQUIRE(counts(saved, spawned));
    CHECK(saved == savedBefore && spawned == spawnedBefore + 1);
    auto origin = world.Objects().GetOrigin(world.Access(), actor.Value());
    REQUIRE(origin);
    CHECK(origin.Value() == ObjectOrigin::Runtime);
    auto ordinary = world.SpawnActor<Actor>();
    REQUIRE(ordinary);
    CHECK(world.IsTransientActor(actor.Value()) && !world.IsTransientActor(ordinary.Value()));
    REQUIRE(world.DestroyActor(ordinary.Value()));
    REQUIRE(world.DestroyActor(actor.Value()));
    REQUIRE(world.Settle());
    CHECK(!world.IsTransientActor(actor.Value()));
    REQUIRE(counts(saved, spawned));
    CHECK(saved == savedBefore && spawned == spawnedBefore);
    REQUIRE(world.Shutdown());
}

// 43.12절 ERD235: 렌더 연결이 넣은 카메라 위치가 다음에 넣을 때까지 남는다. 유한하지 않은 위치는
// 거리 계산을 망치므로 빠진다.
TEST(World_ViewLocationsKeepTheLastFrame) {
    Fixture fixture;
    REQUIRE(fixture.registered && fixture.world.Get() != nullptr);
    World& world = *fixture.world;
    CHECK(world.ViewLocations().IsEmpty());
    const Vec3d first[] = {
        Vec3d(1.0, 2.0, 3.0),
        Vec3d(platform::PlatformMath::QuietNaN<double>(), 0.0, 0.0),
        Vec3d(4.0, 5.0, 6.0),
    };
    REQUIRE(world.SetViewLocations(first));
    REQUIRE(world.ViewLocations().Size() == 2);
    CHECK(world.ViewLocations()[0] == first[0] && world.ViewLocations()[1] == first[2]);
    REQUIRE(world.SetViewLocations(Span<const Vec3d>(first, 1)));
    CHECK(world.ViewLocations().Size() == 1);
}

} // namespace world_tests_file
