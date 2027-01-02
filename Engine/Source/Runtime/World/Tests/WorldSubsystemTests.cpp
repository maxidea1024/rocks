#include <Base/NumericLimits.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/Component.generated.h>
#include <World/Level.generated.h>
#include <World/SceneComponent.generated.h>
#include <World/World.h>
#include <stdio.h>
#include <string.h>

// WorldSubsystem 조건부 생성·선택 의존·World 종류·hook 순서·바깥 조회 창·tickable 시험이다
// (Docs/Design/EngineRuntime 16절, S8).
using namespace rocks;
namespace world_subsystem_tests_file {

namespace {

constexpr uint32 MaxLog = 64;
char logText[MaxLog * 3 + 1] = {};
uint32 logCount = 0;

// 사건 하나는 세 글자(대상 마커 + 사건 두 글자)다.
void Log(char tag, const char* event) noexcept {
    if (logCount < MaxLog) {
        logText[logCount * 3] = tag;
        logText[logCount * 3 + 1] = event[0];
        logText[logCount * 3 + 2] = event[1];
        ++logCount;
        logText[logCount * 3] = '\0';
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

// 바깥 조회 창이 돌려주는 가짜 바깥 Subsystem이다.
struct OuterThing {
    int value = 42;
};

OuterThing outerThing;
const SubsystemKey OuterKey = &outerThing;

void* FindOuter(const void*, SubsystemKey key) noexcept {
    return key == OuterKey ? &outerThing : nullptr;
}

// hook마다 기록하는 Subsystem이다. 마커는 파생 타입이 정한다.
template <char Tag>
class Recorder : public WorldSubsystem {
public:
    Result<void> Initialize(World& world) noexcept override {
        Log(Tag, "in");
        sawOuterAtInitialize = world.FindOuterSubsystem(OuterKey) == &outerThing;
        return Result<void>::Success();
    }

    void PostInitialize(World&) noexcept override {
        Log(Tag, "po");
    }

    void OnWorldBeginPlay(World&) noexcept override {
        Log(Tag, "bp");
    }

    void OnWorldEndPlay(World& world) noexcept override {
        Log(Tag, "ep");
        sawOuterAtEndPlay = world.FindOuterSubsystem(OuterKey) == &outerThing;
    }

    void PreDeinitialize(World& world) noexcept override {
        Log(Tag, "pd");
        sawOuterAtPreDeinitialize = world.FindOuterSubsystem(OuterKey) != nullptr;
    }

    void Deinitialize(World&) noexcept override {
        Log(Tag, "de");
    }

    static inline bool sawOuterAtInitialize = false;
    static inline bool sawOuterAtEndPlay = false;
    static inline bool sawOuterAtPreDeinitialize = false;
};

class AlphaRecorder final : public Recorder<'A'> {};
class BetaRecorder final : public Recorder<'B'> {};
class GammaRecorder final : public Recorder<'G'> {};

class TickingRecorder final : public WorldSubsystem {
public:
    bool IsTickable() const noexcept override {
        return true;
    }

    bool TickWhenPaused() const noexcept override {
        return whenPaused;
    }

    void OnTick(World&, const TickContext& context) noexcept override {
        Log('K', context.paused ? "tp" : "tk");
    }

    bool TickInEditor() const noexcept override {
        return inEditor;
    }

    bool WantsEditorFrame() const noexcept override {
        return wantsFrame;
    }

    static inline bool whenPaused = false;
    static inline bool inEditor = false;
    static inline bool wantsFrame = false;
};

// 편집 World의 프레임에서도 도는 Subsystem이다. doomed가 있으면 그 Actor를 파괴한다.
class EditorTickingRecorder final : public WorldSubsystem {
public:
    bool IsTickable() const noexcept override {
        return true;
    }

    bool TickInEditor() const noexcept override {
        return true;
    }

    bool WantsEditorFrame() const noexcept override {
        return busy;
    }

    void OnTick(World& world, const TickContext& context) noexcept override {
        Log('E', "et");
        lastDelta = context.unscaledDeltaSeconds;
        if (!doomed.IsNull()) {
            CHECK(world.DestroyActor(doomed).IsOk());
        }
    }

    static inline double lastDelta = -1.0;
    static inline ObjectHandle doomed{};
    static inline bool busy = false;
};

class LateActor final : public Actor {
    ROCKS_NATIVE_TYPE(LateActor, Actor, 0x5b8a0f3e17c24d69ull, 0xb24c7e19d0a86f53ull)

public:
    explicit LateActor(Allocator& allocator) noexcept : Actor(allocator) {
        PrimaryTick().lateTick = true;
    }

    void OnStart() noexcept override {
        Log('L', "st");
    }

    void OnLateTick(const TickContext&) noexcept override {
        Log('L', "lt");
    }

    void OnDestroy(EndPlayReason) noexcept override {
        Log('L', "ds");
    }
};

bool Never(const void*) noexcept {
    return false;
}

// WorldTests.cpp의 Fixture와 같은 수명 순서다.
struct Fixture {
    explicit Fixture(Span<const WorldSubsystemType> subsystems, WorldKind kind = WorldKind::Game,
                     OuterSubsystemLookup outer = {}) noexcept
        : types(allocator), modules(types, allocator) {
        registered = RegisterWorldTypes(modules).IsOk();
        auto token = RegisterNativeClass<LateActor>(types);
        registered = registered && token.IsOk();
        if (token) {
            actorToken = token.Value();
        }

        WorldDesc desc;
        desc.name = "Test";
        desc.context = {0x574f524c44ull, 9};
        desc.timeStep = {1.0 / 60.0, 0.25, 8};
        desc.subsystems = subsystems;
        desc.kind = kind;
        desc.outerSubsystems = outer;
        auto created = UniquePtr<World>::TryMake(allocator, allocator, types, desc);
        if (created) {
            world = Move(created.Value());
        }
    }

    ~Fixture() {
        world.Reset();
        if (registered) {
            CHECK(types.Unregister(actorToken).IsOk());
        }

        CHECK(modules.Unregister().IsOk());
    }

    SystemAllocator allocator;
    TypeRegistry types;
    ModuleRegistration modules;
    TypeRegistrationToken actorToken;
    bool registered = false;
    UniquePtr<World> world;
};

} // namespace

// ERD9: shouldCreate 거짓이면 만들지 않고, 그것을 필수 의존으로 둔 것도 생략한다(오류 아님). 선택
// 의존은 있으면 순서만 맞추고, 목록에 없어도 된다.
TEST(WorldSubsystem_ConditionalCreationAndOptionalDependencies) {
    static const SubsystemKey needsAlpha[] = {SubsystemKeyOf<AlphaRecorder>()};
    static const SubsystemKey prefersGamma[] = {SubsystemKeyOf<GammaRecorder>(),
                                                SubsystemKeyOf<TickingRecorder>()};
    const WorldSubsystemType types[] = {
        MakeSubsystemType<WorldSubsystem, BetaRecorder>("Beta", needsAlpha),
        MakeSubsystemType<WorldSubsystem, AlphaRecorder>("Alpha", {}, {}, &Never),
        MakeSubsystemType<WorldSubsystem, GammaRecorder>("Gamma"),
    };
    // Gamma가 Beta의 선택 의존이 되도록 다시 만든다(TickingRecorder는 목록에 없다).
    WorldSubsystemType ordered[] = {types[0], types[1], types[2]};
    ordered[0].optionalDependencies = prefersGamma;
    ordered[0].dependencies = {};
    Fixture fixture(ordered);
    REQUIRE(fixture.registered);
    World& world = *fixture.world;
    ResetLog();
    REQUIRE(world.Initialize());
    CHECK(world.GetSubsystem<AlphaRecorder>() == nullptr);
    CHECK(world.GetSubsystem<BetaRecorder>() != nullptr);
    // Gamma(선택 의존)가 Beta보다 먼저다.
    CHECK(LogIs("GinBinGpoBpo"));
    REQUIRE(world.SkippedSubsystems().Size() == 1);
    CHECK(strcmp(world.SkippedSubsystems()[0].name, "Alpha") == 0);
    CHECK(world.SkippedSubsystems()[0].reason == SubsystemSkipReason::NotWanted);
    REQUIRE(world.Shutdown());
}

TEST(WorldSubsystem_MissingRequiredDependencySkipsDependent) {
    static const SubsystemKey needsAlpha[] = {SubsystemKeyOf<AlphaRecorder>()};
    const WorldSubsystemType types[] = {
        MakeSubsystemType<WorldSubsystem, BetaRecorder>("Beta", needsAlpha),
        MakeSubsystemType<WorldSubsystem, AlphaRecorder>("Alpha", {}, {}, &Never),
    };
    Fixture fixture(types);
    REQUIRE(fixture.registered);
    World& world = *fixture.world;
    ResetLog();
    REQUIRE(world.Initialize());
    CHECK(world.GetSubsystem<BetaRecorder>() == nullptr);
    CHECK(LogIs(""));
    REQUIRE(world.SkippedSubsystems().Size() == 2);
    CHECK(world.SkippedSubsystems()[1].reason == SubsystemSkipReason::MissingDependency);
    CHECK(strcmp(world.SkippedSubsystems()[1].missing, "Alpha") == 0);

    // 목록에 없는 필수 의존은 선언 오류다.
    static const SubsystemKey needsTicking[] = {SubsystemKeyOf<TickingRecorder>()};
    const WorldSubsystemType broken[] = {
        MakeSubsystemType<WorldSubsystem, GammaRecorder>("Gamma", needsTicking)};
    Fixture brokenFixture(broken);
    REQUIRE(brokenFixture.registered);
    CHECK(brokenFixture.world->Initialize().Error() == ErrorCode::InvalidArgument);
    REQUIRE(world.Shutdown());
}

// 16.4절: shouldCreate가 없는 WorldSubsystem은 Game·Editor·Tryout World에만 생긴다.
TEST(WorldSubsystem_DefaultCreationFollowsWorldKind) {
    const WorldSubsystemType types[] = {MakeSubsystemType<WorldSubsystem, GammaRecorder>("Gamma")};
    const WorldKind kinds[] = {WorldKind::Game, WorldKind::Editor, WorldKind::Tryout,
                               WorldKind::Preview, WorldKind::Inactive};
    const bool expected[] = {true, true, true, false, false};
    for (uint32 at = 0; at < 5; ++at) {
        Fixture fixture(types, kinds[at]);
        REQUIRE(fixture.registered);
        REQUIRE(fixture.world->Initialize());
        CHECK(fixture.world->Kind() == kinds[at]);
        CHECK((fixture.world->GetSubsystem<GammaRecorder>() != nullptr) == expected[at]);
        REQUIRE(fixture.world->Shutdown());
    }
}

// Docs/Design/RocksStrata 40.5절 1: 공용 판정 WorldSubsystemGameOnly는 Game·Tryout, Editor
// Only는 Editor에서만, WithPreview(48.4절 2)는 Inactive가 아니면 만든다. 생략 이유는 NotWanted다.
TEST(WorldSubsystem_SharedPredicatesFollowWorldKind) {
    const WorldSubsystemType types[] = {
        MakeSubsystemType<WorldSubsystem, AlphaRecorder>("GameOnly", {}, {},
                                                         &WorldSubsystemGameOnly),
        MakeSubsystemType<WorldSubsystem, GammaRecorder>("EditorOnly", {}, {},
                                                         &WorldSubsystemEditorOnly),
        MakeSubsystemType<WorldSubsystem, BetaRecorder>("WithPreview", {}, {},
                                                        &WorldSubsystemWithPreview),
    };
    const WorldKind kinds[] = {WorldKind::Game, WorldKind::Editor, WorldKind::Tryout,
                               WorldKind::Preview, WorldKind::Inactive};
    const bool gameExpected[] = {true, false, true, false, false};
    const bool editorExpected[] = {false, true, false, false, false};
    const bool previewExpected[] = {true, true, true, true, false};
    for (uint32 at = 0; at < 5; ++at) {
        Fixture fixture(types, kinds[at]);
        REQUIRE(fixture.registered);
        CHECK(WorldSubsystemGameOnly(fixture.world.Get()) == gameExpected[at]);
        CHECK(WorldSubsystemEditorOnly(fixture.world.Get()) == editorExpected[at]);
        CHECK(WorldSubsystemWithPreview(fixture.world.Get()) == previewExpected[at]);
        REQUIRE(fixture.world->Initialize());
        CHECK((fixture.world->GetSubsystem<AlphaRecorder>() != nullptr) == gameExpected[at]);
        CHECK((fixture.world->GetSubsystem<GammaRecorder>() != nullptr) == editorExpected[at]);
        CHECK((fixture.world->GetSubsystem<BetaRecorder>() != nullptr) == previewExpected[at]);
        const uint32 skipped = (gameExpected[at] ? 0u : 1u) + (editorExpected[at] ? 0u : 1u) +
                               (previewExpected[at] ? 0u : 1u);
        REQUIRE(fixture.world->SkippedSubsystems().Size() == skipped);
        for (const SkippedSubsystem& item : fixture.world->SkippedSubsystems()) {
            CHECK(item.reason == SubsystemSkipReason::NotWanted);
        }

        REQUIRE(fixture.world->Shutdown());
    }
}

// 16.5절 hook 순서와 바깥 조회 창: Initialize → PostInitialize → OnWorldBeginPlay → (Actor OnStart)
// → … → Actor 정리 → OnWorldEndPlay(역순) → PreDeinitialize(역순) → Deinitialize(역순). 조회 창은
// OnWorldEndPlay까지 열려 있고 PreDeinitialize부터 닫힌다.
TEST(WorldSubsystem_HookOrderAndOuterLookupLifetime) {
    static const SubsystemKey needsAlpha[] = {SubsystemKeyOf<AlphaRecorder>()};
    const WorldSubsystemType types[] = {
        MakeSubsystemType<WorldSubsystem, BetaRecorder>("Beta", needsAlpha),
        MakeSubsystemType<WorldSubsystem, AlphaRecorder>("Alpha"),
    };
    OuterSubsystemLookup outer;
    outer.find = &FindOuter;
    Fixture fixture(types, WorldKind::Game, outer);
    REQUIRE(fixture.registered);
    World& world = *fixture.world;
    ResetLog();
    REQUIRE(world.Initialize());
    CHECK(AlphaRecorder::sawOuterAtInitialize && BetaRecorder::sawOuterAtInitialize);
    REQUIRE(world.SpawnActor<LateActor>());
    REQUIRE(world.BeginPlay());
    REQUIRE(world.Shutdown());
    CHECK(LogIs("AinBinApoBpoAbpBbpLstLdsBepAepBpdApdBdeAde"));
    CHECK(AlphaRecorder::sawOuterAtEndPlay);
    CHECK(!AlphaRecorder::sawOuterAtPreDeinitialize && !BetaRecorder::sawOuterAtPreDeinitialize);

    // BeginPlay하지 않은 World는 OnWorldEndPlay를 받지 않는다.
    Fixture idle(types);
    REQUIRE(idle.registered);
    ResetLog();
    REQUIRE(idle.world->Initialize());
    REQUIRE(idle.world->Shutdown());
    CHECK(LogIs("AinBinApoBpoBpdApdBdeAde"));
}

namespace {

const char TimersTag = 'T';
const char CameraTag = 'C';

Result<void> RecordStage(World&, const TickContext&, void* user) noexcept {
    const char event[2] = {'s', 'g'};
    Log(*static_cast<const char*>(user), event);
    return Result<void>::Success();
}

} // namespace

// 16.9절 ERD202: Tick하지 않는 편집 World의 프레임은 TickInEditor인 Subsystem만 부른다.
TEST(WorldSubsystem_EditorFrameTicksEditorSubsystems) {
    const WorldSubsystemType types[] = {
        MakeSubsystemType<WorldSubsystem, TickingRecorder>("Ticking"),
        MakeSubsystemType<WorldSubsystem, EditorTickingRecorder>("EditorTicking")};
    Fixture fixture(types, WorldKind::Editor);
    REQUIRE(fixture.registered);
    World& world = *fixture.world;
    REQUIRE(world.Initialize());
    auto actor = world.SpawnActor<LateActor>();
    REQUIRE(actor);
    REQUIRE(world.UpdateEditorFrame(0.0));
    ResetLog();
    REQUIRE(world.UpdateEditorFrame(0.25));
    CHECK(LogIs("Eet"));
    CHECK(EditorTickingRecorder::lastDelta == 0.25);

    // 프레임 안에서 요청한 파괴는 그 프레임이 끝날 때 정리된다(저장이 Settle을 기다리지 않는다).
    EditorTickingRecorder::doomed = actor.Value();
    REQUIRE(world.UpdateEditorFrame(0.25));
    EditorTickingRecorder::doomed = {};
    CHECK(!world.HasActor(actor.Value()));
    CHECK(world.IsSettled() && !world.HasPendingFrameUpdates());

    // 프레임 밖에서 요청한 파괴도 같다.
    auto other = world.SpawnActor<LateActor>();
    REQUIRE(other && world.DestroyActor(other.Value()));
    CHECK(world.HasPendingFrameUpdates());
    REQUIRE(world.UpdateEditorFrame(0.0));
    CHECK(world.IsSettled());

    // 할 일이 남은 subsystem이 있으면 프레임이 더 필요하다. 저장을 막는 일은 아니다.
    EditorTickingRecorder::busy = true;
    CHECK(world.HasPendingFrameUpdates() && world.IsSettled());
    EditorTickingRecorder::busy = false;
    CHECK(!world.HasPendingFrameUpdates());
    REQUIRE(world.Shutdown());
}

// 16.5절 tickable: LateUpdate 시작 엔진 단계에서 Timers 뒤·Camera 전에, 등록 항목(OnLateTick) 앞에
// 돈다. pause 중에는 TickWhenPaused인 것만.
TEST(WorldSubsystem_TickableRunsAtLateUpdateStart) {
    const WorldSubsystemType types[] = {
        MakeSubsystemType<WorldSubsystem, TickingRecorder>("Ticking")};
    Fixture fixture(types);
    REQUIRE(fixture.registered);
    World& world = *fixture.world;
    REQUIRE(world.Initialize());
    REQUIRE(world.BeginPlay());
    REQUIRE(world.SetEngineStage(EngineStage::Timers, &RecordStage, const_cast<char*>(&TimersTag)));
    REQUIRE(world.SetEngineStage(EngineStage::CameraUpdate, &RecordStage,
                                 const_cast<char*>(&CameraTag)));
    REQUIRE(world.SpawnActor<LateActor>());
    ResetLog();
    REQUIRE(world.Tick(1.0 / 60.0));
    CHECK(LogIs("LstTsgKtkCsgLlt"));

    world.SetPaused(true);
    ResetLog();
    REQUIRE(world.Tick(1.0 / 60.0));
    CHECK(LogIs("Tsg"));
    TickingRecorder::whenPaused = true;
    ResetLog();
    REQUIRE(world.Tick(1.0 / 60.0));
    CHECK(LogIs("TsgKtp"));
    TickingRecorder::whenPaused = false;
    REQUIRE(world.Shutdown());
}

namespace {

// 15.4절(Plume PUR19) 프레임 끝 hook을 기록한다. doomed가 있으면 LateUpdate 시작 tick에서 그
// Actor를 파괴한다.
template <char Tag>
class FrameEndRecorder : public WorldSubsystem {
public:
    bool IsTickable() const noexcept override {
        return true;
    }

    void OnTick(World& world, const TickContext&) noexcept override {
        if (!doomed.IsNull()) {
            CHECK(world.DestroyActor(doomed).IsOk());
            doomed = {};
        }
    }

    // PreRender priority 1 Tick 함수다(프레임 끝 hook보다 앞이어야 한다).
    void OnTickFunction(World&, uint8, const TickContext& context) noexcept override {
        Log(Tag, context.phase == TickPhase::PreRender ? "pr" : "px");
    }

    void OnFrameEnd(World&, const TickContext& context) noexcept override {
        Log(Tag, context.paused ? "fp" : "fe");
        phases += context.phase == TickPhase::PreRender ? 0 : 1;
    }

    static inline ObjectHandle doomed{};
    // PreRender가 아닌 문맥으로 불린 수다.
    static inline uint32 phases = 0;
};

class FirstFrameEnd final : public FrameEndRecorder<'F'> {};
class SecondFrameEnd final : public FrameEndRecorder<'G'> {};

const char ScriptEndTag = 'S';

} // namespace

// 15.4절(Plume PUR19): OnFrameEnd는 Tick마다 한 번, 초기화 차례로, 파괴 정리 뒤·ScriptFrameEnd
// 앞에 불린다. BeginPlay 전 프레임과 pause 중에도 불리고, 편집 프레임에는 불리지 않는다.
TEST(WorldSubsystem_FrameEndRunsAfterCleanup) {
    const WorldSubsystemType types[] = {
        MakeSubsystemType<WorldSubsystem, FirstFrameEnd>("FirstFrameEnd"),
        MakeSubsystemType<WorldSubsystem, SecondFrameEnd>("SecondFrameEnd")};
    Fixture fixture(types);
    REQUIRE(fixture.registered);
    World& world = *fixture.world;
    REQUIRE(world.Initialize());
    REQUIRE(world.SetEngineStage(EngineStage::ScriptFrameEnd, &RecordStage,
                                 const_cast<char*>(&ScriptEndTag)));
    ResetLog();
    REQUIRE(world.Tick(1.0 / 60.0));
    CHECK(LogIs("FfeGfeSsg"));

    REQUIRE(world.BeginPlay());
    auto actor = world.SpawnActor<LateActor>();
    REQUIRE(actor);
    FirstFrameEnd* first = world.GetSubsystem<FirstFrameEnd>();
    REQUIRE(first != nullptr);
    TickFunctionSettings late;
    late.phase = TickPhase::PreRender;
    late.priority = 1;
    late.tickWhenPaused = true;
    REQUIRE(world.RegisterSubsystemTickFunction(*first, 0, late));
    ResetLog();
    REQUIRE(world.Tick(1.0 / 60.0));
    CHECK(LogIs("LstLltFprFfeGfeSsg"));

    // 그 프레임에 파괴한 Actor의 정리가 먼저다(PreRender 항목 뒤 정리, 그 뒤 프레임 끝).
    FirstFrameEnd::doomed = actor.Value();
    ResetLog();
    REQUIRE(world.Tick(1.0 / 60.0));
    CHECK(LogIs("FprLdsFfeGfeSsg"));
    CHECK(!world.HasActor(actor.Value()));

    world.SetPaused(true);
    ResetLog();
    REQUIRE(world.Tick(1.0 / 60.0));
    CHECK(LogIs("FprFfpGfpSsg"));
    world.SetPaused(false);
    CHECK(FirstFrameEnd::phases == 0);
    CHECK(SecondFrameEnd::phases == 0);
    REQUIRE(world.Shutdown());
}

// 15.4절(Plume PUR19): 편집 프레임(UpdateEditorFrame)에는 OnFrameEnd를 부르지 않는다.
TEST(WorldSubsystem_FrameEndSkipsEditorFrames) {
    const WorldSubsystemType types[] = {
        MakeSubsystemType<WorldSubsystem, FirstFrameEnd>("FirstFrameEnd")};
    Fixture fixture(types, WorldKind::Editor);
    REQUIRE(fixture.registered);
    World& world = *fixture.world;
    REQUIRE(world.Initialize());
    ResetLog();
    REQUIRE(world.UpdateEditorFrame(0.0));
    REQUIRE(world.UpdateEditorFrame(0.25));
    CHECK(LogIs(""));
    REQUIRE(world.Shutdown());
}

namespace {

// 12.14.3절(Plume PUD567) 프레임 처음 hook을 기록한다. PrePhysics 맨 앞 Tick 함수도 기록한다.
template <char Tag>
class FrameBeginRecorder : public WorldSubsystem {
public:
    void OnTickFunction(World&, uint8, const TickContext&) noexcept override {
        Log(Tag, "tf");
    }

    void OnFrameBegin(World&, const TickContext& context) noexcept override {
        Log(Tag, context.paused ? "bp" : "fb");
        wrongPhase += context.phase == TickPhase::PrePhysics ? 0 : 1;
        if (context.frameIndex <= lastFrame && calls != 0) {
            ++frameNotRising;
        }

        lastFrame = context.frameIndex;
        ++calls;
    }

    static void Reset() noexcept {
        wrongPhase = 0;
        frameNotRising = 0;
        lastFrame = 0;
        calls = 0;
    }

    // PrePhysics가 아닌 문맥으로 불린 수다.
    static inline uint32 wrongPhase = 0;
    // frameIndex가 늘지 않은 수다.
    static inline uint32 frameNotRising = 0;
    static inline uint64 lastFrame = 0;
    static inline uint32 calls = 0;
};

class FirstFrameBegin final : public FrameBeginRecorder<'B'> {};
class SecondFrameBegin final : public FrameBeginRecorder<'C'> {};

const char NetReceiveTag = 'N';

} // namespace

// 12.14.3절(Plume PUD567): OnFrameBegin은 Tick마다 한 번, 초기화 차례로, 네트워크 수신과 모든 tick
// phase 앞에 불린다. BeginPlay 전 프레임과 pause 중에도 불린다.
TEST(WorldSubsystem_FrameBeginRunsBeforeNetReceive) {
    FirstFrameBegin::Reset();
    SecondFrameBegin::Reset();
    const WorldSubsystemType types[] = {
        MakeSubsystemType<WorldSubsystem, FirstFrameBegin>("FirstFrameBegin"),
        MakeSubsystemType<WorldSubsystem, SecondFrameBegin>("SecondFrameBegin")};
    Fixture fixture(types);
    REQUIRE(fixture.registered);
    World& world = *fixture.world;
    REQUIRE(world.Initialize());
    REQUIRE(world.SetEngineStage(EngineStage::NetReceive, &RecordStage,
                                 const_cast<char*>(&NetReceiveTag)));
    ResetLog();
    REQUIRE(world.Tick(1.0 / 60.0));
    CHECK(LogIs("BfbCfbNsg"));

    REQUIRE(world.BeginPlay());
    FirstFrameBegin* first = world.GetSubsystem<FirstFrameBegin>();
    REQUIRE(first != nullptr);
    TickFunctionSettings earliest;
    earliest.phase = TickPhase::PrePhysics;
    earliest.priority = NumericLimits<int32>::Min();
    earliest.tickWhenPaused = true;
    REQUIRE(world.RegisterSubsystemTickFunction(*first, 0, earliest));
    REQUIRE(world.Tick(1.0 / 60.0));
    ResetLog();
    REQUIRE(world.Tick(1.0 / 60.0));
    CHECK(LogIs("BfbCfbNsgBtf"));

    world.SetPaused(true);
    ResetLog();
    REQUIRE(world.Tick(1.0 / 60.0));
    CHECK(LogIs("BbpCbpNsgBtf"));
    world.SetPaused(false);
    CHECK(FirstFrameBegin::calls == 4);
    CHECK(SecondFrameBegin::calls == 4);
    CHECK(FirstFrameBegin::wrongPhase == 0);
    CHECK(FirstFrameBegin::frameNotRising == 0);
    REQUIRE(world.Shutdown());
}

// 12.14.3절: 편집 프레임(UpdateEditorFrame)에는 OnFrameBegin을 부르지 않는다.
TEST(WorldSubsystem_FrameBeginSkipsEditorFrames) {
    FirstFrameBegin::Reset();
    const WorldSubsystemType types[] = {
        MakeSubsystemType<WorldSubsystem, FirstFrameBegin>("FirstFrameBegin")};
    Fixture fixture(types, WorldKind::Editor);
    REQUIRE(fixture.registered);
    World& world = *fixture.world;
    REQUIRE(world.Initialize());
    ResetLog();
    REQUIRE(world.UpdateEditorFrame(0.0));
    REQUIRE(world.UpdateEditorFrame(0.25));
    CHECK(LogIs(""));
    CHECK(FirstFrameBegin::calls == 0);
    REQUIRE(world.Shutdown());
}

namespace {

// 12.14.3절(Plume PUD568) 단계 시작·끝 hook을 기록한다. 사건은 'b'·'e'와 단계 번호다.
// 훅을 하나도 고치지 않는 Subsystem이다(기본 훅은 아무것도 하지 않는다 — 호출은 빈 가상 함수
// 하나씩이다).
class QuietSubsystem final : public WorldSubsystem {
public:
    void OnFrameEnd(World&, const TickContext&) noexcept override {
        ++frames;
    }

    static inline uint32 frames = 0;
};

class PhaseRecorder final : public WorldSubsystem {
public:
    void OnFrameBegin(World& world, const TickContext&) noexcept override {
        if (probeShutdown) {
            frameShutdown = world.Shutdown().Error();
        }
    }

    void OnPhaseBegin(World& world, const TickContext& context) noexcept override {
        Record('b', context);
        if (probeShutdown && context.phase == TickPhase::PostPhysics) {
            beginShutdown = world.Shutdown().Error();
            // 훅 안에서도 다른 Subsystem을 찾는다(목록은 Initialize 뒤 바뀌지 않는다).
            sawQuiet = world.GetSubsystem<QuietSubsystem>() != nullptr;
        }
        if (context.phase == spawnPhase) {
            auto actor = world.SpawnActor<LateActor>();
            spawned = actor ? actor.Value() : ObjectHandle{};
        }
    }

    void OnPhaseEnd(World& world, const TickContext& context) noexcept override {
        Record('e', context);
        if (context.phase == spawnPhase && !spawned.IsNull()) {
            destroyed = world.DestroyActor(spawned).IsOk();
        }

        if (probeShutdown && context.phase == TickPhase::PreRender) {
            endShutdown = world.Shutdown().Error();
        }
    }

    static void Reset() noexcept {
        paused = 0;
        calls = 0;
        spawnPhase = TickPhase::Count;
        spawned = {};
        destroyed = false;
        probeShutdown = false;
        frameShutdown = ErrorCode::None;
        beginShutdown = ErrorCode::None;
        endShutdown = ErrorCode::None;
        sawQuiet = false;
    }

    // pause 문맥으로 불린 수와 모든 부름 수다.
    static inline uint32 paused = 0;
    static inline uint32 calls = 0;
    // 이 단계 시작에서 Actor 하나를 만든다(변경 창 안 — Count면 만들지 않는다).
    static inline TickPhase spawnPhase = TickPhase::Count;
    static inline ObjectHandle spawned{};
    static inline bool destroyed = false;
    // 참이면 프레임 시작·PostPhysics 시작·PreRender 끝에서 World를 끝내려 하고 그 오류를 남긴다.
    static inline bool probeShutdown = false;
    static inline ErrorCode frameShutdown = ErrorCode::None;
    static inline ErrorCode beginShutdown = ErrorCode::None;
    static inline ErrorCode endShutdown = ErrorCode::None;
    static inline bool sawQuiet = false;

private:
    void Record(char event, const TickContext& context) noexcept;
};

const char CrowdTag = 'W';
const char ResultsTag = 'R';
const char ResumeTag = 'U';
const char PhaseTimersTag = 'T';

} // namespace

void PhaseRecorder::Record(char event, const TickContext& context) noexcept {
    const char text[2] = {event, static_cast<char>('0' + static_cast<uint32>(context.phase))};
    Log('Q', text);
    ++calls;
    paused += context.paused ? 1 : 0;
}

// 12.14.3절: OnPhaseBegin은 그 단계의 엔진 단계보다 앞(PrePhysics crowd, PostPhysics 스크립트
// 재개, LateUpdate 타이머), OnPhaseEnd는 그 단계 tick 뒤다. Physics는 프레임에 한 번이고 끝은 단계
// 끝 엔진 단계(물리 결과) 뒤다. pause 중에도 불리고 편집 프레임에는 불리지 않는다.
TEST(WorldSubsystem_PhaseHooksWrapEngineStages) {
    PhaseRecorder::Reset();
    const WorldSubsystemType types[] = {
        MakeSubsystemType<WorldSubsystem, PhaseRecorder>("PhaseRecorder")};
    Fixture fixture(types);
    REQUIRE(fixture.registered);
    World& world = *fixture.world;
    REQUIRE(world.Initialize());
    REQUIRE(
        world.SetEngineStage(EngineStage::CrowdUpdate, &RecordStage, const_cast<char*>(&CrowdTag)));
    REQUIRE(world.SetEngineStage(EngineStage::PhysicsResults, &RecordStage,
                                 const_cast<char*>(&ResultsTag)));
    REQUIRE(world.SetEngineStage(EngineStage::ScriptResume, &RecordStage,
                                 const_cast<char*>(&ResumeTag)));
    REQUIRE(world.SetEngineStage(EngineStage::Timers, &RecordStage,
                                 const_cast<char*>(&PhaseTimersTag)));
    REQUIRE(world.BeginPlay());
    ResetLog();
    REQUIRE(world.Tick(1.0 / 60.0));
    CHECK(LogIs("Qb0WsgQe0Qb1RsgQe1Qb2UsgQe2Qb3TsgQe3Qb4Qe4"));
    CHECK(PhaseRecorder::calls == 10);
    CHECK(PhaseRecorder::paused == 0);

    world.SetPaused(true);
    REQUIRE(world.Tick(1.0 / 60.0));
    CHECK(PhaseRecorder::calls == 20);
    CHECK(PhaseRecorder::paused == 10);
    world.SetPaused(false);
    REQUIRE(world.Shutdown());
}

// 12.14.3절: 단계 hook 안에서는 tick처럼 Actor를 만들고 파괴할 수 있다. 만든 Actor는 다음 시작
// 처리(다음 프레임)에서 시작하고, 파괴는 그 프레임 정리에서 끝난다.
TEST(WorldSubsystem_PhaseHooksMaySpawnAndDestroy) {
    PhaseRecorder::Reset();
    const WorldSubsystemType types[] = {
        MakeSubsystemType<WorldSubsystem, PhaseRecorder>("PhaseRecorder")};
    Fixture fixture(types);
    REQUIRE(fixture.registered);
    World& world = *fixture.world;
    REQUIRE(world.Initialize());
    REQUIRE(world.BeginPlay());
    PhaseRecorder::spawnPhase = TickPhase::PostPhysics;
    REQUIRE(world.Tick(1.0 / 60.0));
    const ObjectHandle first = PhaseRecorder::spawned;
    REQUIRE(!first.IsNull());
    CHECK(PhaseRecorder::destroyed);
    CHECK(!world.HasActor(first));
    PhaseRecorder::spawnPhase = TickPhase::Count;
    REQUIRE(world.Shutdown());
}

// 12.14.3절: Subsystem 목록은 Initialize 뒤 바뀌지 않으므로 훅 안에서 더하거나 뺄 수 없다. 훅 안의
// World 끝내기는 Busy로 미뤄지고(요청은 남는다), 훅 안에서도 다른 Subsystem을 찾는다. 훅을 고치지
// 않은 Subsystem은 영향이 없고 프레임은 그대로 돈다.
TEST(WorldSubsystem_PhaseHooksRejectShutdownAndKeepSubsystems) {
    PhaseRecorder::Reset();
    QuietSubsystem::frames = 0;
    const WorldSubsystemType types[] = {
        MakeSubsystemType<WorldSubsystem, PhaseRecorder>("PhaseRecorder"),
        MakeSubsystemType<WorldSubsystem, QuietSubsystem>("Quiet")};
    Fixture fixture(types);
    REQUIRE(fixture.registered);
    World& world = *fixture.world;
    REQUIRE(world.Initialize());
    REQUIRE(world.BeginPlay());
    PhaseRecorder::probeShutdown = true;
    REQUIRE(world.Tick(1.0 / 60.0));
    CHECK(PhaseRecorder::frameShutdown == ErrorCode::Busy);
    CHECK(PhaseRecorder::beginShutdown == ErrorCode::Busy);
    CHECK(PhaseRecorder::endShutdown == ErrorCode::Busy);
    CHECK(PhaseRecorder::sawQuiet);
    CHECK(world.ShutdownRequested());
    CHECK(QuietSubsystem::frames == 1);
    CHECK(world.GetSubsystem<QuietSubsystem>() != nullptr);
    CHECK(world.GetSubsystem<PhaseRecorder>() != nullptr);
    PhaseRecorder::probeShutdown = false;
    REQUIRE(world.Shutdown());
}

// 12.14.3절: 편집 프레임에는 단계 hook을 부르지 않는다.
TEST(WorldSubsystem_PhaseHooksSkipEditorFrames) {
    PhaseRecorder::Reset();
    const WorldSubsystemType types[] = {
        MakeSubsystemType<WorldSubsystem, PhaseRecorder>("PhaseRecorder")};
    Fixture fixture(types, WorldKind::Editor);
    REQUIRE(fixture.registered);
    World& world = *fixture.world;
    REQUIRE(world.Initialize());
    REQUIRE(world.UpdateEditorFrame(0.0));
    REQUIRE(world.UpdateEditorFrame(0.25));
    CHECK(PhaseRecorder::calls == 0);
    REQUIRE(world.Shutdown());
}

// 16장 ERD250: 편집 프레임을 더 원하는 Subsystem이 있으면 할 일이 남은 것이다. 편집 World에서 돌지
// 않거나 멈춰서 돌지 않는 것의 요청은 세지 않는다.
TEST(WorldSubsystem_AsksForEditorFrames) {
    const WorldSubsystemType types[] = {
        MakeSubsystemType<WorldSubsystem, TickingRecorder>("Ticking")};
    Fixture fixture(types, WorldKind::Editor);
    REQUIRE(fixture.registered);
    World& world = *fixture.world;
    REQUIRE(world.Initialize());
    REQUIRE(world.UpdateEditorFrame(1.0 / 60.0));
    CHECK(!world.HasPendingFrameUpdates());

    TickingRecorder::wantsFrame = true;
    CHECK(!world.SubsystemsWantEditorFrame());
    TickingRecorder::inEditor = true;
    CHECK(world.SubsystemsWantEditorFrame());
    CHECK(world.HasPendingFrameUpdates());

    world.SetPaused(true);
    CHECK(!world.HasPendingFrameUpdates());
    TickingRecorder::whenPaused = true;
    CHECK(world.HasPendingFrameUpdates());
    TickingRecorder::whenPaused = false;
    world.SetPaused(false);

    TickingRecorder::wantsFrame = false;
    CHECK(!world.HasPendingFrameUpdates());
    TickingRecorder::inEditor = false;
    REQUIRE(world.Shutdown());
}

// 16장 ERD202: 편집 프레임에는 TickInEditor인 Subsystem만 돈다. 엔진 단계 콜백과 Actor Tick은 없다.
TEST(WorldSubsystem_TicksInEditorWhenAsked) {
    const WorldSubsystemType types[] = {
        MakeSubsystemType<WorldSubsystem, TickingRecorder>("Ticking")};
    Fixture fixture(types, WorldKind::Editor);
    REQUIRE(fixture.registered);
    World& world = *fixture.world;
    REQUIRE(world.Initialize());
    REQUIRE(world.SetEngineStage(EngineStage::Timers, &RecordStage, const_cast<char*>(&TimersTag)));
    REQUIRE(world.SpawnActor<LateActor>());
    ResetLog();
    REQUIRE(world.UpdateEditorFrame(1.0 / 60.0));
    CHECK(LogIs(""));
    TickingRecorder::inEditor = true;
    REQUIRE(world.UpdateEditorFrame(1.0 / 60.0));
    CHECK(LogIs("Ktk"));

    // 멈춘 시계에서는 TickWhenPaused인 것만 돈다.
    world.SetPaused(true);
    ResetLog();
    REQUIRE(world.UpdateEditorFrame(1.0 / 60.0));
    CHECK(LogIs(""));
    TickingRecorder::whenPaused = true;
    REQUIRE(world.UpdateEditorFrame(1.0 / 60.0));
    CHECK(LogIs("Ktp"));
    TickingRecorder::whenPaused = false;
    TickingRecorder::inEditor = false;
    REQUIRE(world.Shutdown());
}

namespace {

class DeltaRecorder final : public Recorder<'D'> {};

// Initialize가 실패하는 Subsystem이다(되돌림 시험).
class FailingRecorder final : public WorldSubsystem {
public:
    Result<void> Initialize(World&) noexcept override {
        return Result<void>::Failure(ErrorCode::DependencyFailed);
    }
};

// 되돌림의 Deinitialize에서 조회 창을 본다.
class RollbackObserver final : public WorldSubsystem {
public:
    void Deinitialize(World& world) noexcept override {
        sawOuter = world.FindOuterSubsystem(OuterKey) != nullptr;
        deinitialized = true;
    }

    static inline bool sawOuter = true;
    static inline bool deinitialized = false;
};

} // namespace

// 선택 의존이 생성되지 않아도 의존하는 쪽은 만든다. 필수 의존 누락은 연쇄로 생략되고 각자 빠진 의존
// 이름을 남긴다. 선택 의존을 거친 순환은 선언 오류다.
TEST(WorldSubsystem_SkipChainsAndOptionalCycles) {
    static const SubsystemKey optionalAlpha[] = {SubsystemKeyOf<AlphaRecorder>()};
    static const SubsystemKey needsBeta[] = {SubsystemKeyOf<BetaRecorder>()};
    static const SubsystemKey needsGamma[] = {SubsystemKeyOf<GammaRecorder>()};
    static const SubsystemKey needsAlpha[] = {SubsystemKeyOf<AlphaRecorder>()};
    {
        const WorldSubsystemType types[] = {
            MakeSubsystemType<WorldSubsystem, BetaRecorder>("Beta", {}, optionalAlpha),
            MakeSubsystemType<WorldSubsystem, AlphaRecorder>("Alpha", {}, {}, &Never),
        };
        Fixture fixture(types);
        REQUIRE(fixture.registered);
        REQUIRE(fixture.world->Initialize());
        CHECK(fixture.world->GetSubsystem<BetaRecorder>() != nullptr);
        REQUIRE(fixture.world->Shutdown());
    }
    {
        // Delta → Gamma → Beta → Alpha(생성 안 함): Beta·Gamma·Delta 모두 생략.
        static const SubsystemKey needsGammaForDelta[] = {SubsystemKeyOf<GammaRecorder>()};
        const WorldSubsystemType types[] = {
            MakeSubsystemType<WorldSubsystem, DeltaRecorder>("Delta", needsGammaForDelta),
            MakeSubsystemType<WorldSubsystem, GammaRecorder>("Gamma", needsBeta),
            MakeSubsystemType<WorldSubsystem, BetaRecorder>("Beta", needsAlpha),
            MakeSubsystemType<WorldSubsystem, AlphaRecorder>("Alpha", {}, {}, &Never),
        };
        Fixture fixture(types);
        REQUIRE(fixture.registered);
        REQUIRE(fixture.world->Initialize());
        const Span<const SkippedSubsystem> skipped = fixture.world->SkippedSubsystems();
        REQUIRE(skipped.Size() == 4);
        CHECK(strcmp(skipped[1].name, "Beta") == 0 && strcmp(skipped[1].missing, "Alpha") == 0);
        CHECK(strcmp(skipped[2].name, "Gamma") == 0 && strcmp(skipped[2].missing, "Beta") == 0);
        CHECK(strcmp(skipped[3].name, "Delta") == 0 && strcmp(skipped[3].missing, "Gamma") == 0);
        // 22.1절 DumpSubsystems: 생략 이유를 사람이 읽는 줄로 쓴다.
        SystemAllocator dumpAllocator;
        String dump(dumpAllocator);
        REQUIRE(fixture.world->DumpSubsystems(dump));
        const char* const expected = "World Test subsystems (0 initialized, 4 skipped)\n"
                                     "  skipped Alpha: not wanted\n"
                                     "  skipped Beta: dependency Alpha was not created\n"
                                     "  skipped Gamma: dependency Beta was not created\n"
                                     "  skipped Delta: dependency Gamma was not created\n";
        CHECK(dump.View() == StringView(expected));
        REQUIRE(fixture.world->Shutdown());
    }
    {
        static const SubsystemKey optionalGamma[] = {SubsystemKeyOf<GammaRecorder>()};
        const WorldSubsystemType types[] = {
            MakeSubsystemType<WorldSubsystem, BetaRecorder>("Beta", {}, optionalGamma),
            MakeSubsystemType<WorldSubsystem, GammaRecorder>("Gamma",
                                                             Span<const SubsystemKey>(needsBeta)),
        };
        Fixture fixture(types);
        REQUIRE(fixture.registered);
        CHECK(fixture.world->Initialize().Error() == ErrorCode::InvalidArgument);
    }
    (void)needsGamma;
}

// 초기화 실패의 되돌림도 Deinitialize 계약대로 조회 창을 먼저 닫는다.
TEST(WorldSubsystem_RollbackDeinitializeSeesClosedOuterLookup) {
    static const SubsystemKey needsObserver[] = {SubsystemKeyOf<RollbackObserver>()};
    const WorldSubsystemType types[] = {
        MakeSubsystemType<WorldSubsystem, FailingRecorder>("Failing", needsObserver),
        MakeSubsystemType<WorldSubsystem, RollbackObserver>("Observer"),
    };
    OuterSubsystemLookup outer;
    outer.find = &FindOuter;
    Fixture fixture(types, WorldKind::Game, outer);
    REQUIRE(fixture.registered);
    CHECK(fixture.world->Initialize().Error() == ErrorCode::DependencyFailed);
    CHECK(RollbackObserver::deinitialized);
    CHECK(!RollbackObserver::sawOuter);
}

// 편집·비활성 World는 BeginPlay하지 않는다(16.4절).
TEST(WorldSubsystem_EditorAndInactiveWorldsRejectBeginPlay) {
    const WorldKind kinds[] = {WorldKind::Editor, WorldKind::Inactive};
    for (WorldKind kind : kinds) {
        Fixture fixture({}, kind);
        REQUIRE(fixture.registered);
        REQUIRE(fixture.world->Initialize());
        CHECK(fixture.world->BeginPlay().Error() == ErrorCode::InvalidArgument);
        REQUIRE(fixture.world->Tick(1.0 / 60.0));
        REQUIRE(fixture.world->Shutdown());
    }

    Fixture preview({}, WorldKind::Preview);
    REQUIRE(preview.registered);
    REQUIRE(preview.world->Initialize());
    CHECK(preview.world->BeginPlay().IsOk());
    REQUIRE(preview.world->Shutdown());
}

} // namespace world_subsystem_tests_file
