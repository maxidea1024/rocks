#include <Base/InitializerList.h>
#include <Core/Diagnostics/LogSystem.h>
#include <Core/Diagnostics/RuntimeLogSink.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Object/ObjectSlotHold.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/Component.generated.h>
#include <World/Level.generated.h>
#include <World/World.h>
#include <World/WorldTypes.h>
#include <stdio.h>
#include <string.h>

// 스크립트 진입 안 변경 지연 시험이다(Docs/Design/EngineRuntime 7.4절 ERD104, ScriptRuntime 12장
// 15절 EI3b2 D1). 스크립트 bridge는 시험 hook이 BeginScriptEntry·EndScriptEntry로 모사한다.
using namespace rocks;
namespace world_deferred_change_tests_file {

namespace {

// 실행 기록은 "<표지><종류>" 두 글자다: u = OnTick, e = OnEnable, x = OnDisable, d = OnDestroy.
constexpr uint32 MaxLog = 128;
char logText[MaxLog * 2 + 1] = {};
uint32 logCount = 0;

void Record(char tag, char kind) noexcept {
    if (logCount < MaxLog) {
        logText[logCount * 2] = tag;
        logText[logCount * 2 + 1] = kind;
        ++logCount;
        logText[logCount * 2] = '\0';
    }
}

void ResetLog() noexcept {
    logCount = 0;
    logText[0] = '\0';
}

bool LogIs(const char* expected) noexcept {
    const bool same = strcmp(logText, expected) == 0;
    if (!same) {
        printf("  log = \"%s\", expected \"%s\"\n", logText, expected);
    }

    return same;
}

World* hookWorld = nullptr;
// 정리 hook이 마지막으로 Spawn한 Actor다.
ObjectHandle spawnedOnDestroy = {};
// OnEnable hook이 Spawn한 Actor 수다.
uint32 spawnedOnEnable = 0;

Result<void> SetActorEnabledOf(World& world, ObjectHandle actor, bool enabled) noexcept {
    return world.With<Actor>(
        actor, [enabled](Actor& value) noexcept { return value.SetEnabled(enabled); });
}

Result<void> SetComponentEnabledOf(World& world, ObjectHandle component, bool enabled) noexcept {
    return world.With<Component>(
        component, [enabled](Component& value) noexcept { return value.SetEnabled(enabled); });
}

// 정리가 끝나 World에서 사라진 대상은 상태 조회가 실패한다(Constructed는 쓰지 않는 표지다).
ActorState StateOf(World& world, ObjectHandle actor) noexcept {
    auto state = world.GetActorState(actor);
    return state ? state.Value() : ActorState::Constructed;
}

ComponentState StateOfComponent(World& world, ObjectHandle component) noexcept {
    auto state = world.GetComponentState(component);
    return state ? state.Value() : ComponentState::Constructed;
}

bool IsGone(World& world, ObjectHandle actor) noexcept {
    return !world.GetActorState(actor);
}

bool IsComponentGone(World& world, ObjectHandle component) noexcept {
    return !world.GetComponentState(component);
}

bool EnabledOf(World& world, ObjectHandle actor) noexcept {
    auto enabled =
        world.With<Actor>(actor, [](Actor& value) noexcept { return value.IsEnabled(); });
    return enabled && enabled.Value();
}

class DeferActor final : public Actor {
    ROCKS_NATIVE_TYPE(DeferActor, Actor, 0x3c81f5a27d094e6bull, 0x96d2e4b1083fa75cull)

public:
    explicit DeferActor(Allocator& allocator) noexcept : Actor(allocator) {
    }

    void Configure(char value, bool ticks, int32 priority, bool fixed) noexcept {
        tag = value;
        PrimaryTick().tick = ticks;
        PrimaryTick().fixedTick = fixed;
        PrimaryTick().priority = priority;
    }

    void OnFixedTick(const TickContext&) noexcept override {
        Record(tag, 'f');
        // 스크립트 Fixed hook(진입 안)이 낸 비활성화는 그 고정 스텝 끝에 적용된다.
        if (!fixedTarget.IsNull()) {
            hookWorld->BeginScriptEntry();
            CHECK(SetActorEnabledOf(*hookWorld, fixedTarget, false).IsOk());
            hookWorld->EndScriptEntry();
            fixedTarget = {};
        }
    }

    void OnTick(const TickContext&) noexcept override {
        Record(tag, 'u');
        if (tickTarget.IsNull()) {
            return;
        }

        // 스크립트 hook(진입 안)이면 대상은 이 단계 끝까지 그대로다. C++ Tick이면 즉시다.
        if (scriptTick) {
            hookWorld->BeginScriptEntry();
        }

        if (tickTargetIsComponent) {
            CHECK(hookWorld->DestroyComponent(tickTarget).IsOk());
            stateAfterRequest = static_cast<uint8>(StateOfComponent(*hookWorld, tickTarget));
        } else {
            CHECK(hookWorld->DestroyActor(tickTarget).IsOk());
            stateAfterRequest = static_cast<uint8>(StateOf(*hookWorld, tickTarget));
        }

        if (scriptTick) {
            hookWorld->EndScriptEntry();
        }

        tickTarget = {};
    }

    void OnEnable() noexcept override {
        Record(tag, 'e');
        // 적용 중 hook의 Spawn은 큐 용량을 늘린다(적용 중인 큐는 다시 할당하지 않아야 한다).
        for (uint32 index = 0; index < spawnOnEnable; ++index) {
            CHECK(hookWorld->SpawnActor<DeferActor>().IsOk());
            ++spawnedOnEnable;
        }

        if (!enableChain.IsNull()) {
            CHECK(SetActorEnabledOf(*hookWorld, enableChain, true).IsOk());
        }
    }

    void OnDisable() noexcept override {
        Record(tag, 'x');
        if (!disableDestroys.IsNull()) {
            // C++ hook(진입 밖)이지만 적용 중이므로 다음 round 몫이다.
            CHECK(hookWorld->DestroyActor(disableDestroys).IsOk());
            stateAfterRequest = static_cast<uint8>(StateOf(*hookWorld, disableDestroys));
        }

        if (!disableChain.IsNull()) {
            CHECK(SetActorEnabledOf(*hookWorld, disableChain, false).IsOk());
        }

        // 종료 정리의 Disable hook(스크립트 모사)이 새 Actor를 Spawn해 끈다. 다른 Actor는 모두 이미
        // 파괴 대기라 큐에 들어가지 않으므로, 큐에 들어가는 대상은 새로 Spawn한 Actor뿐이다.
        if (spawnOnDisable) {
            hookWorld->BeginScriptEntry();
            auto spawned = hookWorld->SpawnActor<DeferActor>();
            CHECK(spawned.IsOk());
            if (spawned) {
                CHECK(SetActorEnabledOf(*hookWorld, spawned.Value(), false).IsOk());
                CHECK(hookWorld->DeferredChangeCount() == 1);
            }

            hookWorld->EndScriptEntry();
            // 종료 정리 중에는 진입 끝도 적용하지 않는다.
            CHECK(hookWorld->DeferredChangeCount() == 1);
            spawnOnDisable = false;
        }
    }

    void OnDestroy(EndPlayReason) noexcept override {
        Record(tag, 'd');
        if (!scriptOnDestroy) {
            return;
        }

        // 정리 hook(스크립트 Destroy hook 모사)의 요청은 정리 round 경계에 적용된다.
        hookWorld->BeginScriptEntry();
        if (!destroyTarget.IsNull()) {
            CHECK(hookWorld->DestroyActor(destroyTarget).IsOk());
            CHECK(StateOf(*hookWorld, destroyTarget) == ActorState::Playing);
        }

        if (!disableTarget.IsNull()) {
            CHECK(SetActorEnabledOf(*hookWorld, disableTarget, false).IsOk());
        }

        // 같은 정리 집합의 대상(이미 파괴 대기)은 큐 없이 성공이다.
        if (!pendingTarget.IsNull()) {
            CHECK(SetActorEnabledOf(*hookWorld, pendingTarget, false).IsOk());
            CHECK(hookWorld->DestroyActor(pendingTarget).IsOk());
            CHECK(hookWorld->DeferredChangeCount() == pendingQueued);
        }

        if (spawnAndDisable) {
            auto spawned = hookWorld->SpawnActor<DeferActor>();
            CHECK(spawned.IsOk());
            if (spawned) {
                ::world_deferred_change_tests_file::spawnedOnDestroy = spawned.Value();
                (void)hookWorld->With<DeferActor>(
                    spawned.Value(), [](DeferActor& value) noexcept { value.tag = 'N'; });
                CHECK(SetActorEnabledOf(*hookWorld, spawned.Value(), false).IsOk());
            }
        }

        hookWorld->EndScriptEntry();
    }

    char tag = '?';
    ObjectHandle tickTarget = {};
    bool tickTargetIsComponent = false;
    bool scriptTick = false;
    ObjectHandle disableDestroys = {};
    ObjectHandle disableChain = {};
    ObjectHandle enableChain = {};
    ObjectHandle fixedTarget = {};
    uint32 spawnOnEnable = 0;
    bool spawnOnDisable = false;
    bool scriptOnDestroy = false;
    ObjectHandle destroyTarget = {};
    ObjectHandle disableTarget = {};
    ObjectHandle pendingTarget = {};
    usize pendingQueued = 0;
    bool spawnAndDisable = false;
    uint8 stateAfterRequest = 0;
};

class DeferComponent final : public Component {
    ROCKS_NATIVE_TYPE(DeferComponent, Component, 0xa4e07c19b52d38f1ull, 0x5f3b96e2c71d0a84ull)

public:
    explicit DeferComponent(Allocator& allocator) noexcept : Component(allocator) {
        PrimaryTick().tick = true;
    }

    void OnTick(const TickContext&) noexcept override {
        Record(tag, 'u');
    }

    void OnEnable() noexcept override {
        Record(tag, 'e');
    }

    void OnDisable() noexcept override {
        Record(tag, 'x');
    }

    void OnDestroy(EndPlayReason) noexcept override {
        Record(tag, 'd');
    }

    char tag = 'c';
};

// 지연 변경 진단을 센다(Manual 모드 LogSystem에 붙여 Pump로 받는다).
class ChangeLogCounter final : public RuntimeLogSink {
public:
    Result<void> Write(const LogEvent& event) noexcept override {
        if (event.level == LogLevel::Warning && Contains(event.message, "carry over")) {
            ++carried;
        } else if (event.level == LogLevel::Info &&
                   Contains(event.message, "caught up after carrying over")) {
            ++caughtUp;
        } else if (Contains(event.message, "could not be applied")) {
            ++failed;
        } else if (event.level == LogLevel::Info && Contains(event.message, "dropped")) {
            ++dropped;
        }

        return Result<void>::Success();
    }

    static bool Contains(StringView text, const char* needle) noexcept {
        const usize length = strlen(needle);
        for (usize start = 0; start + length <= text.ByteCount(); ++start) {
            if (memcmp(text.Data() + start, needle, length) == 0) {
                return true;
            }
        }

        return false;
    }

    uint32 carried = 0;
    uint32 caughtUp = 0;
    uint32 failed = 0;
    uint32 dropped = 0;
};

// 진단을 받는 LogSystem이다(World보다 먼저 만들고 나중에 지운다).
struct LogCapture {
    LogCapture() noexcept : logs(allocator, Config()) {
        started = logs.Start().IsOk() && logs.AddSink(counter).IsOk();
    }

    static LogSystemConfig Config() noexcept {
        LogSystemConfig config;
        config.mode = LogMode::Manual;
        config.globalMinimum = LogLevel::Debug;
        return config;
    }

    ChangeLogCounter counter;
    SystemAllocator allocator;
    LogSystem logs;
    bool started = false;
};

// WorldTests.cpp의 Fixture와 같은 수명 순서다.
struct Fixture {
    static constexpr uint32 MaxTokens = 4;

    Fixture() noexcept : types(allocator), modules(types, allocator) {
        registered = RegisterWorldTypes(modules).IsOk() && Register<DeferActor>() &&
                     Register<DeferComponent>();
        WorldDesc desc;
        desc.name = "Test";
        desc.context = {0x574f524c44ull, 11};
        desc.timeStep = {1.0 / 60.0, 0.25, 8};
        auto created = UniquePtr<World>::TryMake(allocator, allocator, types, desc);
        if (created) {
            world = Move(created.Value());
        }

        hookWorld = world.Get();
        ResetLog();
    }

    ~Fixture() {
        world.Reset();
        hookWorld = nullptr;
        while (tokenCount != 0) {
            CHECK(types.Unregister(tokens[--tokenCount]).IsOk());
        }

        CHECK(modules.Unregister().IsOk());
    }

    template <class T>
    bool Register() noexcept {
        auto token = RegisterNativeClass<T>(types);
        if (!token || tokenCount == MaxTokens) {
            return false;
        }

        tokens[tokenCount++] = token.Value();
        return true;
    }

    bool Begin() noexcept {
        return world->Initialize().IsOk() && world->BeginPlay().IsOk();
    }

    ObjectHandle Spawn(char tag, bool ticks = false, int32 priority = 0, ObjectHandle level = {},
                       bool fixed = false) noexcept {
        SpawnParams params;
        params.level = level;
        auto actor = world->SpawnActorDeferred<DeferActor>(params);
        if (!actor) {
            return {};
        }

        auto configured = world->With<DeferActor>(actor.Value(), [&](DeferActor& value) noexcept {
            value.Configure(tag, ticks, priority, fixed);
        });
        if (!configured || !world->FinishSpawning(actor.Value())) {
            return {};
        }

        return actor.Value();
    }

    template <class F>
    void Edit(ObjectHandle actor, F&& edit) noexcept {
        CHECK(world->With<DeferActor>(actor, edit).IsOk());
    }

    SystemAllocator allocator;
    TypeRegistry types;
    ModuleRegistration modules;
    TypeRegistrationToken tokens[MaxTokens];
    uint32 tokenCount = 0;
    bool registered = false;
    UniquePtr<World> world;
};

constexpr double Frame = 1.0 / 60.0;

} // namespace

// 같은 phase에서 스크립트 Tick이 B를 파괴해도 B는 그 phase에 Tick하고, phase 끝에 파괴 대기가
// 된다(SD3). C++ Tick의 같은 요청은 즉시다(B는 그 phase에 Tick하지 않는다).
TEST(WorldDeferredChange_ScriptTickDestroyWaitsForStageEnd) {
    Fixture fixture;
    REQUIRE(fixture.registered);
    World& world = *fixture.world;
    REQUIRE(fixture.Begin());
    const ObjectHandle a = fixture.Spawn('A', true, -1);
    const ObjectHandle b = fixture.Spawn('B', true, 0);
    REQUIRE(!a.IsNull() && !b.IsNull());
    REQUIRE(world.Tick(Frame));
    fixture.Edit(a, [b](DeferActor& value) noexcept {
        value.tickTarget = b;
        value.scriptTick = true;
    });
    ResetLog();
    REQUIRE(world.Tick(Frame));
    // B는 같은 phase에 Tick했고 phase 끝 적용 뒤 프레임 끝 정리에서 OnDestroy를 받았다.
    CHECK(LogIs("AuBuBxBd"));
    auto seen = world.With<DeferActor>(
        a, [](DeferActor& value) noexcept { return value.stateAfterRequest; });
    REQUIRE(seen);
    CHECK(seen.Value() == static_cast<uint8>(ActorState::Playing));
    CHECK(IsGone(world, b));

    // C++ Tick(진입 밖)의 파괴는 즉시다.
    const ObjectHandle c = fixture.Spawn('C', true, 0);
    REQUIRE(!c.IsNull());
    REQUIRE(world.Tick(Frame));
    fixture.Edit(a, [c](DeferActor& value) noexcept {
        value.tickTarget = c;
        value.scriptTick = false;
    });
    ResetLog();
    REQUIRE(world.Tick(Frame));
    CHECK(LogIs("AuCxCd"));
    seen = world.With<DeferActor>(
        a, [](DeferActor& value) noexcept { return value.stateAfterRequest; });
    REQUIRE(seen);
    CHECK(seen.Value() == static_cast<uint8>(ActorState::PendingDestroy));
    CHECK(world.Stats().deferredChangeApplies == 0);
    REQUIRE(world.Shutdown());
}

// Component도 같다: 스크립트 Tick이 파괴한 Component는 그 phase에 Tick하고 phase 끝에 파괴 대기다.
TEST(WorldDeferredChange_ScriptTickComponentDestroy) {
    Fixture fixture;
    REQUIRE(fixture.registered);
    World& world = *fixture.world;
    REQUIRE(fixture.Begin());
    const ObjectHandle a = fixture.Spawn('A', true, -1);
    REQUIRE(!a.IsNull());
    auto component = world.AddComponent<DeferComponent>(a);
    REQUIRE(component);
    REQUIRE(world.Tick(Frame));
    fixture.Edit(a, [&](DeferActor& value) noexcept {
        value.tickTarget = component.Value();
        value.tickTargetIsComponent = true;
        value.scriptTick = true;
    });
    ResetLog();
    REQUIRE(world.Tick(Frame));
    // Component Tick은 소유 Actor Tick 뒤다(같은 phase). 정리 때 OnDisable → OnDestroy.
    CHECK(LogIs("Aucucxcd"));
    auto seen = world.With<DeferActor>(
        a, [](DeferActor& value) noexcept { return value.stateAfterRequest; });
    REQUIRE(seen);
    CHECK(seen.Value() == static_cast<uint8>(ComponentState::Playing));
    CHECK(IsComponentGone(world, component.Value()));
    REQUIRE(world.Shutdown());
}

// 창 밖 진입은 가장 바깥 EndScriptEntry에서 적용한다. 같은 진입 안 Enable → Disable → Enable은
// hook이 없고(원하는 값은 바로 읽힌다), 활성 전환이 파괴보다 먼저, 각각 요청 순이다.
TEST(WorldDeferredChange_EntryOrderAndMerge) {
    Fixture fixture;
    REQUIRE(fixture.registered);
    World& world = *fixture.world;
    REQUIRE(fixture.Begin());
    const ObjectHandle x = fixture.Spawn('X');
    const ObjectHandle y = fixture.Spawn('Y');
    const ObjectHandle z = fixture.Spawn('Z');
    REQUIRE(!x.IsNull() && !y.IsNull() && !z.IsNull());
    auto component = world.AddComponent<DeferComponent>(x);
    REQUIRE(component);
    REQUIRE(world.Tick(Frame));

    ResetLog();
    world.BeginScriptEntry();
    CHECK(world.InScriptEntry());
    CHECK(world.CheckSettle().Error() == ErrorCode::Busy);
    for (bool enabled : {false, true, false, true}) {
        CHECK(SetActorEnabledOf(world, x, enabled).IsOk());
        CHECK(SetComponentEnabledOf(world, component.Value(), enabled).IsOk());
    }

    CHECK(EnabledOf(world, x));
    world.BeginScriptEntry(); // 중첩 진입은 바깥 끝까지 적용하지 않는다
    CHECK(world.DestroyActor(z).IsOk());
    CHECK(SetActorEnabledOf(world, z, false).IsOk());
    CHECK(SetActorEnabledOf(world, y, false).IsOk());
    world.EndScriptEntry();
    CHECK(world.DeferredChangeCount() == 5);
    CHECK(!EnabledOf(world, y));
    CHECK(StateOf(world, z) == ActorState::Playing);
    CHECK(LogIs(""));
    world.EndScriptEntry();
    CHECK(!world.InScriptEntry());
    // X와 그 Component는 합쳐져 hook이 없다. Z의 비활성화가 Y보다 먼저(요청 순)이고 파괴보다
    // 먼저다.
    CHECK(LogIs("ZxYx"));
    CHECK(world.DeferredChangeCount() == 0);
    CHECK(StateOf(world, z) == ActorState::PendingDestroy);
    REQUIRE(world.Tick(Frame));
    CHECK(IsGone(world, z));
    REQUIRE(world.Shutdown());
}

// Spawning(FinishSpawning 전) 대상의 활성 전환은 값만 바뀌고 큐에 넣지 않는다. Component도 Awake
// 전이면 같다. 파괴 대기 대상의 요청은 큐 없이 성공이다.
TEST(WorldDeferredChange_NotQueuedWithoutHooks) {
    Fixture fixture;
    REQUIRE(fixture.registered);
    World& world = *fixture.world;
    REQUIRE(fixture.Begin());
    auto deferred = world.SpawnActorDeferred<DeferActor>();
    REQUIRE(deferred);
    auto early = world.AddComponent<DeferComponent>(deferred.Value());
    REQUIRE(early);
    world.BeginScriptEntry();
    CHECK(SetActorEnabledOf(world, deferred.Value(), false).IsOk());
    CHECK(SetComponentEnabledOf(world, early.Value(), false).IsOk());
    CHECK(world.DeferredChangeCount() == 0);
    world.EndScriptEntry();
    REQUIRE(world.FinishSpawning(deferred.Value()));
    CHECK(!EnabledOf(world, deferred.Value()));

    // 생성 중(FinishSpawning 전) 대상의 파괴는 진입 안에서도 즉시다(생성 되돌리기).
    auto unfinished = world.SpawnActorDeferred<DeferActor>();
    REQUIRE(unfinished);
    auto unfinishedPart = world.AddComponent<DeferComponent>(unfinished.Value());
    REQUIRE(unfinishedPart);
    world.BeginScriptEntry();
    CHECK(world.DestroyComponent(unfinishedPart.Value()).IsOk());
    CHECK(StateOfComponent(world, unfinishedPart.Value()) == ComponentState::PendingDestroy);
    CHECK(world.DestroyActor(unfinished.Value()).IsOk());
    CHECK(StateOf(world, unfinished.Value()) == ActorState::PendingDestroy);
    CHECK(world.DeferredChangeCount() == 0);
    world.EndScriptEntry();

    const ObjectHandle a = fixture.Spawn('A');
    REQUIRE(!a.IsNull());
    REQUIRE(world.DestroyActor(a));
    world.BeginScriptEntry();
    CHECK(world.DestroyActor(a).IsOk());
    CHECK(SetActorEnabledOf(world, a, false).IsOk());
    CHECK(world.DeferredChangeCount() == 0);
    world.EndScriptEntry();
    REQUIRE(world.Shutdown());
}

// 적용 중 C++ OnDisable이 낸 파괴는 다음 round로 미뤄진다(그 hook 안에서는 상태가 그대로 —
// 재귀 없음). 같은 적용 호출 안에서 끝난다.
TEST(WorldDeferredChange_ApplyHookRequestsGoToNextRound) {
    Fixture fixture;
    REQUIRE(fixture.registered);
    World& world = *fixture.world;
    REQUIRE(fixture.Begin());
    const ObjectHandle p = fixture.Spawn('P');
    const ObjectHandle q = fixture.Spawn('Q');
    REQUIRE(!p.IsNull() && !q.IsNull());
    fixture.Edit(p, [q](DeferActor& value) noexcept { value.disableDestroys = q; });
    REQUIRE(world.Tick(Frame));
    world.BeginScriptEntry();
    CHECK(SetActorEnabledOf(world, p, false).IsOk());
    world.EndScriptEntry();
    auto seen = world.With<DeferActor>(
        p, [](DeferActor& value) noexcept { return value.stateAfterRequest; });
    REQUIRE(seen);
    CHECK(seen.Value() == static_cast<uint8>(ActorState::Playing));
    CHECK(StateOf(world, q) == ActorState::PendingDestroy);
    CHECK(world.DeferredChangeCount() == 0);

    // 진입 밖 C++ 요청은 지금처럼 즉시다.
    fixture.Edit(p, [](DeferActor& value) noexcept { value.disableDestroys = {}; });
    const ObjectHandle r = fixture.Spawn('R');
    REQUIRE(!r.IsNull());
    REQUIRE(world.Tick(Frame));
    ResetLog();
    CHECK(SetActorEnabledOf(world, r, false).IsOk());
    CHECK(LogIs("Rx"));
    REQUIRE(world.Shutdown());
}

// 적용이 활성 전환을 길게 다시 낳는 사슬은 한 번에 64 round까지이고 나머지는 넘긴다(누적 수·경고
// 한 번). 넘긴 큐는 Settle(또는 다음 창 끝)에 적용되고 Info 요약을 남긴다.
TEST(WorldDeferredChange_ApplyRoundsAreCapped) {
    LogCapture capture;
    REQUIRE(capture.started);
    LogInstallScope installed(capture.logs);
    Fixture fixture;
    REQUIRE(fixture.registered);
    World& world = *fixture.world;
    REQUIRE(fixture.Begin());
    constexpr uint32 Length = World::MaxChangeApplyRounds + 6;
    ObjectHandle chain[Length] = {};
    for (uint32 index = 0; index < Length; ++index) {
        chain[index] = fixture.Spawn('z');
        REQUIRE(!chain[index].IsNull());
    }

    for (uint32 index = 0; index + 1 < Length; ++index) {
        const ObjectHandle next = chain[index + 1];
        fixture.Edit(chain[index],
                     [next](DeferActor& value) noexcept { value.disableChain = next; });
    }

    REQUIRE(world.Tick(Frame));
    ResetLog();
    world.BeginScriptEntry();
    CHECK(SetActorEnabledOf(world, chain[0], false).IsOk());
    world.EndScriptEntry();
    CHECK(logCount == World::MaxChangeApplyRounds);
    CHECK(world.DeferredChangeCount() == 1);
    CHECK(world.Stats().deferredChangeApplies == 1);
    (void)capture.logs.Pump();
    CHECK(capture.counter.carried == 1 && capture.counter.caughtUp == 0);

    // Settle이 넘긴 큐를 적용한다(Tick이면 첫 창 끝 — GoneTargetIsSilent).
    REQUIRE(world.Settle());
    CHECK(logCount == Length);
    CHECK(!EnabledOf(world, chain[Length - 1]));
    CHECK(world.DeferredChangeCount() == 0);
    CHECK(world.Stats().deferredChangeApplies == 1);
    (void)capture.logs.Pump();
    CHECK(capture.counter.carried == 1 && capture.counter.caughtUp == 1);
    CHECK(capture.counter.failed == 0);
    REQUIRE(world.Shutdown());
}

// 넘긴 항목의 대상이 그 사이 즉시 경로(C++ 파괴)로 파괴 대기가 되면 다음 Tick의 첫 창 끝 적용이
// 진단 없이 건너뛴다. 되살리기용 파괴(편집 전용)는 진입 안에서 WrongContext다.
TEST(WorldDeferredChange_GoneTargetIsSilent) {
    LogCapture capture;
    REQUIRE(capture.started);
    LogInstallScope installed(capture.logs);
    Fixture fixture;
    REQUIRE(fixture.registered);
    World& world = *fixture.world;
    REQUIRE(fixture.Begin());
    constexpr uint32 Length = World::MaxChangeApplyRounds + 1;
    ObjectHandle chain[Length] = {};
    for (uint32 index = 0; index < Length; ++index) {
        chain[index] = fixture.Spawn('z');
        REQUIRE(!chain[index].IsNull());
    }

    for (uint32 index = 0; index + 1 < Length; ++index) {
        const ObjectHandle next = chain[index + 1];
        fixture.Edit(chain[index],
                     [next](DeferActor& value) noexcept { value.disableChain = next; });
    }

    REQUIRE(world.Tick(Frame));
    {
        ObjectSlotHold hold;
        world.BeginScriptEntry();
        CHECK(world.DestroyActor(chain[0], hold).Error() == ErrorCode::WrongContext);
        CHECK(SetActorEnabledOf(world, chain[0], false).IsOk());
        world.EndScriptEntry();
    }

    CHECK(world.DeferredChangeCount() == 1);
    REQUIRE(world.DestroyActor(chain[Length - 1]));
    ResetLog();
    REQUIRE(world.Tick(Frame));
    CHECK(world.DeferredChangeCount() == 0);
    CHECK(IsGone(world, chain[Length - 1]));
    (void)capture.logs.Pump();
    CHECK(capture.counter.failed == 0);
    CHECK(capture.counter.caughtUp == 1);
    REQUIRE(world.Shutdown());
}

// 프레임 끝 정리의 Destroy hook(스크립트 모사)이 낸 파괴·활성 전환은 그 hook 안에서는 그대로이고,
// 활성 전환은 그 round 경계에, 파괴는 같은 정리의 다음 round에 적용된다.
TEST(WorldDeferredChange_CleanupHookRequests) {
    Fixture fixture;
    REQUIRE(fixture.registered);
    World& world = *fixture.world;
    REQUIRE(fixture.Begin());
    const ObjectHandle k = fixture.Spawn('K');
    const ObjectHandle l = fixture.Spawn('L');
    const ObjectHandle m = fixture.Spawn('M');
    REQUIRE(!k.IsNull() && !l.IsNull() && !m.IsNull());
    fixture.Edit(k, [&](DeferActor& value) noexcept {
        value.scriptOnDestroy = true;
        value.destroyTarget = l;
        value.disableTarget = m;
    });
    REQUIRE(world.Tick(Frame));
    REQUIRE(world.DestroyActor(k));
    ResetLog();
    REQUIRE(world.Tick(Frame));
    CHECK(LogIs("KxKdMxLxLd"));
    CHECK(IsGone(world, l));
    CHECK(StateOf(world, m) == ActorState::Playing);
    CHECK(!EnabledOf(world, m));
    REQUIRE(world.Shutdown());
}

// Shutdown 정리 중 Disable hook(스크립트 모사)의 활성 전환 요청은 적용하지 않고 끝에 버린다(Info).
TEST(WorldDeferredChange_ShutdownDropsRequests) {
    LogCapture capture;
    REQUIRE(capture.started);
    LogInstallScope installed(capture.logs);
    Fixture fixture;
    REQUIRE(fixture.registered);
    World& world = *fixture.world;
    REQUIRE(fixture.Begin());
    const ObjectHandle s = fixture.Spawn('S');
    REQUIRE(!s.IsNull());
    REQUIRE(world.Tick(Frame));
    fixture.Edit(s, [](DeferActor& value) noexcept { value.spawnOnDisable = true; });
    REQUIRE(world.Shutdown());
    (void)capture.logs.Pump();
    CHECK(capture.counter.dropped == 1);
    CHECK(capture.counter.failed == 0);
}

// 서브 레벨 unload 정리의 Destroy hook(스크립트 모사)이 persistent Actor를 파괴·비활성화하고 새로
// Spawn한 Actor를 비활성화하면 모두 적용된다. unload 대상 Actor에 낸 요청은 건너뛴다(진단 없음).
TEST(WorldDeferredChange_UnloadHookRequests) {
    LogCapture capture;
    REQUIRE(capture.started);
    LogInstallScope installed(capture.logs);
    Fixture fixture;
    REQUIRE(fixture.registered);
    World& world = *fixture.world;
    REQUIRE(fixture.Begin());
    spawnedOnDestroy = {};
    auto level = world.CreateLevel("Sub");
    REQUIRE(level);
    const ObjectHandle u = fixture.Spawn('U', false, 0, level.Value());
    const ObjectHandle v = fixture.Spawn('V', false, 0, level.Value());
    const ObjectHandle p = fixture.Spawn('P');
    const ObjectHandle q = fixture.Spawn('Q');
    REQUIRE(!u.IsNull() && !v.IsNull() && !p.IsNull() && !q.IsNull());
    fixture.Edit(u, [&](DeferActor& value) noexcept {
        value.scriptOnDestroy = true;
        value.destroyTarget = p;
        value.disableTarget = q;
        value.spawnAndDisable = true;
        value.pendingTarget = v;
        value.pendingQueued = 2; // 앞의 P 파괴·Q 비활성화만
    });
    REQUIRE(world.Tick(Frame));

    // 스크립트 진입 안에서 Level 파괴는 아직 허용하지 않는다.
    world.BeginScriptEntry();
    CHECK(world.DestroyLevel(level.Value()).Error() == ErrorCode::WrongContext);
    world.EndScriptEntry();

    REQUIRE(world.DestroyLevel(level.Value()));
    REQUIRE(world.Tick(Frame));
    CHECK(IsGone(world, p));
    CHECK(StateOf(world, q) == ActorState::Playing);
    CHECK(!EnabledOf(world, q));
    // hook이 Spawn한 새 Actor는 persistent Level에 남아 꺼져 있다.
    REQUIRE(!spawnedOnDestroy.IsNull());
    CHECK(!IsGone(world, spawnedOnDestroy));
    CHECK(!EnabledOf(world, spawnedOnDestroy));
    // q·새 Actor와 persistent Level의 WorldSettings다.
    CHECK(world.Stats().actors == 3);
    (void)capture.logs.Pump();
    CHECK(capture.counter.failed == 0);
    REQUIRE(world.Shutdown());
}

// 적용 중 OnEnable hook이 Actor를 많이 Spawn해 큐 용량이 커져도 적용 중인 큐는 그대로다(M1 —
// 순회 중 재할당 없음). 네 Actor 모두 Enable을 받는다.
TEST(WorldDeferredChange_SpawnDuringApply) {
    Fixture fixture;
    REQUIRE(fixture.registered);
    World& world = *fixture.world;
    REQUIRE(fixture.Begin());
    constexpr uint32 Count = 4;
    constexpr uint32 SpawnsEach = 48;
    ObjectHandle actors[Count] = {};
    const char tags[Count] = {'A', 'B', 'C', 'D'};
    for (uint32 index = 0; index < Count; ++index) {
        actors[index] = fixture.Spawn(tags[index]);
        REQUIRE(!actors[index].IsNull());
        REQUIRE(SetActorEnabledOf(world, actors[index], false));
        fixture.Edit(actors[index],
                     [](DeferActor& value) noexcept { value.spawnOnEnable = SpawnsEach; });
    }

    REQUIRE(world.Tick(Frame));
    spawnedOnEnable = 0;
    ResetLog();
    world.BeginScriptEntry();
    for (const ObjectHandle actor : actors) {
        CHECK(SetActorEnabledOf(world, actor, true).IsOk());
    }

    CHECK(world.DeferredChangeCount() == Count);
    world.EndScriptEntry();
    // Enable마다 SpawnsEach개를 Spawn하므로 이 수가 네 Actor 모두 Enable을 받았다는 뜻이다(기록은
    // 새 Actor의 Enable로 넘친다).
    CHECK(spawnedOnEnable == Count * SpawnsEach);
    // persistent Level의 WorldSettings 하나를 더 센다.
    CHECK(world.Stats().actors == 1 + Count + Count * SpawnsEach);
    REQUIRE(world.Shutdown());
}

// 고정 스텝마다 창이 닫힌다: 첫 스텝의 스크립트 Fixed hook이 낸 비활성화는 둘째 스텝 전에 적용되어
// G는 둘째 스텝에 Fixed Tick하지 않는다.
TEST(WorldDeferredChange_FixedStepWindow) {
    Fixture fixture;
    REQUIRE(fixture.registered);
    World& world = *fixture.world;
    REQUIRE(fixture.Begin());
    const ObjectHandle f = fixture.Spawn('F', false, -1, {}, true);
    const ObjectHandle g = fixture.Spawn('G', false, 0, {}, true);
    REQUIRE(!f.IsNull() && !g.IsNull());
    REQUIRE(world.Tick(Frame));
    REQUIRE(world.Tick(Frame));
    fixture.Edit(f, [g](DeferActor& value) noexcept { value.fixedTarget = g; });
    ResetLog();
    REQUIRE(world.Tick(Frame * 2.4));
    CHECK(LogIs("FfGfGxFf"));
    REQUIRE(world.Shutdown());
}

ObjectHandle inputTarget = {};

Result<void> DisableOnInput(World& world, const TickContext&, void*) noexcept {
    if (inputTarget.IsNull()) {
        return Result<void>::Success();
    }

    world.BeginScriptEntry();
    CHECK(SetActorEnabledOf(world, inputTarget, false).IsOk());
    Record('I', '!');
    world.EndScriptEntry();
    inputTarget = {};
    return Result<void>::Success();
}

// 엔진 단계 콜백 하나가 창이다: ScriptInput 안의 스크립트 요청은 그 콜백 끝(시작 처리 앞)에
// 적용된다.
TEST(WorldDeferredChange_EngineStageWindow) {
    Fixture fixture;
    REQUIRE(fixture.registered);
    World& world = *fixture.world;
    REQUIRE(fixture.Begin());
    const ObjectHandle x = fixture.Spawn('X', true);
    REQUIRE(!x.IsNull());
    REQUIRE(world.SetEngineStage(EngineStage::ScriptInput, &DisableOnInput, nullptr));
    REQUIRE(world.Tick(Frame));
    inputTarget = x;
    ResetLog();
    REQUIRE(world.Tick(Frame));
    CHECK(LogIs("I!Xx"));
    REQUIRE(world.Shutdown());
}

// 파괴 대기 조회와 수명 묶음(ScriptRuntime 12장 15절 b2-D7): 파괴 대기가 없으면 빠른 길(Debug는
// 레코드 판정과 같은지 단언한다)이고, 파괴가 적용되면 Actor·그 Component가 파괴 대기, 단독 파괴된
// Component만 파괴 대기다. 정리가 끝나면 거짓이다. GetOwningActor는 Actor 자기·Component의 소유
// Actor·World 밖 null이다.
TEST(WorldDeferredChange_PendingDestroyQueryAndOwningActor) {
    Fixture fixture;
    REQUIRE(fixture.registered);
    World& world = *fixture.world;
    REQUIRE(fixture.Begin());
    const ObjectHandle a = fixture.Spawn('A', true);
    const ObjectHandle b = fixture.Spawn('B', true);
    REQUIRE(!a.IsNull() && !b.IsNull());
    auto first = world.AddComponent<DeferComponent>(a);
    auto second = world.AddComponent<DeferComponent>(b);
    auto third = world.AddComponent<DeferComponent>(b);
    REQUIRE(first && second && third);
    REQUIRE(world.Tick(Frame));
    CHECK(world.GetOwningActor(a) == a);
    CHECK(world.GetOwningActor(first.Value()) == a);
    CHECK(world.GetOwningActor(second.Value()) == b);
    CHECK(world.GetOwningActor(ObjectHandle{}).IsNull());
    CHECK(!world.IsPendingDestroy(a) && !world.IsPendingDestroy(first.Value()));
    REQUIRE(world.DestroyActor(a));
    REQUIRE(world.DestroyComponent(second.Value()));
    CHECK(world.IsPendingDestroy(a) && world.IsPendingDestroy(first.Value()));
    CHECK(world.IsPendingDestroy(second.Value()));
    CHECK(!world.IsPendingDestroy(b) && !world.IsPendingDestroy(third.Value()));
    // 파괴 대기여도 소유 Actor는 레코드로 그대로다.
    CHECK(world.GetOwningActor(first.Value()) == a);
    REQUIRE(world.Tick(Frame));
    CHECK(!world.IsPendingDestroy(a) && !world.IsPendingDestroy(first.Value()));
    CHECK(!world.IsPendingDestroy(second.Value()));
    CHECK(world.GetOwningActor(a).IsNull() && world.GetOwningActor(second.Value()).IsNull());
    CHECK(world.GetOwningActor(third.Value()) == b);
    REQUIRE(world.Shutdown());
}

} // namespace world_deferred_change_tests_file
