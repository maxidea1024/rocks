#include <Base/InitializerList.h>
#include <Core/Diagnostics/LogSystem.h>
#include <Core/Diagnostics/RuntimeLogSink.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/Component.generated.h>
#include <World/Level.generated.h>
#include <World/SceneComponent.generated.h>
#include <World/World.h>
#include <World/WorldTypes.h>
#include <stdio.h>
#include <string.h>

// World의 스크립트 엔진 단계 자리 넷과 Tick 안 파괴 정리 반복 상한 시험이다
// (Docs/Design/EngineRuntime 7.4·15.4절 ERD102, ScriptRuntime 11장 14절 EI3a).
using namespace rocks;
namespace world_script_stage_tests_file {

namespace {

// 실행 기록은 "<표지><종류>" 두 글자다. Actor·Component: s = OnStart, u = OnTick, f = OnFixedTick,
// l = OnLateTick, d = OnDestroy. 엔진 단계: 대문자 표지 + '!'(pause면 'p', 실패면 'x').
constexpr uint32 MaxLog = 96;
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

// 정리 사슬: chain[i]의 OnDestroy가 chain[i + 1]을 파괴 요청한다(round 하나에 하나씩).
constexpr uint32 MaxChain = 256;
World* chainWorld = nullptr;
ObjectHandle chain[MaxChain] = {};
uint32 chainLength = 0;
uint32 chainDestroyed = 0;
// 사슬 끝 Actor의 OnDestroy가 파괴 요청할 Component다(비어 있으면 없음).
ObjectHandle chainEndComponent = {};
// 사슬 Actor마다 OnDestroy가 받은 이유다.
EndPlayReason chainReasons[MaxChain] = {};
// 회수를 기다리는 프레임 상한이다(증분 GC가 이 안에 끝나야 한다).
constexpr uint32 MaxReclaimFrames = 64;

class StageActor final : public Actor {
    ROCKS_NATIVE_TYPE(StageActor, Actor, 0x5d2b8e71c4a36f09ull, 0xb17c0e94d3f2a685ull)

public:
    explicit StageActor(Allocator& allocator) noexcept : Actor(allocator) {
        PrimaryTick().tick = true;
        PrimaryTick().lateTick = true;
    }

    // quiet이면 Tick하지 않고 OnStart를 기록하지 않는다(사슬·우회 파괴 대상 — Tick 실행이 우회
    // 파괴를 먼저 발견하지 않게). 사슬이 아닌 Actor의 OnDestroy는 늘 기록한다.
    void Configure(char value, TickPhase phase, bool fixed, int32 link, bool silent) noexcept {
        tag = value;
        PrimaryTick().phase = phase;
        PrimaryTick().fixedTick = fixed;
        PrimaryTick().tick = !silent;
        PrimaryTick().lateTick = !silent;
        chainIndex = link;
        quiet = silent;
    }

    void OnStart() noexcept override {
        if (!quiet) {
            Record(tag, 's');
        }
    }

    void OnTick(const TickContext&) noexcept override {
        Record(tag, 'u');
    }

    void OnFixedTick(const TickContext&) noexcept override {
        Record(tag, 'f');
    }

    void OnLateTick(const TickContext&) noexcept override {
        Record(tag, 'l');
    }

    void OnDestroy(EndPlayReason reason) noexcept override {
        if (chainIndex < 0) {
            Record(tag, 'd');
            return;
        }

        chainReasons[chainIndex] = reason;
        ++chainDestroyed;
        const uint32 next = static_cast<uint32>(chainIndex) + 1;
        if (next < chainLength) {
            CHECK(chainWorld->DestroyActor(chain[next]).IsOk());
        } else if (!chainEndComponent.IsNull()) {
            CHECK(chainWorld->DestroyComponent(chainEndComponent).IsOk());
        }
    }

    char tag = '?';
    // 사슬 번호다(-1이면 사슬이 아니다).
    int32 chainIndex = -1;
    bool quiet = false;
};

class StageComponent final : public Component {
    ROCKS_NATIVE_TYPE(StageComponent, Component, 0x8e04a7d1f63b29c5ull, 0x2a9f61c8b05e7d43ull)

public:
    explicit StageComponent(Allocator& allocator) noexcept : Component(allocator) {
        PrimaryTick().tick = true;
    }

    void OnStart() noexcept override {
        Record(tag, 's');
    }

    void OnEnable() noexcept override {
        ++enables;
    }

    void OnTick(const TickContext&) noexcept override {
        Record(tag, 'u');
    }

    void OnDestroy(EndPlayReason) noexcept override {
        Record(tag, 'd');
        if (!destroyOnDestroy.IsNull()) {
            CHECK(chainWorld->DestroyComponent(destroyOnDestroy).IsOk());
        }
    }

    char tag = 'c';
    uint32 enables = 0;
    // OnDestroy가 파괴 요청할 Component다(비어 있으면 없음).
    ObjectHandle destroyOnDestroy = {};
};

// Destroy 정리 경고(DiagDestroyCleanupDeferred)를 센다(Manual 모드 LogSystem에 붙여 Pump로 받는다).
class DeferredWarningCounter final : public RuntimeLogSink {
public:
    Result<void> Write(const LogEvent& event) noexcept override {
        // 넘김 시작은 Warning, 끝 요약은 Info다.
        if (event.level == LogLevel::Warning && Contains(event.message, "carry over")) {
            ++started;
        } else if (event.level == LogLevel::Info && Contains(event.message, "caught up")) {
            ++caughtUp;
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

    uint32 started = 0;
    uint32 caughtUp = 0;
};

// WorldTests.cpp의 Fixture와 같은 수명 순서다(World → native 토큰 → ModuleRegistration →
// TypeRegistry).
struct Fixture {
    static constexpr uint32 MaxTokens = 4;

    Fixture() noexcept : types(allocator), modules(types, allocator) {
        registered = RegisterWorldTypes(modules).IsOk() && Register<StageActor>() &&
                     Register<StageComponent>();
        WorldDesc desc;
        desc.name = "Test";
        desc.context = {0x574f524c44ull, 9};
        desc.timeStep = {1.0 / 60.0, 0.25, 8};
        auto created = UniquePtr<World>::TryMake(allocator, allocator, types, desc);
        if (created) {
            world = Move(created.Value());
        }

        chainWorld = world.Get();
        chainLength = 0;
        chainDestroyed = 0;
        chainEndComponent = {};
    }

    ~Fixture() {
        world.Reset();
        chainWorld = nullptr;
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

    ObjectHandle Spawn(char tag, TickPhase phase = TickPhase::PrePhysics, bool fixed = false,
                       int32 link = -1, bool quiet = false) noexcept {
        auto actor = world->SpawnActorDeferred<StageActor>();
        if (!actor) {
            return {};
        }

        auto configured = world->With<StageActor>(actor.Value(), [&](StageActor& value) noexcept {
            value.Configure(tag, phase, fixed, link, quiet);
        });
        if (!configured || !world->FinishSpawning(actor.Value())) {
            return {};
        }

        return actor.Value();
    }

    // 길이 length의 정리 사슬을 만든다(조용한 Actor — Tick·기록 없음).
    bool MakeChain(uint32 length) noexcept {
        if (length > MaxChain) {
            return false;
        }

        for (uint32 index = 0; index < length; ++index) {
            chain[index] =
                Spawn('z', TickPhase::PrePhysics, false, static_cast<int32>(index), true);
            if (chain[index].IsNull()) {
                return false;
            }
        }

        chainLength = length;
        chainDestroyed = 0;
        return true;
    }

    SystemAllocator allocator;
    TypeRegistry types;
    ModuleRegistration modules;
    TypeRegistrationToken tokens[MaxTokens];
    uint32 tokenCount = 0;
    bool registered = false;
    UniquePtr<World> world;
};

// 스크립트 자리 콜백의 동작이다(시험마다 바꾼다).
struct StageControl {
    // ScriptInput 콜백이 Spawn할 표지('\0'이면 하지 않는다).
    char spawnOnInput = '\0';
    Fixture* fixture = nullptr;
    // ScriptFrameEnd 콜백이 파괴 요청할 Actor다(비어 있으면 없음).
    ObjectHandle destroyOnFrameEnd = {};
    // ScriptInput 콜백이 실패를 돌려준다.
    bool failInput = false;
    // 고정 재개 문맥(마지막 호출)이다.
    uint64 fixedIndex = 0;
    double fixedDelta = 0.0;
    TickPhase fixedPhase = TickPhase::PrePhysics;
    // 각 자리 콜백이 받은 phase다.
    TickPhase inputPhase = TickPhase::Physics;
    TickPhase resumePhase = TickPhase::Physics;
    TickPhase frameEndPhase = TickPhase::Physics;
    TickPhase crowdPhase = TickPhase::Physics;
    // 프레임 끝 콜백 때의 World 통계(우회 파괴 복구 정리가 끝났는지 본다).
    uint32 actorsAtFrameEnd = 0;
    uint32 pendingAtFrameEnd = 0;
};

StageControl control;

char Mark(const TickContext& context) noexcept {
    return context.paused ? 'p' : '!';
}

Result<void> OnScriptInput(World&, const TickContext& context, void*) noexcept {
    control.inputPhase = context.phase;
    if (control.failInput) {
        Record('I', 'x');
        return Result<void>::Failure(ErrorCode::DependencyFailed);
    }

    Record('I', Mark(context));
    if (control.spawnOnInput != '\0' && control.fixture != nullptr) {
        CHECK(!control.fixture->Spawn(control.spawnOnInput).IsNull());
        control.spawnOnInput = '\0';
    }

    return Result<void>::Success();
}

Result<void> OnScriptFixedResume(World&, const TickContext& context, void*) noexcept {
    Record('X', Mark(context));
    control.fixedIndex = context.fixedStepIndex;
    control.fixedDelta = context.deltaSeconds;
    control.fixedPhase = context.phase;
    return Result<void>::Success();
}

Result<void> OnScriptResume(World&, const TickContext& context, void*) noexcept {
    Record('R', Mark(context));
    control.resumePhase = context.phase;
    return Result<void>::Success();
}

Result<void> OnScriptFrameEnd(World& world, const TickContext& context, void*) noexcept {
    Record('E', Mark(context));
    control.frameEndPhase = context.phase;
    const WorldStats stats = world.Stats();
    control.actorsAtFrameEnd = stats.actors;
    control.pendingAtFrameEnd = stats.pendingDestroyActors;
    if (!control.destroyOnFrameEnd.IsNull()) {
        CHECK(world.DestroyActor(control.destroyOnFrameEnd).IsOk());
        control.destroyOnFrameEnd = {};
    }

    return Result<void>::Success();
}

Result<void> OnPhysicsResults(World&, const TickContext& context, void*) noexcept {
    Record('P', Mark(context));
    return Result<void>::Success();
}

Result<void> OnCrowdUpdate(World&, const TickContext& context, void*) noexcept {
    Record('N', Mark(context));
    control.crowdPhase = context.phase;
    return Result<void>::Success();
}

bool RegisterScriptStages(World& world) noexcept {
    return world.SetEngineStage(EngineStage::ScriptInput, &OnScriptInput, nullptr).IsOk() &&
           world.SetEngineStage(EngineStage::ScriptFixedResume, &OnScriptFixedResume, nullptr)
               .IsOk() &&
           world.SetEngineStage(EngineStage::ScriptResume, &OnScriptResume, nullptr).IsOk() &&
           world.SetEngineStage(EngineStage::ScriptFrameEnd, &OnScriptFrameEnd, nullptr).IsOk() &&
           world.SetEngineStage(EngineStage::PhysicsResults, &OnPhysicsResults, nullptr).IsOk();
}

bool Has(const String& text, const char* needle) noexcept {
    const bool found = DeferredWarningCounter::Contains(text.View(), needle);
    if (!found) {
        printf("  missing \"%s\"\n", needle);
    }

    return found;
}

constexpr double Frame = 1.0 / 60.0;

} // namespace

// 15.4절 ERD102: 네 자리는 입력(시작 처리 앞) → 고정 재개(스텝마다 Fixed hook 앞) → Physics 끝
// 단계 → 재개(PostPhysics 시작) → … → 파괴 정리 → 프레임 끝 순서로 돈다. 문맥 phase, 고정 스텝
// 문맥, 이름, 덤프 자리를 본다.
TEST(WorldScriptStage_RunInDocumentedOrder) {
    Fixture fixture;
    REQUIRE(fixture.registered);
    World& world = *fixture.world;
    control = {};
    REQUIRE(world.Initialize());
    REQUIRE(world.BeginPlay());
    REQUIRE(RegisterScriptStages(world));
    CHECK(world.SetEngineStage(EngineStage::ScriptResume, &OnScriptResume, nullptr).Error() ==
          ErrorCode::AlreadyExists);
    CHECK(StringView(EngineStageName(EngineStage::ScriptInput)) == StringView("ScriptInput"));
    CHECK(StringView(EngineStageName(EngineStage::ScriptFixedResume)) ==
          StringView("ScriptFixedResume"));
    CHECK(StringView(EngineStageName(EngineStage::ScriptResume)) == StringView("ScriptResume"));
    CHECK(StringView(EngineStageName(EngineStage::ScriptFrameEnd)) == StringView("ScriptFrameEnd"));
    const ObjectHandle a = fixture.Spawn('A', TickPhase::PrePhysics, true);
    const ObjectHandle b = fixture.Spawn('B', TickPhase::PostPhysics);
    REQUIRE(!a.IsNull() && !b.IsNull());

    // 입력 → 시작 처리 → PrePhysics → (고정 재개 → Fixed hook) → Physics 끝 → 재개 → PostPhysics →
    // LateUpdate → 파괴 정리 → 프레임 끝.
    ResetLog();
    REQUIRE(world.Tick(Frame));
    CHECK(LogIs("I!AsBsAuX!AfP!R!BuAlBlE!"));
    CHECK(control.inputPhase == TickPhase::PrePhysics);
    CHECK(control.fixedPhase == TickPhase::Physics && control.fixedIndex == 0 &&
          control.fixedDelta == Frame);
    CHECK(control.resumePhase == TickPhase::PostPhysics);
    CHECK(control.frameEndPhase == TickPhase::PreRender);

    // 고정 스텝 둘: 스텝마다 고정 재개가 그 스텝의 Fixed hook 앞에 돈다(스텝 번호 1·2).
    ResetLog();
    REQUIRE(world.Tick(2.0 * Frame));
    CHECK(LogIs("I!AuX!AfX!AfP!R!BuAlBlE!"));
    CHECK(control.fixedIndex == 2);

    // 고정 스텝 0번: 고정 재개는 없고 나머지는 돈다.
    ResetLog();
    REQUIRE(world.Tick(Frame * 0.25));
    CHECK(LogIs("I!AuP!R!BuAlBlE!"));

    // 파괴 정리(OnDestroy)는 프레임 끝 자리 앞이다.
    REQUIRE(world.DestroyActor(b));
    ResetLog();
    REQUIRE(world.Tick(Frame));
    CHECK(LogIs("I!AuX!AfP!R!AlBdE!"));

    // 덤프는 네 자리를 실행 위치로 적는다.
    SystemAllocator allocator;
    String text(allocator);
    REQUIRE(world.DumpTickGraph(text));
    CHECK(Has(text, "[engine stage ScriptInput before starts registered]"));
    CHECK(Has(text, "[engine stage ScriptFixedResume before each fixed step registered]"));
    CHECK(Has(text, "[engine stage ScriptResume at start registered]"));
    CHECK(Has(text, "[engine stage ScriptFrameEnd after destroy cleanup registered]"));
    REQUIRE(world.Shutdown());
}

// 네트워크 자리 넷(44.2절 ERD171·ERD252): 수신은 입력보다도 앞, 송신은 레벨 편입 뒤 맨 끝, 시작한
// 뒤(G)는 시작 처리와 첫 Tick 사이다. 셋은 고정 스텝 수와 무관하게 프레임에 한 번이고 pause 중과
// BeginPlay 전에도 돈다. 스텝 시작(N)은 고정
// 스텝마다 스크립트의 고정 재개보다도 앞이고, 스텝이 없으면 돌지 않는다. 수신이 실패해도 뒤 자리는
// 돌고 프레임 결과는 그 실패다. 수신에서 Spawn한 Actor는 같은 프레임에 시작한다.
TEST(WorldScriptStage_NetworkStagesFrameTheTick) {
    Fixture fixture;
    REQUIRE(fixture.registered);
    World& world = *fixture.world;
    control = {};
    control.fixture = &fixture;
    REQUIRE(world.Initialize());
    REQUIRE(RegisterScriptStages(world));
    const auto record = [](World&, const TickContext& context, void* user) noexcept {
        Record(*static_cast<const char*>(user), Mark(context));
        return Result<void>::Success();
    };
    char streaming = 'L';
    char send = 'O';
    REQUIRE(world.SetEngineStage(EngineStage::LevelStreaming, record, &streaming));
    REQUIRE(world.SetEngineStage(EngineStage::NetSend, record, &send));
    struct StartedSeen {
        TickPhase phase = TickPhase::Physics;
        char spawn = '\0';
        bool fails = false;
    } started;
    REQUIRE(world.SetEngineStage(
        EngineStage::NetStarted,
        [](World&, const TickContext& context, void* user) noexcept {
            auto& seen = *static_cast<StartedSeen*>(user);
            seen.phase = context.phase;
            Record('G', seen.fails ? 'x' : Mark(context));
            if (seen.spawn != '\0') {
                CHECK(!control.fixture->Spawn(seen.spawn).IsNull());
                seen.spawn = '\0';
            }

            return seen.fails ? Result<void>::Failure(ErrorCode::Cancelled)
                              : Result<void>::Success();
        },
        &started));
    struct StepSeen {
        TickContext context;
        bool fails = false;
    } step;
    REQUIRE(world.SetEngineStage(
        EngineStage::NetStepBegin,
        [](World&, const TickContext& context, void* user) noexcept {
            auto& seen = *static_cast<StepSeen*>(user);
            seen.context = context;
            Record('N', seen.fails ? 'x' : Mark(context));
            return seen.fails ? Result<void>::Failure(ErrorCode::Busy) : Result<void>::Success();
        },
        &step));
    TickPhase receivePhase = TickPhase::Physics;
    REQUIRE(world.SetEngineStage(
        EngineStage::NetReceive,
        [](World&, const TickContext& context, void* user) noexcept {
            *static_cast<TickPhase*>(user) = context.phase;
            if (control.failInput) {
                Record('T', 'x');
                return Result<void>::Failure(ErrorCode::NotReady);
            }

            Record('T', Mark(context));
            if (control.spawnOnInput != '\0') {
                CHECK(!control.fixture->Spawn(control.spawnOnInput).IsNull());
                control.spawnOnInput = '\0';
            }

            return Result<void>::Success();
        },
        &receivePhase));

    // BeginPlay 전.
    ResetLog();
    REQUIRE(world.Tick(Frame));
    CHECK(LogIs("T!I!G!N!X!P!R!E!L!O!"));
    CHECK((receivePhase == TickPhase::PrePhysics && started.phase == TickPhase::PrePhysics));
    CHECK(step.context.phase == TickPhase::Physics && step.context.deltaSeconds == Frame);

    REQUIRE(world.BeginPlay());
    control.spawnOnInput = 'A';
    ResetLog();
    REQUIRE(world.Tick(Frame));
    CHECK(LogIs("T!I!AsG!AuN!X!P!R!AlE!L!O!"));
    ResetLog();
    REQUIRE(world.Tick(3.0 * Frame));
    CHECK(LogIs("T!I!G!AuN!X!N!X!N!X!P!R!AlE!L!O!"));
    CHECK(step.context.fixedStepIndex == 4 && step.context.fixedStepCount == 3);
    ResetLog();
    REQUIRE(world.Tick(Frame * 0.25));
    CHECK(LogIs("T!I!G!AuP!R!AlE!L!O!"));

    world.SetPaused(true);
    ResetLog();
    REQUIRE(world.Tick(Frame));
    CHECK(LogIs("TpIpGpPpRpEpLpOp"));
    world.SetPaused(false);

    // 먼저 난 실패가 결과다(입력의 실패가 덮지 않는다).
    control.failInput = true;
    started.fails = true;
    ResetLog();
    CHECK(world.Tick(Frame).Error() == ErrorCode::NotReady);
    CHECK(LogIs("TxIxGxAuN!X!P!R!AlE!L!O!"));
    control.failInput = false;

    // 시작한 뒤의 실패도 결과이고 프레임은 그대로 돈다. 여기서 Spawn한 것은 다음 프레임에 시작한다.
    started.spawn = 'B';
    ResetLog();
    CHECK(world.Tick(Frame).Error() == ErrorCode::Cancelled);
    CHECK(LogIs("T!I!GxAuN!X!P!R!AlE!L!O!"));
    started.fails = false;
    ResetLog();
    REQUIRE(world.Tick(Frame * 0.25));
    CHECK(LogIs("T!I!BsG!AuBuP!R!AlBlE!L!O!"));

    // 스텝 시작이 실패해도 그 스텝은 그대로 돈다.
    step.fails = true;
    ResetLog();
    CHECK(world.Tick(Frame).Error() == ErrorCode::Busy);
    CHECK(LogIs("T!I!G!AuBuNxX!P!R!AlBlE!L!O!"));
    step.fails = false;

    String text(fixture.allocator);
    REQUIRE(world.DumpTickGraph(text));
    CHECK(Has(text, "[engine stage NetReceive before script input registered]"));
    CHECK(Has(text, "[engine stage NetSend after level streaming registered]"));
    CHECK(Has(text, "[engine stage NetStepBegin first in each fixed step registered]"));
    CHECK(Has(text, "[engine stage NetStarted right after starts registered]"));
    REQUIRE(world.Shutdown());
}

// 시작을 기다리는 것은 곧 시작할 것뿐이다. 꺼진 채 시작 처리를 지난 것을 기다리면 끝없이 기다린다.
// 시작 함수가 멈추지 않는 객체에서는 WaitsForStartHook도 답이 같다.
TEST(WorldScriptStage_OnlyStartingObjectsWaitToStart) {
    Fixture fixture;
    REQUIRE(fixture.registered);
    World& world = *fixture.world;
    REQUIRE(world.Initialize());
    CHECK(!world.WaitsToStart({}));
    CHECK(!world.WaitsForStartHook({}));
    const auto setActor = [&](ObjectHandle actor, bool enabled) noexcept {
        CHECK(world.With<StageActor>(
            actor, [&](StageActor& value) noexcept { CHECK(value.SetEnabled(enabled)); }));
    };
    const auto setComponent = [&](ObjectHandle component, bool enabled) noexcept {
        CHECK(world.With<StageComponent>(
            component, [&](StageComponent& value) noexcept { CHECK(value.SetEnabled(enabled)); }));
    };

    // World가 아직 시작하지 않았으면 모두 기다린다.
    const ObjectHandle on = fixture.Spawn('A');
    const ObjectHandle off = fixture.Spawn('B');
    auto onPart = world.AddComponent<StageComponent>(on);
    auto offPart = world.AddComponent<StageComponent>(off);
    auto closed = world.AddComponent<StageComponent>(on);
    REQUIRE((onPart && offPart && closed));
    setActor(off, false);
    setComponent(closed.Value(), false);
    REQUIRE(world.Tick(Frame));
    for (const ObjectHandle object : {on, off, onPart.Value(), offPart.Value(), closed.Value()}) {
        CHECK(world.WaitsToStart(object));
        CHECK(world.WaitsForStartHook(object));
    }

    REQUIRE(world.BeginPlay());
    REQUIRE(world.Tick(Frame));
    for (const ObjectHandle object : {on, off, onPart.Value(), offPart.Value(), closed.Value()}) {
        CHECK(!world.WaitsToStart(object));
        CHECK(!world.WaitsForStartHook(object));
    }

    // 켜면 다음 시작 처리에 시작한다.
    setActor(off, true);
    setComponent(closed.Value(), true);
    for (const ObjectHandle object : {off, offPart.Value()}) {
        CHECK(world.WaitsToStart(object));
        CHECK(world.WaitsForStartHook(object));
    }

    REQUIRE(world.Tick(Frame));
    for (const ObjectHandle object : {off, offPart.Value(), closed.Value()}) {
        CHECK(!world.WaitsToStart(object));
        CHECK(!world.WaitsForStartHook(object));
    }

    // 시작한 Actor에 새로 붙인 것과 끝나는 것이다.
    const ObjectHandle fresh = fixture.Spawn('C');
    CHECK(world.WaitsToStart(fresh));
    CHECK(world.WaitsForStartHook(fresh));
    REQUIRE(world.DestroyActor(fresh));
    CHECK(!world.WaitsToStart(fresh));
    CHECK(!world.WaitsForStartHook(fresh));
    REQUIRE(world.Tick(Frame));
    CHECK(!world.WaitsToStart(fresh));
    CHECK(!world.WaitsForStartHook(fresh));
    REQUIRE(world.Shutdown());
}

// ScriptStarted(S)는 시작 처리 바로 뒤, NetStarted(G) 앞이다(44.2절). 고정 스텝 수와 무관하게
// 프레임에 한 번이고 pause 중과 BeginPlay 전에도 돈다. 실패해도 뒤 자리는 돌고 프레임 결과는 먼저
// 난 실패다. 여기서 Spawn한 Actor는 다음 프레임에 시작한다.
TEST(WorldScriptStage_ScriptStartedFollowsTheStarts) {
    Fixture fixture;
    REQUIRE(fixture.registered);
    World& world = *fixture.world;
    control = {};
    control.fixture = &fixture;
    REQUIRE(world.Initialize());
    struct Seen {
        char mark;
        TickPhase phase = TickPhase::Physics;
        ErrorCode failure = ErrorCode::None;
        char spawn = '\0';
    } script{'S'}, net{'G'};
    const auto record = [](World&, const TickContext& context, void* user) noexcept {
        auto& seen = *static_cast<Seen*>(user);
        seen.phase = context.phase;
        const bool fails = seen.failure != ErrorCode::None;
        Record(seen.mark, fails ? 'x' : Mark(context));
        if (seen.spawn != '\0') {
            CHECK(!control.fixture->Spawn(seen.spawn).IsNull());
            seen.spawn = '\0';
        }

        return fails ? Result<void>::Failure(seen.failure) : Result<void>::Success();
    };
    REQUIRE(world.SetEngineStage(EngineStage::ScriptStarted, record, &script));
    REQUIRE(world.SetEngineStage(EngineStage::NetStarted, record, &net));

    ResetLog();
    REQUIRE(world.Tick(Frame));
    CHECK(LogIs("S!G!"));
    CHECK(script.phase == TickPhase::PrePhysics);

    REQUIRE(world.BeginPlay());
    CHECK(!fixture.Spawn('A').IsNull());
    ResetLog();
    REQUIRE(world.Tick(3.0 * Frame));
    CHECK(LogIs("AsS!G!AuAl"));

    script.spawn = 'B';
    ResetLog();
    REQUIRE(world.Tick(Frame));
    CHECK(LogIs("S!G!AuAl"));
    ResetLog();
    REQUIRE(world.Tick(Frame));
    CHECK(LogIs("BsS!G!AuBuAlBl"));

    world.SetPaused(true);
    ResetLog();
    REQUIRE(world.Tick(Frame));
    CHECK(LogIs("SpGp"));
    world.SetPaused(false);

    script.failure = ErrorCode::Cancelled;
    net.failure = ErrorCode::Busy;
    ResetLog();
    CHECK(world.Tick(Frame).Error() == ErrorCode::Cancelled);
    CHECK(LogIs("SxGxAuBuAlBl"));

    String text(fixture.allocator);
    REQUIRE(world.DumpTickGraph(text));
    CHECK(Has(text, "[engine stage ScriptStarted right after starts registered]"));
    REQUIRE(world.Shutdown());
}

// 바로잡기(C)와 보간(V)은 수신(T) 바로 뒤, 입력(I) 앞이고 프레임에 한 번이다. pause 중에도 돈다.
// 스텝의 끝(Z)은 고정 스텝마다 물리(X) 뒤이고 그 스텝의 번호를 받는다. 실패해도 뒤 자리는 돈다.
TEST(WorldScriptStage_PredictionStagesSurroundTheSteps) {
    Fixture fixture;
    REQUIRE(fixture.registered);
    World& world = *fixture.world;
    control = {};
    control.fixture = &fixture;
    REQUIRE(world.Initialize());
    REQUIRE(RegisterScriptStages(world));
    struct Seen {
        char mark;
        TickContext context{};
        ErrorCode failure = ErrorCode::None;
        uint64 lastStep = 0;
    } receive{'T'}, reconcile{'C'}, interpolate{'V'}, begin{'N'}, end{'Z'};
    const auto record = [](World&, const TickContext& context, void* user) noexcept {
        auto& seen = *static_cast<Seen*>(user);
        seen.lastStep = seen.context.fixedStepIndex;
        seen.context = context;
        const bool fails = seen.failure != ErrorCode::None;
        Record(seen.mark, fails ? 'x' : Mark(context));
        return fails ? Result<void>::Failure(seen.failure) : Result<void>::Success();
    };
    REQUIRE(world.SetEngineStage(EngineStage::NetReceive, record, &receive));
    REQUIRE(world.SetEngineStage(EngineStage::NetReconcile, record, &reconcile));
    REQUIRE(world.SetEngineStage(EngineStage::NetInterpolate, record, &interpolate));
    REQUIRE(world.SetEngineStage(EngineStage::NetStepBegin, record, &begin));
    REQUIRE(world.SetEngineStage(EngineStage::NetStepEnd, record, &end));

    // BeginPlay 전에도 돈다.
    ResetLog();
    REQUIRE(world.Tick(Frame));
    CHECK(LogIs("T!C!V!I!N!X!Z!P!R!E!"));
    CHECK(reconcile.context.phase == TickPhase::PrePhysics);
    CHECK(interpolate.context.phase == TickPhase::PrePhysics);
    CHECK(end.context.phase == TickPhase::Physics);
    CHECK(end.context.deltaSeconds == Frame);

    REQUIRE(world.BeginPlay());
    ResetLog();
    REQUIRE(world.Tick(3.0 * Frame));
    CHECK(LogIs("T!C!V!I!N!X!Z!N!X!Z!N!X!Z!P!R!E!"));
    CHECK(end.context.fixedStepIndex == 3 && end.lastStep == 2);
    CHECK(end.context.fixedStepCount == 3);
    CHECK(begin.context.fixedStepIndex == end.context.fixedStepIndex);
    CHECK(reconcile.context.fixedStepCount == 0);

    ResetLog();
    REQUIRE(world.Tick(Frame * 0.25));
    CHECK(LogIs("T!C!V!I!P!R!E!"));

    world.SetPaused(true);
    ResetLog();
    REQUIRE(world.Tick(Frame));
    CHECK(LogIs("TpCpVpIpPpRpEp"));
    world.SetPaused(false);

    // 먼저 난 실패가 결과다.
    receive.failure = ErrorCode::NotReady;
    reconcile.failure = ErrorCode::Cancelled;
    ResetLog();
    CHECK(world.Tick(Frame).Error() == ErrorCode::NotReady);
    CHECK(LogIs("TxCxV!I!N!X!Z!P!R!E!"));
    receive.failure = ErrorCode::None;
    ResetLog();
    CHECK(world.Tick(Frame).Error() == ErrorCode::Cancelled);
    CHECK(LogIs("T!CxV!I!N!X!Z!P!R!E!"));
    reconcile.failure = ErrorCode::None;
    end.failure = ErrorCode::Busy;
    ResetLog();
    CHECK(world.Tick(Frame * 2.0).Error() == ErrorCode::Busy);
    CHECK(LogIs("T!C!V!I!N!X!ZxN!X!ZxP!R!E!"));

    String text(fixture.allocator);
    REQUIRE(world.DumpTickGraph(text));
    CHECK(Has(text, "[engine stage NetReconcile after network receive registered]"));
    CHECK(Has(text, "[engine stage NetInterpolate after network reconcile registered]"));
    CHECK(Has(text, "[engine stage NetStepEnd last in each fixed step registered]"));
    REQUIRE(world.Shutdown());
}

// 예측하는 객체의 스텝(M)은 고정 스텝마다 스크립트 재개(F) 뒤, 모든 Fixed hook 앞이다. 화면
// 자리(W)는 물리 결과(P) 뒤, 뼈대 물리의 끝(K) 앞에 프레임마다 한 번이고 pause 중에도 돈다.
TEST(WorldScriptStage_SteppedObjectsMoveBeforeTheFixedHooks) {
    Fixture fixture;
    REQUIRE(fixture.registered);
    World& world = *fixture.world;
    control = {};
    control.fixture = &fixture;
    REQUIRE(world.Initialize());
    REQUIRE(RegisterScriptStages(world));
    struct Seen {
        char mark;
        TickContext context{};
        ErrorCode failure = ErrorCode::None;
    } resume{'F'}, simulate{'M'}, view{'W'}, finalize{'K'}, end{'Z'};
    const auto record = [](World&, const TickContext& context, void* user) noexcept {
        auto& seen = *static_cast<Seen*>(user);
        seen.context = context;
        const bool fails = seen.failure != ErrorCode::None;
        Record(seen.mark, fails ? 'x' : Mark(context));
        return fails ? Result<void>::Failure(seen.failure) : Result<void>::Success();
    };
    world.ClearEngineStage(EngineStage::ScriptFixedResume);
    REQUIRE(world.SetEngineStage(EngineStage::ScriptFixedResume, record, &resume));
    REQUIRE(world.SetEngineStage(EngineStage::StepSimulate, record, &simulate));
    REQUIRE(world.SetEngineStage(EngineStage::StepView, record, &view));
    REQUIRE(world.SetEngineStage(EngineStage::SkeletalPhysicsFinalize, record, &finalize));
    REQUIRE(world.SetEngineStage(EngineStage::NetStepEnd, record, &end));
    REQUIRE(world.BeginPlay());
    CHECK(!fixture.Spawn('A', TickPhase::PrePhysics, true).IsNull());
    REQUIRE(world.Tick(Frame));

    ResetLog();
    REQUIRE(world.Tick(2.0 * Frame));
    CHECK(LogIs("I!AuF!M!AfZ!F!M!AfZ!P!W!K!R!AlE!"));
    CHECK((simulate.context.phase == TickPhase::Physics && simulate.context.fixedStepIndex == 2));
    CHECK((simulate.context.fixedStepCount == 2 && simulate.context.deltaSeconds == Frame));
    CHECK((view.context.phase == TickPhase::Physics && view.context.fixedStepCount == 0));

    ResetLog();
    REQUIRE(world.Tick(Frame * 0.25));
    CHECK(LogIs("I!AuP!W!K!R!AlE!"));
    world.SetPaused(true);
    ResetLog();
    REQUIRE(world.Tick(Frame));
    CHECK(LogIs("IpPpWpKpRpEp"));
    world.SetPaused(false);

    simulate.failure = ErrorCode::Cancelled;
    view.failure = ErrorCode::Busy;
    ResetLog();
    CHECK(world.Tick(Frame).Error() == ErrorCode::Cancelled);
    CHECK(LogIs("I!AuF!MxAfZ!P!WxK!R!AlE!"));

    String text(fixture.allocator);
    REQUIRE(world.DumpTickGraph(text));
    CHECK(Has(text, "[engine stage StepSimulate before the fixed hooks of each step registered]"));
    CHECK(Has(text, "[engine stage StepView after physics results registered]"));
    CHECK(StringView(EngineStageName(EngineStage::StepSimulate)) == StringView("StepSimulate"));
    CHECK(StringView(EngineStageName(EngineStage::StepView)) == StringView("StepView"));
    REQUIRE(world.Shutdown());
}

// pause 중 입력·재개·프레임 끝은 paused 문맥으로 돌고 고정 재개는 없다. 단일 스텝 프레임은 pause가
// 아닌 것으로 한 번 돈다. 돌지 않은 자리의 진단 시간은 0이다. BeginPlay 전(Initialized) 프레임에도
// 네 자리를 부른다.
TEST(WorldScriptStage_PauseAndInitializedFrames) {
    Fixture fixture;
    REQUIRE(fixture.registered);
    World& world = *fixture.world;
    control = {};
    REQUIRE(world.Initialize());
    REQUIRE(RegisterScriptStages(world));
    ResetLog();
    REQUIRE(world.Tick(Frame));
    CHECK(LogIs("I!X!P!R!E!"));

    REQUIRE(world.BeginPlay());
    world.SetPaused(true);
    ResetLog();
    REQUIRE(world.Tick(Frame));
    CHECK(LogIs("IpPpRpEp"));
    CHECK(
        world.Stats().engineStageNanoseconds[static_cast<uint32>(EngineStage::ScriptFixedResume)] ==
        0);
    REQUIRE(world.Clock().RequestSingleStep());
    ResetLog();
    REQUIRE(world.Tick(Frame));
    CHECK(LogIs("I!X!P!R!E!"));
    world.SetPaused(false);
    REQUIRE(world.Shutdown());
}

// ScriptInput은 시작 처리 앞이라 여기서 Spawn한 Actor는 같은 프레임 시작 처리에서 OnStart를 받는다.
// ScriptFrameEnd에서 요청한 파괴는 그 프레임 정리가 끝났으므로 다음 프레임 정리에서 처리한다.
// 자리 하나가 실패해도 뒤 자리(프레임 끝 포함)는 돌고, 프레임 결과는 그 실패다.
TEST(WorldScriptStage_SpawnDestroyAndFailure) {
    Fixture fixture;
    REQUIRE(fixture.registered);
    World& world = *fixture.world;
    control = {};
    control.fixture = &fixture;
    REQUIRE(world.Initialize());
    REQUIRE(world.BeginPlay());
    REQUIRE(RegisterScriptStages(world));
    world.ClearEngineStage(EngineStage::ScriptFixedResume);
    world.ClearEngineStage(EngineStage::PhysicsResults);
    control.spawnOnInput = 'C';
    ResetLog();
    REQUIRE(world.Tick(Frame));
    CHECK(LogIs("I!CsCuR!ClE!"));

    const ObjectHandle d = fixture.Spawn('D');
    REQUIRE(!d.IsNull());
    ResetLog();
    REQUIRE(world.Tick(Frame));
    CHECK(LogIs("I!DsCuDuR!ClDlE!"));
    control.destroyOnFrameEnd = d;
    ResetLog();
    REQUIRE(world.Tick(Frame));
    CHECK(LogIs("I!CuDuR!ClDlE!"));
    // 다음 프레임: D는 Tick에서 빠졌고 정리(프레임 끝 앞)에서 OnDestroy를 받는다.
    ResetLog();
    REQUIRE(world.Tick(Frame));
    CHECK(LogIs("I!CuR!ClDdE!"));

    const uint32 failuresBefore = world.Stats().engineStageFailures;
    control.failInput = true;
    ResetLog();
    CHECK(world.Tick(Frame).Error() == ErrorCode::DependencyFailed);
    CHECK(LogIs("IxCuR!ClE!"));
    CHECK(world.Stats().engineStageFailures == failuresBefore + 1);
    control.failInput = false;
    REQUIRE(world.Shutdown());
}

// 15.4절 ERD121: CrowdUpdate는 PrePhysics 시작 — 입력·시작 처리 뒤, PrePhysics Tick 항목 앞이다.
// 그래서 입력에서 Spawn한 Actor도 그 프레임 crowd 계산 전에 시작한다. pause 중에도 paused 문맥으로
// 돌고, 단일 스텝 프레임은 pause가 아닌 것으로 돈다. 덤프는 "after starts"로 적는다.
TEST(WorldScriptStage_CrowdUpdateAfterStarts) {
    Fixture fixture;
    REQUIRE(fixture.registered);
    World& world = *fixture.world;
    control = {};
    control.fixture = &fixture;
    REQUIRE(world.Initialize());
    REQUIRE(world.BeginPlay());
    REQUIRE(RegisterScriptStages(world));
    world.ClearEngineStage(EngineStage::ScriptFixedResume);
    world.ClearEngineStage(EngineStage::PhysicsResults);
    REQUIRE(world.SetEngineStage(EngineStage::CrowdUpdate, &OnCrowdUpdate, nullptr));
    CHECK(world.SetEngineStage(EngineStage::CrowdUpdate, &OnCrowdUpdate, nullptr).Error() ==
          ErrorCode::AlreadyExists);
    CHECK(StringView(EngineStageName(EngineStage::CrowdUpdate)) == StringView("CrowdUpdate"));
    const ObjectHandle b = fixture.Spawn('B', TickPhase::PostPhysics);
    REQUIRE(!b.IsNull());

    control.spawnOnInput = 'C';
    ResetLog();
    REQUIRE(world.Tick(Frame));
    CHECK(LogIs("I!BsCsN!CuR!BuBlClE!"));
    CHECK(control.crowdPhase == TickPhase::PrePhysics);

    world.SetPaused(true);
    ResetLog();
    REQUIRE(world.Tick(Frame));
    CHECK(LogIs("IpNpRpEp"));
    REQUIRE(world.Clock().RequestSingleStep());
    ResetLog();
    REQUIRE(world.Tick(Frame));
    CHECK(LogIs("I!N!CuR!BuBlClE!"));
    world.SetPaused(false);

    SystemAllocator allocator;
    String text(allocator);
    REQUIRE(world.DumpTickGraph(text));
    CHECK(Has(text, "[engine stage CrowdUpdate after starts registered]"));
    world.ClearEngineStage(EngineStage::CrowdUpdate);
    ResetLog();
    REQUIRE(world.Tick(Frame));
    CHECK(LogIs("I!CuR!BuBlClE!"));
    REQUIRE(world.Shutdown());
}

// 7.4절 ERD102: 정리 hook이 파괴를 잇는 사슬은 프레임마다 64 round까지 처리하고 남은 항목을 다음
// 프레임으로 넘긴다. 넘긴 프레임 수를 세고, 경고는 넘김이 시작된 프레임과 끝난 프레임에 한
// 번씩이다. Settle은 64 round를 넘는 사슬도 끝까지 비운다.
TEST(WorldScriptStage_FrameDestroyRoundsAreCapped) {
    DeferredWarningCounter warnings;
    SystemAllocator logAllocator;
    LogSystemConfig logConfig;
    logConfig.mode = LogMode::Manual;
    logConfig.globalMinimum = LogLevel::Debug;
    LogSystem logs(logAllocator, logConfig);
    REQUIRE(logs.Start() && logs.AddSink(warnings));
    LogInstallScope installed(logs);
    Fixture fixture;
    REQUIRE(fixture.registered);
    World& world = *fixture.world;
    control = {};
    REQUIRE(world.Initialize());
    REQUIRE(world.BeginPlay());
    REQUIRE(world.SetEngineStage(EngineStage::ScriptFrameEnd, &OnScriptFrameEnd, nullptr));

    // 64 round 안에 끝나는 사슬은 넘기지 않는다.
    REQUIRE(fixture.MakeChain(World::MaxFrameDestroyRounds));
    REQUIRE(world.Tick(Frame));
    REQUIRE(world.DestroyActor(chain[0]));
    REQUIRE(world.Tick(Frame));
    (void)logs.Pump();
    CHECK(chainDestroyed == World::MaxFrameDestroyRounds);
    CHECK(world.Stats().deferredDestroyFrames == 0);
    CHECK(warnings.started == 0 && warnings.caughtUp == 0);

    // 200개 사슬: 64·64·64·8 — 세 프레임을 넘기고 넷째 프레임에 끝난다.
    REQUIRE(fixture.MakeChain(200));
    REQUIRE(world.Tick(Frame));
    REQUIRE(world.DestroyActor(chain[0]));
    REQUIRE(world.Tick(Frame));
    CHECK(chainDestroyed == 64);
    CHECK(world.Stats().deferredDestroyFrames == 1);
    // 넘긴 Actor는 PendingDestroy로 남아 있고 프레임 끝 콜백도 그 상태를 본다.
    CHECK(world.Stats().pendingDestroyActors == 1 && control.pendingAtFrameEnd == 1);
    REQUIRE(world.Tick(Frame));
    REQUIRE(world.Tick(Frame));
    CHECK(chainDestroyed == 192);
    CHECK(world.Stats().deferredDestroyFrames == 3);
    (void)logs.Pump();
    CHECK(warnings.started == 1 && warnings.caughtUp == 0);
    REQUIRE(world.Tick(Frame));
    (void)logs.Pump();
    CHECK(chainDestroyed == 200);
    CHECK(world.Stats().deferredDestroyFrames == 3);
    CHECK(world.Stats().pendingDestroyActors == 0);
    CHECK(warnings.started == 1 && warnings.caughtUp == 1);

    // Settle은 끝까지 비운다(넘기지 않는다).
    REQUIRE(fixture.MakeChain(150));
    REQUIRE(world.Tick(Frame));
    REQUIRE(world.DestroyActor(chain[0]));
    REQUIRE(world.Settle());
    CHECK(chainDestroyed == 150);
    CHECK(world.Stats().deferredDestroyFrames == 3);
    REQUIRE(world.Shutdown());
}

// 두 Tick 안 정리(PreRender 끝 정리, 우회 파괴 복구 뒤 정리)는 한 프레임 예산을 나눈다. 우회 복구
// 정리는 프레임 끝 자리 앞이다. 예산이 바닥나 넘긴 우회 파괴 Actor는 전체 수집에서도 회수되지 않고
// 다음 프레임 정리 뒤 회수된다.
TEST(WorldScriptStage_RepairCleanupSharesFrameBudget) {
    Fixture fixture;
    REQUIRE(fixture.registered);
    World& world = *fixture.world;
    control = {};
    REQUIRE(world.Initialize());
    REQUIRE(world.BeginPlay());
    REQUIRE(world.SetEngineStage(EngineStage::ScriptFrameEnd, &OnScriptFrameEnd, nullptr));

    // 63 round 사슬 + 우회 파괴 하나: 복구 정리가 남은 1 round로 같은 프레임에 끝낸다(프레임 끝
    // 콜백 때 이미 정리됐다).
    REQUIRE(fixture.MakeChain(World::MaxFrameDestroyRounds - 1));
    const ObjectHandle first = fixture.Spawn('F', TickPhase::PrePhysics, false, -1, true);
    REQUIRE(!first.IsNull());
    REQUIRE(world.Tick(Frame));
    const uint32 actorsBefore = world.Stats().actors;
    REQUIRE(world.DestroyActor(chain[0]));
    REQUIRE(world.Objects().RequestDestroy(world.Access(), first));
    REQUIRE(world.Tick(Frame));
    CHECK(world.Stats().deferredDestroyFrames == 0);
    CHECK(control.actorsAtFrameEnd == actorsBefore - World::MaxFrameDestroyRounds);
    CHECK(control.pendingAtFrameEnd == 0);

    // 64 round 사슬 + 우회 파괴 하나: 첫 정리가 예산을 다 써서 복구한 Actor는 다음 프레임으로
    // 넘어간다. 그 프레임의 전체 수집도 그 Actor를 회수하지 않는다.
    REQUIRE(fixture.MakeChain(World::MaxFrameDestroyRounds));
    const ObjectHandle second = fixture.Spawn('G', TickPhase::PrePhysics, false, -1, true);
    REQUIRE(!second.IsNull());
    REQUIRE(world.Tick(Frame));
    REQUIRE(world.DestroyActor(chain[0]));
    REQUIRE(world.Objects().RequestDestroy(world.Access(), second));
    world.RequestFullCollection();
    REQUIRE(world.Tick(Frame));
    CHECK(world.Stats().deferredDestroyFrames == 1);
    CHECK(control.pendingAtFrameEnd == 1 && world.Stats().pendingDestroyActors == 1);
    CHECK(world.Objects().InspectLifecycle(world.Access(), second).IsOk());
    REQUIRE(world.Tick(Frame));
    CHECK(world.Stats().pendingDestroyActors == 0);
    world.RequestFullCollection();
    uint32 frames = 0;
    while (world.Objects().InspectLifecycle(world.Access(), second) && frames < MaxReclaimFrames) {
        REQUIRE(world.Tick(Frame));
        ++frames;
    }

    CHECK(frames < MaxReclaimFrames);
    CHECK(!world.Objects().InspectLifecycle(world.Access(), second));
    REQUIRE(world.Shutdown());
}

// 넘긴 Component(Actor는 살아 있음)는 PendingDestroy라 다음 프레임 Tick을 받지 않고, 활성 전환
// (SetEnabled)은 Enable hook 없이 성공하며, 다음 프레임 정리에서 OnDestroy를 받는다.
TEST(WorldScriptStage_CarriedComponentStaysOut) {
    Fixture fixture;
    REQUIRE(fixture.registered);
    World& world = *fixture.world;
    control = {};
    REQUIRE(world.Initialize());
    REQUIRE(world.BeginPlay());
    const ObjectHandle owner = fixture.Spawn('O');
    REQUIRE(!owner.IsNull());
    auto component = world.AddComponent<StageComponent>(owner);
    REQUIRE(component);
    REQUIRE(fixture.MakeChain(World::MaxFrameDestroyRounds));
    ResetLog();
    REQUIRE(world.Tick(Frame));
    CHECK(LogIs("csOsOucuOl"));

    // 사슬 끝(64번째 round)의 OnDestroy가 Component를 파괴 요청한다 — 예산이 없어 넘어간다.
    chainEndComponent = component.Value();
    REQUIRE(world.DestroyActor(chain[0]));
    ResetLog();
    REQUIRE(world.Tick(Frame));
    CHECK(LogIs("OucuOl"));
    CHECK(world.Stats().deferredDestroyFrames == 1);
    CHECK(world.Stats().pendingDestroyComponents == 1);
    auto state = world.With<Component>(component.Value(),
                                       [](Component& value) noexcept { return value.GetState(); });
    REQUIRE(state);
    CHECK(state.Value() == ComponentState::PendingDestroy);
    auto enablesBefore = world.With<StageComponent>(
        component.Value(), [](StageComponent& value) noexcept { return value.enables; });
    REQUIRE(enablesBefore);
    for (bool enabled : {false, true}) {
        CHECK(world.With<Component>(component.Value(), [enabled](Component& value) noexcept {
            return value.SetEnabled(enabled);
        }));
    }
    auto enablesAfter = world.With<StageComponent>(
        component.Value(), [](StageComponent& value) noexcept { return value.enables; });
    REQUIRE(enablesAfter);
    CHECK(enablesAfter.Value() == enablesBefore.Value());

    // 다음 프레임: Tick 없이 정리에서 OnDestroy.
    ResetLog();
    REQUIRE(world.Tick(Frame));
    CHECK(LogIs("OuOlcd"));
    CHECK(world.Stats().pendingDestroyComponents == 0);
    REQUIRE(world.Shutdown());
}

// 구현 리뷰: round 경계 때문에 Component hook이 정리 중 요청한 Component는 그 round Actor 큐
// 뒤(다음 round)에 정리된다.
TEST(WorldScriptStage_ComponentRequestedDuringCleanupWaitsForNextRound) {
    Fixture fixture;
    REQUIRE(fixture.registered);
    World& world = *fixture.world;
    control = {};
    REQUIRE(world.Initialize());
    REQUIRE(world.BeginPlay());
    const ObjectHandle owner = fixture.Spawn('O', TickPhase::PrePhysics, false, -1, true);
    const ObjectHandle doomed = fixture.Spawn('A', TickPhase::PrePhysics, false, -1, true);
    REQUIRE(!owner.IsNull() && !doomed.IsNull());
    auto first = world.AddComponent<StageComponent>(owner);
    auto second = world.AddComponent<StageComponent>(owner);
    REQUIRE(first && second);
    REQUIRE(world.With<StageComponent>(first.Value(), [&](StageComponent& value) noexcept {
        value.tag = 'x';
        value.destroyOnDestroy = second.Value();
    }));
    REQUIRE(world.With<StageComponent>(second.Value(),
                                       [](StageComponent& value) noexcept { value.tag = 'y'; }));
    ResetLog();
    REQUIRE(world.Tick(Frame));
    CHECK(LogIs("xsysxuyu"));

    REQUIRE(world.DestroyComponent(first.Value()));
    REQUIRE(world.DestroyActor(doomed));
    ResetLog();
    REQUIRE(world.Tick(Frame));
    CHECK(LogIs("yuxdAdyd"));
    REQUIRE(world.Shutdown());
}

// 넘긴 Component의 소유 Actor를 다음 프레임 전에 파괴하면 Component 몫은 Actor 정리에서 한 번만
// 처리된다(OnDestroy 한 번). 넘긴 상태에서 다른 Actor를 Spawn·파괴 요청해도 큐 용량이 모자라지
// 않는다(남은 항목도 레코드가 있는 Actor·Component라 Spawn·AddComponent가 확보한 용량 안이다).
TEST(WorldScriptStage_CarriedComponentWithOwnerDestroyed) {
    Fixture fixture;
    REQUIRE(fixture.registered);
    World& world = *fixture.world;
    control = {};
    REQUIRE(world.Initialize());
    REQUIRE(world.BeginPlay());
    const ObjectHandle owner = fixture.Spawn('O', TickPhase::PrePhysics, false, -1, true);
    REQUIRE(!owner.IsNull());
    auto component = world.AddComponent<StageComponent>(owner);
    REQUIRE(component);
    REQUIRE(fixture.MakeChain(World::MaxFrameDestroyRounds));
    REQUIRE(world.Tick(Frame));
    chainEndComponent = component.Value();
    REQUIRE(world.DestroyActor(chain[0]));
    REQUIRE(world.Tick(Frame));
    REQUIRE(world.Stats().pendingDestroyComponents == 1);

    REQUIRE(world.DestroyActor(owner));
    ObjectHandle extra[8];
    for (ObjectHandle& handle : extra) {
        handle = fixture.Spawn('e', TickPhase::PrePhysics, false, -1, true);
        REQUIRE(!handle.IsNull());
        REQUIRE(world.DestroyActor(handle));
    }

    ResetLog();
    REQUIRE(world.Tick(Frame));
    CHECK(LogIs("cdOd"
                "edededed"
                "edededed"));
    CHECK(world.Stats().pendingDestroyComponents == 0);
    CHECK(world.Stats().pendingDestroyActors == 0);
    REQUIRE(world.Shutdown());
}

// 넘긴 상태에서 EndPlay(상한 없는 정리)가 남김없이 비우고, 넘긴 Actor는 처음 이유(Destroyed)를
// 유지하며 뒤 사슬은 EndPlay 이유를 받는다. 넘김 요약 Info는 그 자리에서 남는다.
TEST(WorldScriptStage_EndPlayDrainsCarriedDestroys) {
    DeferredWarningCounter warnings;
    SystemAllocator logAllocator;
    LogSystemConfig logConfig;
    logConfig.mode = LogMode::Manual;
    logConfig.globalMinimum = LogLevel::Debug;
    LogSystem logs(logAllocator, logConfig);
    REQUIRE(logs.Start() && logs.AddSink(warnings));
    LogInstallScope installed(logs);
    Fixture fixture;
    REQUIRE(fixture.registered);
    World& world = *fixture.world;
    control = {};
    REQUIRE(world.Initialize());
    REQUIRE(world.BeginPlay());
    REQUIRE(fixture.MakeChain(100));
    REQUIRE(world.Tick(Frame));
    REQUIRE(world.DestroyActor(chain[0]));
    REQUIRE(world.Tick(Frame));
    REQUIRE(chainDestroyed == World::MaxFrameDestroyRounds);
    (void)logs.Pump();
    CHECK(warnings.started == 1 && warnings.caughtUp == 0);

    REQUIRE(world.EndPlay(EndPlayReason::LevelTransition));
    (void)logs.Pump();
    CHECK(chainDestroyed == 100);
    CHECK(world.Stats().pendingDestroyActors == 0 && world.Stats().pendingDestroyComponents == 0);
    CHECK(chainReasons[World::MaxFrameDestroyRounds] == EndPlayReason::Destroyed);
    CHECK(chainReasons[World::MaxFrameDestroyRounds + 1] == EndPlayReason::LevelTransition);
    CHECK(warnings.started == 1 && warnings.caughtUp == 1);
    REQUIRE(world.Shutdown());
}

} // namespace world_script_stage_tests_file
