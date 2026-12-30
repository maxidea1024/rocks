#include <Core/Memory/SystemAllocator.h>
#include <Engine/Engine.h>
#include <Engine/EngineBlockingSection.h>
#include <Platform/Thread.h>
#include <TestSupport/Test.h>

// 시험 실행기(Programs/FoundationTests/Private/Main.cpp)가 정의한다.
namespace rocks::test {
ModuleLoader& ProcessModules() noexcept;
} // namespace rocks::test

// 엔진 동기 구간 시험이다(Docs/Design/WorldStreaming 4.7.2절): 구간은 IsInFrame을 바꾸지 않고
// IsBlockingAllowed만 켜며, World Tick 안·다른 구간 안·다른 스레드에서는 열리지 않는다.
using namespace rocks;
namespace engine_blocking_section_tests_file {

namespace {

constexpr const char* TestReason = "EngineBlockingSectionTests";

// 구간을 한 번 열어 본 결과다.
struct SectionProbe {
    void Run(Engine& engine) noexcept {
        ++runs;
        allowedBefore = engine.IsBlockingAllowed();
        {
            EngineBlockingSection section(engine, TestReason);
            open = section.IsOpen();
            allowedInside = engine.IsBlockingAllowed();
            inFrameInside = engine.IsInFrame();
        }

        allowedAfter = engine.IsBlockingAllowed();
    }

    uint32 runs = 0;
    bool allowedBefore = false;
    bool open = false;
    bool allowedInside = false;
    bool inFrameInside = false;
    bool allowedAfter = false;
};

// client Tick(World Tick 전)에서 구간을 연다.
class SectionClient final : public EngineClient {
public:
    void OnEngineTick(Engine& engine) noexcept override {
        probe.Run(engine);
    }

    SectionProbe probe;
};

// 프레임 끝(World Tick 뒤)에서 구간을 연다.
class SectionHooks final : public EngineLoopHooks {
public:
    void EndFrame(Engine& engine) noexcept override {
        probe.Run(engine);
    }

    SectionProbe probe;
};

// World Tick 안에서 구간을 연다.
class SectionWorldSubsystem final : public WorldSubsystem {
public:
    bool IsTickable() const noexcept override {
        return true;
    }

    void OnTick(World&, const TickContext&) noexcept override {
        probe.Run(*engine);
    }

    static inline Engine* engine = nullptr;
    static inline SectionProbe probe;
};

} // namespace

// 프레임 안이라도 World Tick 앞뒤에서는 열리고, World Tick 안에서는 열리지 않는다.
TEST(EngineBlockingSection_FramePhases) {
    SystemAllocator allocator;
    SectionClient client;
    SectionHooks hooks;
    EngineConfig config;
    config.modules = &test::ProcessModules();
    config.client = &client;
    config.hooks = &hooks;
    config.fixedFrameDeltaSeconds = 1.0 / 60.0;
    Engine engine(allocator);
    REQUIRE(engine.Initialize(config));
    SectionWorldSubsystem::engine = &engine;
    SectionWorldSubsystem::probe = SectionProbe{};
    const WorldSubsystemType subsystems[] = {
        MakeSubsystemType<WorldSubsystem, SectionWorldSubsystem>("SectionWorldSubsystem")};
    WorldCreateDesc desc;
    desc.name = "Blocking";
    desc.subsystems = subsystems;
    REQUIRE(engine.CreateWorld(desc));
    REQUIRE(engine.RunFrame());

    const SectionProbe* opened[] = {&client.probe, &hooks.probe};
    for (const SectionProbe* probe : opened) {
        CHECK(probe->runs == 1);
        CHECK(!probe->allowedBefore && probe->open && probe->allowedInside);
        // 구간 안도 프레임 안이다(OpenWorld를 미루는 판정이 바뀌지 않는다).
        CHECK(probe->inFrameInside);
        CHECK(!probe->allowedAfter);
    }

    const SectionProbe& ticked = SectionWorldSubsystem::probe;
    CHECK(ticked.runs == 1);
    CHECK(!ticked.open && !ticked.allowedInside && !ticked.allowedAfter && ticked.inFrameInside);
    REQUIRE(engine.Shutdown());
    SectionWorldSubsystem::engine = nullptr;
}

// 프레임 밖에서도 열린다. 겹친 구간은 열리지 않고, 닫혀도 바깥 구간을 닫지 않는다. 구간 안의
// RunFrame·Run·Shutdown은 Busy이고, Run이 엔진을 멈춘 상태로 만들지 않는다.
TEST(EngineBlockingSection_NestingAndReentry) {
    SystemAllocator allocator;
    EngineConfig config;
    config.modules = &test::ProcessModules();
    config.fixedFrameDeltaSeconds = 1.0 / 60.0;
    Engine engine(allocator);
    REQUIRE(engine.Initialize(config));
    {
        EngineBlockingSection outer(engine, TestReason);
        CHECK(outer.IsOpen() && engine.IsBlockingAllowed() && !engine.IsInFrame());
        {
            EngineBlockingSection inner(engine, TestReason);
            CHECK(!inner.IsOpen());
        }

        CHECK(outer.IsOpen() && engine.IsBlockingAllowed());
        CHECK(engine.RunFrame().Error() == ErrorCode::Busy);
        CHECK(engine.Run().Error() == ErrorCode::Busy);
        CHECK(engine.State() == EngineState::Running);
        CHECK(engine.Shutdown().Error() == ErrorCode::Busy);
    }

    CHECK(!engine.IsBlockingAllowed());
    REQUIRE(engine.RunFrame());
    REQUIRE(engine.Shutdown());
}

// 엔진의 게임 스레드가 아닌 곳에서는 열리지 않는다.
TEST(EngineBlockingSection_OtherThread) {
    SystemAllocator allocator;
    EngineConfig config;
    config.modules = &test::ProcessModules();
    Engine engine(allocator);
    REQUIRE(engine.Initialize(config));
    struct Shared {
        Engine* engine;
        bool open;
    } shared{&engine, true};
    platform::Thread thread;
    REQUIRE(thread.Start(
                [](void* user) noexcept {
                    Shared& value = *static_cast<Shared*>(user);
                    EngineBlockingSection section(*value.engine, TestReason);
                    value.open = section.IsOpen();
                },
                &shared) == platform::ThreadStatus::Success);
    REQUIRE(thread.Join() == platform::ThreadStatus::Success);
    CHECK(!shared.open && !engine.IsBlockingAllowed());
    REQUIRE(engine.Shutdown());
}

} // namespace engine_blocking_section_tests_file
