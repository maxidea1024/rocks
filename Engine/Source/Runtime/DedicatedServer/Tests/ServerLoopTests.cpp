#include <Core/Memory/SystemAllocator.h>
#include <DedicatedServer/ServerLoop.h>
#include <Gameplay/GameDirector.generated.h>
#include <Gameplay/GameDirector.h>
#include <Gameplay/GameInstance.generated.h>
#include <Gameplay/GameInstanceClient.h>
#include <Gameplay/LocalPlayer.generated.h>
#include <TestSupport/Test.h>
#include <World/World.h>

// 시험 실행기(Programs/FoundationTests/Private/Main.cpp)가 정의한다.
namespace rocks::test {
ModuleLoader& ProcessModules() noexcept;
} // namespace rocks::test

// 전용 서버 루프의 시험이다(Docs/Design/BuildTargets 3.7절 BS7c). 진짜 엔진을 시험이 정하는 시계로
// 돌린다. 실제 시간에 기대지 않는다.
using namespace rocks;
namespace dedicated_server_loop_tests_file {

namespace {

constexpr uint64 Millisecond = 1'000'000;

bool exitWanted = false;

bool IsExitWanted() noexcept {
    return exitWanted;
}

class ManualClock final : public ServerLoopClock {
public:
    uint64 NowNanoseconds() noexcept override {
        return now;
    }

    void WaitNanoseconds(uint64 nanoseconds) noexcept override {
        now += nanoseconds;
        waited += nanoseconds;
        ++waits;
    }

    uint64 now = 5'000 * Millisecond;
    uint64 waited = 0;
    uint32 waits = 0;
};

// 서버 하나다. RunTick(걸린 시간)이 frame 하나를 돌고 그동안 시계를 그만큼 옮긴 것으로 친다.
struct ServerBed {
    ServerBed() noexcept : client(allocator, game), engine(allocator) {
        exitWanted = false;
    }

    ~ServerBed() {
        CHECK(engine.Shutdown());
    }

    Result<void> Start(uint32 tickRate, uint32 maxCatchUpTicks = 4) noexcept {
        if (auto ready = loop.TryInitialize({.tickRate = tickRate,
                                             .maxCatchUpTicks = maxCatchUpTicks,
                                             .isExitRequested = &IsExitWanted,
                                             .clock = &clock});
            !ready) {
            return ready;
        }

        loop.Configure(config, game.timeStep);
        game.netMode = NetMode::DedicatedServer;
        game.defaultMap.name = "Server";
        config.client = &client;
        config.modules = &test::ProcessModules();
        config.publishProcessState = false;
        return engine.Initialize(config);
    }

    void RunTick(uint64 busyNanoseconds) noexcept {
        REQUIRE(engine.RunFrame());
        clock.now += busyNanoseconds;
    }

    template <class Function>
    void WithWorld(Function&& function) noexcept {
        auto used = client.WithInstance([&](GameInstance& instance) noexcept {
            World* world = instance.CurrentWorld();
            REQUIRE(world != nullptr);
            function(*world);
        });
        REQUIRE(used);
    }

    uint64 FixedSteps() noexcept {
        auto steps = client.WithInstance([](GameInstance& instance) noexcept {
            World* world = instance.CurrentWorld();
            return world != nullptr ? world->Clock().FixedStepCount() : 0;
        });
        return steps ? steps.Value() : 0;
    }

    SystemAllocator allocator;
    ManualClock clock;
    GameInstanceConfig game;
    ServerLoop loop;
    EngineConfig config;
    GameInstanceClient client;
    Engine engine;
};

} // namespace

TEST(ServerLoop_EveryFrameIsOneFixedStep) {
    constexpr uint32 Rates[] = {10, 60, 144, 240};
    for (const uint32 rate : Rates) {
        ServerBed bed;
        REQUIRE(bed.Start(rate));
        const uint64 begin = bed.clock.now;
        for (uint32 tick = 0; tick < 2 * rate + 1; ++tick) {
            bed.RunTick(Millisecond);
            REQUIRE(bed.FixedSteps() == tick + 1);
        }

        // 마지막 tick은 정확히 2초 뒤에 시작했다.
        CHECK(bed.clock.now == begin + 2'001 * Millisecond);
        const ServerLoopStats& stats = bed.loop.Stats();
        CHECK(stats.ticks == 2 * rate + 1);
        CHECK(stats.droppedTicks == 0 && stats.overrunTicks == 0);
        CHECK(stats.lastTickNanoseconds == Millisecond && stats.maxTickNanoseconds == Millisecond);
        CHECK(stats.measuredTickRate > rate - 0.01 && stats.measuredTickRate < rate + 0.01);
    }
}

TEST(ServerLoop_TimeDilationAndPauseChangeTheSteps) {
    ServerBed bed;
    REQUIRE(bed.Start(60, 1));
    bed.RunTick(Millisecond);
    REQUIRE(bed.FixedSteps() == 1);
    // 따라잡기 상한(1)은 배율이 만드는 스텝 수를 자르지 않는다.
    bed.WithWorld([](World& world) noexcept { REQUIRE(world.SetTimeDilation(20.0)); });
    bed.RunTick(Millisecond);
    CHECK(bed.FixedSteps() == 21);
    bed.WithWorld([](World& world) noexcept {
        REQUIRE(world.SetTimeDilation(1.0));
        world.SetPaused(true);
    });
    bed.RunTick(Millisecond);
    CHECK(bed.FixedSteps() == 21);
    bed.WithWorld([](World& world) noexcept { world.SetPaused(false); });
    bed.RunTick(Millisecond);
    CHECK(bed.FixedSteps() == 22);
    CHECK(bed.loop.Stats().ticks == 4 && bed.loop.Stats().droppedTicks == 0);
}

TEST(ServerLoop_RaisesLimitsBelowOneTick) {
    ServerBed bed;
    bed.game.timeStep.maxFrameDeltaSeconds = 0.01;
    bed.game.timeStep.maxSubsteps = 1;
    REQUIRE(bed.Start(10));
    for (uint32 tick = 0; tick < 5; ++tick) {
        bed.RunTick(Millisecond);
    }

    CHECK(bed.FixedSteps() == 5);
    // 넉넉한 값은 그대로 둔다.
    TimeStepPolicy generous;
    generous.maxFrameDeltaSeconds = 1.0;
    generous.maxSubsteps = 100;
    EngineConfig config;
    bed.loop.Configure(config, generous);
    CHECK(generous.maxFrameDeltaSeconds == 1.0 && generous.maxSubsteps == 100);
}

TEST(ServerLoop_ShutdownCountsTheLastTick) {
    ServerBed bed;
    REQUIRE(bed.Start(10));
    bed.RunTick(150 * Millisecond);
    CHECK(bed.loop.Stats().maxTickNanoseconds == 0);
    REQUIRE(bed.engine.Shutdown());
    const ServerLoopStats& stats = bed.loop.Stats();
    CHECK(stats.lastTickNanoseconds == 150 * Millisecond && stats.overrunTicks == 1);
}

TEST(ServerLoop_HasNoLocalPlayer) {
    ServerBed bed;
    REQUIRE(bed.Start(60));
    auto players = bed.client.WithInstance(
        [](GameInstance& instance) noexcept { return instance.LocalPlayerCount(); });
    CHECK(players && players.Value() == 0);
}

TEST(ServerLoop_CatchesUpAfterASlowTick) {
    ServerBed bed;
    REQUIRE(bed.Start(10));
    bed.RunTick(350 * Millisecond);
    CHECK(bed.clock.waits == 0);
    // 100·200·300 ms의 tick 셋을 쉬지 않고 돈다.
    for (uint32 tick = 0; tick < 3; ++tick) {
        bed.RunTick(Millisecond);
        CHECK(bed.clock.waits == 0);
    }

    // 350 + 3 ms에서 400 ms까지 기다린다.
    bed.RunTick(Millisecond);
    CHECK(bed.clock.waits == 1 && bed.clock.waited == 47 * Millisecond);
    CHECK(bed.FixedSteps() == 5);
    const ServerLoopStats& stats = bed.loop.Stats();
    CHECK(stats.droppedTicks == 0 && stats.overrunTicks == 1);
    CHECK(stats.maxTickNanoseconds == 350 * Millisecond);
}

TEST(ServerLoop_DropsTicksItCannotCatchUp) {
    ServerBed bed;
    REQUIRE(bed.Start(10, 2));
    bed.RunTick(1'000 * Millisecond);
    // 열이 밀렸고 둘만 따라잡는다. 버린 tick의 고정 스텝은 돌지 않는다.
    bed.RunTick(0);
    bed.RunTick(0);
    CHECK(bed.clock.waits == 0);
    bed.RunTick(0);
    CHECK(bed.clock.waits == 1 && bed.clock.waited == 100 * Millisecond);
    CHECK(bed.loop.Stats().droppedTicks == 8);
    CHECK(bed.FixedSteps() == 4);
}

TEST(ServerLoop_ExitRequestEndsTheRun) {
    ServerBed bed;
    REQUIRE(bed.Start(60));
    bed.RunTick(Millisecond);
    exitWanted = true;
    // 요청을 본 frame이 마지막이고 기다리지 않는다.
    REQUIRE(bed.engine.Run());
    CHECK(bed.loop.Stats().ticks == 2);
    CHECK(bed.clock.waits == 0);
    exitWanted = false;
}

TEST(ServerLoop_RunStopsAtTheFrameLimit) {
    ServerBed bed;
    bed.config.maxFrames = 5;
    REQUIRE(bed.Start(60));
    REQUIRE(bed.engine.Run());
    CHECK(bed.loop.Stats().ticks == 5 && bed.FixedSteps() == 5);
}

TEST(ServerLoop_RejectsInvalidSettings) {
    ManualClock clock;
    const ServerLoopDesc invalid[] = {
        {.tickRate = ServerLoopDesc::MinTickRate - 1, .clock = &clock},
        {.tickRate = ServerLoopDesc::MaxTickRate + 1, .clock = &clock},
        {.maxCatchUpTicks = 0, .clock = &clock},
        {.maxCatchUpTicks = TimeStepPolicy::MaxSubsteps + 1, .clock = &clock},
        {.isExitRequested = nullptr, .clock = &clock}};
    for (const ServerLoopDesc& desc : invalid) {
        ServerLoop loop;
        CHECK(loop.TryInitialize(desc).Error() == ErrorCode::InvalidArgument);
    }

    ServerLoop loop;
    REQUIRE(loop.TryInitialize({.clock = &clock}));
    CHECK(loop.TryInitialize({.clock = &clock}).Error() == ErrorCode::AlreadyExists);
}

} // namespace dedicated_server_loop_tests_file
