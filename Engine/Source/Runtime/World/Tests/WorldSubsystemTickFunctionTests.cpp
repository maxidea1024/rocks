#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Text/String.h>
#include <Platform/PlatformMath.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/Component.generated.h>
#include <World/Level.generated.h>
#include <World/World.h>
#include <World/WorldTypes.h>
#include <stdio.h>
#include <string.h>

// WorldSubsystem Tick 함수 시험이다(Docs/Design/EngineRuntime 16.8절 ERD195 — UE World 관리자의
// Actor 없는 FTickFunction, Plume PU5h1).
using namespace rocks;
namespace world_subsystem_tick_function_tests_file {

namespace {

// 실행 기록은 "<표지><hook>" 두 글자다(hook: u = Actor OnTick, 0–3 = OnTickFunction 번호,
// p = pause 중 OnTickFunction).
constexpr uint32 MaxLog = 64;
char logText[MaxLog * 2 + 1] = {};
uint32 logCount = 0;

void Log(char tag, char hook) noexcept {
    if (logCount < MaxLog) {
        logText[logCount * 2] = tag;
        logText[logCount * 2 + 1] = hook;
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

// 한 프레임 delta다(Fixture 고정 스텝과 같다).
constexpr double FrameSeconds = 1.0 / 60.0;
// 등록 계획이 없음을 뜻하는 번호다.
constexpr uint8 NoFunction = 0xff;
// 범위 밖 함수 번호다(SubsystemTickFunctionCount).
constexpr uint8 OutOfRangeFunction = SubsystemTickFunctionCount;
// 실행 순서를 가르는 priority다.
constexpr int32 EarlyPriority = -1;
constexpr int32 LatePriority = 1;
// 잘못된 interval이다.
constexpr double NegativeInterval = -1.0;
// OnWorldBeginPlay에서 등록하는 함수 번호다.
constexpr uint8 BeginPlayFunction = 2;
// OnWorldEndPlay에서 등록을 시도하는 함수 번호다.
constexpr uint8 EndPlayFunction = 3;

// 함수 하나의 등록 계획이다.
struct FunctionPlan {
    bool wanted = false;
    TickFunctionSettings settings;
};

// PostInitialize에서 계획대로 Tick 함수를 등록하고 실행을 기록하는 Subsystem이다.
class Ticker final : public WorldSubsystem {
public:
    Result<void> Initialize(World& world) noexcept override {
        // 아직 목록에 들지 않아 등록할 수 없다.
        initializeResult = world.RegisterSubsystemTickFunction(*this, 0, TickFunctionSettings{});
        return Result<void>::Success();
    }

    void PostInitialize(World& world) noexcept override {
        for (uint8 function = 0; function < SubsystemTickFunctionCount; ++function) {
            if (plans[function].wanted) {
                postInitializeResults[function] =
                    world.RegisterSubsystemTickFunction(*this, function, plans[function].settings);
            }
        }
    }

    void OnWorldBeginPlay(World& world) noexcept override {
        if (beginPlayPlan.wanted) {
            beginPlayResult = world.RegisterSubsystemTickFunction(*this, BeginPlayFunction,
                                                                  beginPlayPlan.settings);
        }
    }

    void OnWorldEndPlay(World& world) noexcept override {
        endPlayResult =
            world.RegisterSubsystemTickFunction(*this, EndPlayFunction, TickFunctionSettings{});
    }

    void PreDeinitialize(World& world) noexcept override {
        registeredAtPreDeinitialize = world.IsSubsystemTickFunctionRegistered(*this, 0);
    }

    void OnTickFunction(World& world, uint8 function,
                        const TickContext& context) noexcept override {
        Log('S', context.paused ? 'p' : static_cast<char>('0' + function));
        if (function < SubsystemTickFunctionCount) {
            phases[function] = context.phase;
            ++runs[function];
        }

        if (unregisterFrom == function) {
            unregisterFrom = NoFunction;
            unregisterResult = world.UnregisterSubsystemTickFunction(*this, unregisterTarget);
        }

        if (disableFrom == function) {
            disableFrom = NoFunction;
            disableResult = world.SetSubsystemTickFunctionEnabled(*this, disableTarget, false);
        }
    }

    static inline FunctionPlan plans[SubsystemTickFunctionCount] = {};
    static inline Result<void> initializeResult = Result<void>::Success();
    static inline Result<void> postInitializeResults[SubsystemTickFunctionCount] = {
        Result<void>::Success(), Result<void>::Success(), Result<void>::Success(),
        Result<void>::Success()};
    static inline Result<void> endPlayResult = Result<void>::Success();
    static inline bool registeredAtPreDeinitialize = true;
    static inline TickPhase phases[SubsystemTickFunctionCount] = {};
    static inline uint32 runs[SubsystemTickFunctionCount] = {};
    static inline uint8 unregisterFrom = NoFunction;
    static inline uint8 unregisterTarget = 0;
    static inline Result<void> unregisterResult = Result<void>::Success();
    static inline uint8 disableFrom = NoFunction;
    static inline uint8 disableTarget = 0;
    static inline Result<void> disableResult = Result<void>::Success();
    static inline FunctionPlan beginPlayPlan = {};
    static inline Result<void> beginPlayResult = Result<void>::Success();

    static void Reset() noexcept {
        for (uint8 function = 0; function < SubsystemTickFunctionCount; ++function) {
            plans[function] = FunctionPlan{};
            postInitializeResults[function] = Result<void>::Success();
            phases[function] = TickPhase::PrePhysics;
            runs[function] = 0;
        }

        initializeResult = Result<void>::Success();
        endPlayResult = Result<void>::Success();
        registeredAtPreDeinitialize = true;
        unregisterFrom = NoFunction;
        unregisterTarget = 0;
        unregisterResult = Result<void>::Success();
        disableFrom = NoFunction;
        disableTarget = 0;
        disableResult = Result<void>::Success();
        beginPlayPlan = FunctionPlan{};
        beginPlayResult = Result<void>::Success();
    }
};

// 아무것도 하지 않는 다른 Subsystem이다(남의 Subsystem 오류 시험).
class Bystander final : public WorldSubsystem {};

// Initialize에서 앞서 초기화한 Ticker의 함수를 등록해 보고 실패하는 Subsystem이다(초기화 되돌림
// 시험 — Ticker는 이미 목록에 있지만 되돌림이 지운다).
class FailingAfterTicker final : public WorldSubsystem {
public:
    Result<void> Initialize(World& world) noexcept override {
        Ticker* ticker = world.GetSubsystem<Ticker>();
        sawTicker = ticker != nullptr;
        if (ticker != nullptr) {
            registerResult =
                world.RegisterSubsystemTickFunction(*ticker, 0, TickFunctionSettings{});
        }

        return Result<void>::Failure(ErrorCode::DependencyFailed);
    }

    static inline bool sawTicker = false;
    static inline Result<void> registerResult = Result<void>::Success();
};

// 한 단계에서 OnTick하는 Actor다(Subsystem 함수와 섞인 순서 시험).
class PhaseActor final : public Actor {
    ROCKS_NATIVE_TYPE(PhaseActor, Actor, 0x1d7c5a93e04bf862ull, 0x9e30b6d47a15c2f8ull)

public:
    explicit PhaseActor(Allocator& allocator) noexcept : Actor(allocator) {
        PrimaryTick().tick = true;
    }

    void OnTick(const TickContext&) noexcept override {
        Log(tag, 'u');
    }

    char tag = 'A';
};

TickFunctionSettings At(TickPhase phase, int32 priority = 0, bool whenPaused = false) noexcept {
    TickFunctionSettings settings;
    settings.phase = phase;
    settings.priority = priority;
    settings.tickWhenPaused = whenPaused;
    return settings;
}

// WorldSubsystemTests.cpp의 Fixture와 같은 수명 순서다.
struct Fixture {
    explicit Fixture(Span<const WorldSubsystemType> subsystems) noexcept
        : types(allocator), modules(types, allocator) {
        registered = RegisterWorldTypes(modules).IsOk();
        auto token = RegisterNativeClass<PhaseActor>(types);
        registered = registered && token.IsOk();
        if (token) {
            actorToken = token.Value();
        }

        WorldDesc desc;
        desc.name = "Test";
        desc.context = {0x5355425449434bull, 3};
        desc.timeStep = {FrameSeconds, 0.25, 8};
        desc.subsystems = subsystems;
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

const WorldSubsystemType TickerTypes[] = {
    MakeSubsystemType<WorldSubsystem, Bystander>("Bystander"),
    MakeSubsystemType<WorldSubsystem, Ticker>("Ticker"),
};

} // namespace

// 함수마다 등록한 단계에서 돌고, 같은 단계의 Actor Tick과 priority 차례로 섞인다. Initialize
// 안에서는 아직 목록에 없어 등록할 수 없다.
TEST(World_SubsystemTickFunctionPhasesAndPriority) {
    Ticker::Reset();
    Ticker::plans[0] = {true, At(TickPhase::PrePhysics)};
    Ticker::plans[1] = {true, At(TickPhase::PostPhysics, EarlyPriority)};
    Ticker::plans[2] = {true, At(TickPhase::LateUpdate)};
    Ticker::plans[3] = {true, At(TickPhase::PostPhysics, LatePriority)};
    Fixture fixture(TickerTypes);
    REQUIRE(fixture.registered);
    World& world = *fixture.world;
    REQUIRE(world.Initialize());
    CHECK(Ticker::initializeResult.Error() == ErrorCode::InvalidArgument);
    for (uint8 function = 0; function < SubsystemTickFunctionCount; ++function) {
        CHECK(Ticker::postInitializeResults[function].IsOk());
    }

    Ticker& ticker = *world.GetSubsystem<Ticker>();
    CHECK(world.IsSubsystemTickFunctionRegistered(ticker, 0));
    REQUIRE(world.BeginPlay());
    auto actor = world.SpawnActor<PhaseActor>();
    REQUIRE(actor);
    REQUIRE(world.SetTickPhase(actor.Value(), TickPhase::PostPhysics));
    // 첫 프레임은 Actor 시작·단계 반영 프레임이다.
    REQUIRE(world.Tick(FrameSeconds));
    ResetLog();
    REQUIRE(world.Tick(FrameSeconds));
    CHECK(LogIs("S0S1AuS3S2"));
    CHECK(Ticker::phases[0] == TickPhase::PrePhysics);
    CHECK(Ticker::phases[1] == TickPhase::PostPhysics);
    CHECK(Ticker::phases[2] == TickPhase::LateUpdate);
    CHECK(Ticker::phases[3] == TickPhase::PostPhysics);

    // 그래프 덤프는 Subsystem 이름으로 보인다.
    String graph(fixture.allocator);
    REQUIRE(world.DumpTickGraph(graph));
    CHECK(graph.View().Contains(StringView("Subsystem Ticker OnTickFunction1"),
                                StringComparison::CaseSensitive));
    REQUIRE(world.Shutdown());
}

// pause 프레임에는 tickWhenPaused 함수만 돈다. 꺼진 함수는 돌지 않는다.
TEST(World_SubsystemTickFunctionPauseAndEnabled) {
    Ticker::Reset();
    Ticker::plans[0] = {true, At(TickPhase::PrePhysics)};
    Ticker::plans[1] = {true, At(TickPhase::PreRender, 0, true)};
    Fixture fixture(TickerTypes);
    REQUIRE(fixture.registered);
    World& world = *fixture.world;
    REQUIRE(world.Initialize());
    REQUIRE(world.BeginPlay());
    Ticker& ticker = *world.GetSubsystem<Ticker>();
    ResetLog();
    REQUIRE(world.Tick(FrameSeconds));
    CHECK(LogIs("S0S1"));

    world.SetPaused(true);
    ResetLog();
    REQUIRE(world.Tick(FrameSeconds));
    CHECK(LogIs("Sp"));
    world.SetPaused(false);

    REQUIRE(world.SetSubsystemTickFunctionEnabled(ticker, 0, false));
    ResetLog();
    REQUIRE(world.Tick(FrameSeconds));
    CHECK(LogIs("S1"));
    REQUIRE(world.SetSubsystemTickFunctionEnabled(ticker, 0, true));
    ResetLog();
    REQUIRE(world.Tick(FrameSeconds));
    CHECK(LogIs("S0S1"));
    REQUIRE(world.Shutdown());
}

// 실행 중 해제한 함수는 남은 실행에서 바로 빠진다. 종료는 PreDeinitialize 전에 모두 푼다.
TEST(World_SubsystemTickFunctionUnregisterDuringRunAndShutdown) {
    Ticker::Reset();
    Ticker::plans[0] = {true, At(TickPhase::PostPhysics, EarlyPriority)};
    Ticker::plans[1] = {true, At(TickPhase::PostPhysics, LatePriority)};
    Ticker::unregisterFrom = 0;
    Ticker::unregisterTarget = 1;
    Fixture fixture(TickerTypes);
    REQUIRE(fixture.registered);
    World& world = *fixture.world;
    REQUIRE(world.Initialize());
    REQUIRE(world.BeginPlay());
    Ticker& ticker = *world.GetSubsystem<Ticker>();
    ResetLog();
    REQUIRE(world.Tick(FrameSeconds));
    CHECK(LogIs("S0"));
    CHECK(Ticker::unregisterResult.IsOk());
    CHECK(!world.IsSubsystemTickFunctionRegistered(ticker, 1));
    CHECK(world.UnregisterSubsystemTickFunction(ticker, 1).Error() == ErrorCode::NotFound);

    // 해제한 번호는 다시 등록할 수 있다.
    REQUIRE(world.RegisterSubsystemTickFunction(ticker, 1, At(TickPhase::PreRender)));
    ResetLog();
    REQUIRE(world.Tick(FrameSeconds));
    CHECK(LogIs("S0S1"));

    REQUIRE(world.Shutdown());
    // OnWorldEndPlay(EndingPlay)에서는 NotReady, PreDeinitialize에서는 이미 풀려 있다.
    CHECK(Ticker::endPlayResult.Error() == ErrorCode::NotReady);
    CHECK(!Ticker::registeredAtPreDeinitialize);
}

// 오류마다 아무것도 바꾸지 않는다. 게임 진행이 끝난 World에서는 등록돼 있어도 돌지 않는다.
TEST(World_SubsystemTickFunctionErrors) {
    Ticker::Reset();
    Fixture fixture(TickerTypes);
    REQUIRE(fixture.registered);
    World& world = *fixture.world;
    Bystander stranger;
    // 초기화 전에는 이 World의 Subsystem이 없다.
    CHECK(world.RegisterSubsystemTickFunction(stranger, 0, At(TickPhase::PrePhysics)).Error() ==
          ErrorCode::InvalidArgument);
    REQUIRE(world.Initialize());
    Ticker& ticker = *world.GetSubsystem<Ticker>();
    CHECK(world.RegisterSubsystemTickFunction(stranger, 0, At(TickPhase::PrePhysics)).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(world.RegisterSubsystemTickFunction(ticker, OutOfRangeFunction, At(TickPhase::PrePhysics))
              .Error() == ErrorCode::InvalidArgument);
    CHECK(world.RegisterSubsystemTickFunction(ticker, 0, At(TickPhase::Physics)).Error() ==
          ErrorCode::InvalidArgument);
    TickFunctionSettings negative = At(TickPhase::PrePhysics);
    negative.intervalSeconds = NegativeInterval;
    CHECK(world.RegisterSubsystemTickFunction(ticker, 0, negative).Error() ==
          ErrorCode::InvalidArgument);
    TickFunctionSettings notANumber = At(TickPhase::PrePhysics);
    notANumber.intervalSeconds = platform::PlatformMath::QuietNaN<double>();
    CHECK(world.RegisterSubsystemTickFunction(ticker, 0, notANumber).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(!world.IsSubsystemTickFunctionRegistered(ticker, 0));
    CHECK(!world.IsSubsystemTickFunctionRegistered(ticker, OutOfRangeFunction));
    CHECK(world.UnregisterSubsystemTickFunction(ticker, 0).Error() == ErrorCode::NotFound);
    CHECK(world.UnregisterSubsystemTickFunction(stranger, 0).Error() == ErrorCode::InvalidArgument);
    CHECK(world.SetSubsystemTickFunctionEnabled(ticker, 0, false).Error() == ErrorCode::NotFound);
    CHECK(world.SetSubsystemTickFunctionEnabled(ticker, OutOfRangeFunction, false).Error() ==
          ErrorCode::InvalidArgument);

    // Initialized World에서도 등록할 수 있다(게임 진행 시작 전).
    REQUIRE(world.RegisterSubsystemTickFunction(ticker, 0, At(TickPhase::PrePhysics)));
    CHECK(world.RegisterSubsystemTickFunction(ticker, 0, At(TickPhase::PreRender)).Error() ==
          ErrorCode::AlreadyExists);
    // 게임 진행 전 Tick에서는 돌지 않는다.
    ResetLog();
    REQUIRE(world.Tick(FrameSeconds));
    CHECK(LogIs(""));
    REQUIRE(world.BeginPlay());
    ResetLog();
    REQUIRE(world.Tick(FrameSeconds));
    CHECK(LogIs("S0"));
    // 게임 진행이 끝나면(Initialized로 돌아감) 등록이 남아도 돌지 않는다.
    REQUIRE(world.EndPlay(EndPlayReason::Quit));
    CHECK(world.IsSubsystemTickFunctionRegistered(ticker, 0));
    ResetLog();
    REQUIRE(world.Tick(FrameSeconds));
    CHECK(LogIs(""));
    REQUIRE(world.Shutdown());
}

// OnWorldBeginPlay에서 등록할 수 있다. 실행 중 끈 함수는 같은 단계의 남은 실행에서 바로 빠진다.
TEST(World_SubsystemTickFunctionBeginPlayRegistrationAndDisableDuringRun) {
    Ticker::Reset();
    Ticker::plans[0] = {true, At(TickPhase::PostPhysics, EarlyPriority)};
    Ticker::plans[1] = {true, At(TickPhase::PostPhysics, LatePriority)};
    Ticker::beginPlayPlan = {true, At(TickPhase::PreRender)};
    Ticker::disableFrom = 0;
    Ticker::disableTarget = 1;
    Fixture fixture(TickerTypes);
    REQUIRE(fixture.registered);
    World& world = *fixture.world;
    REQUIRE(world.Initialize());
    REQUIRE(world.BeginPlay());
    CHECK(Ticker::beginPlayResult.IsOk());
    Ticker& ticker = *world.GetSubsystem<Ticker>();
    ResetLog();
    REQUIRE(world.Tick(FrameSeconds));
    CHECK(LogIs("S0S2"));
    CHECK(Ticker::disableResult.IsOk());
    CHECK(world.IsSubsystemTickFunctionRegistered(ticker, 1));
    REQUIRE(world.SetSubsystemTickFunctionEnabled(ticker, 1, true));
    ResetLog();
    REQUIRE(world.Tick(FrameSeconds));
    CHECK(LogIs("S0S1S2"));
    REQUIRE(world.Shutdown());
}

namespace {

const WorldSubsystemType RollbackTypes[] = {
    MakeSubsystemType<WorldSubsystem, Ticker>("Ticker"),
    MakeSubsystemType<WorldSubsystem, FailingAfterTicker>("FailingAfterTicker"),
};

} // namespace

// 다른 Subsystem의 Initialize 안에서는 이미 목록에 든 Subsystem의 함수도 등록할 수 없다(뒤
// Subsystem이 실패하면 되돌림이 지우므로). World는 Created로 돌아간다.
TEST(World_SubsystemTickFunctionRejectedDuringInitializeRollback) {
    Ticker::Reset();
    FailingAfterTicker::sawTicker = false;
    FailingAfterTicker::registerResult = Result<void>::Success();
    Fixture fixture(RollbackTypes);
    REQUIRE(fixture.registered);
    World& world = *fixture.world;
    CHECK(world.Initialize().Error() == ErrorCode::DependencyFailed);
    CHECK(FailingAfterTicker::sawTicker);
    CHECK(FailingAfterTicker::registerResult.Error() == ErrorCode::InvalidArgument);
    CHECK(world.State() == WorldState::Created);
}

} // namespace world_subsystem_tick_function_tests_file
