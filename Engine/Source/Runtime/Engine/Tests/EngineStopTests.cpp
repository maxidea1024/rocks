#include <Core/Memory/SystemAllocator.h>
#include <Engine/Engine.h>
#include <Platform/Clock.h>
#include <TestSupport/Test.h>

// 프레임 가운데에서 게임 스레드가 멈췄다 이어 갈 때의 시간 시험이다
// (Docs/Design/SparksDebugger.ko.md 5.3절).
namespace rocks::test {
ModuleLoader& ProcessModules() noexcept;
} // namespace rocks::test

using namespace rocks;
namespace engine_stop_tests_file {

namespace {

constexpr uint64 StopNanoseconds = 30'000'000;

class StoppingHooks final : public EngineLoopHooks {
public:
    // stopAt번째 프레임의 시간 갱신 뒤에 멈춘다.
    void BeginFrame(Engine& engine) noexcept override {
        if (++frames != stopAt) {
            return;
        }

        const uint64 begin = platform::MonotonicNanoseconds();
        while (platform::MonotonicNanoseconds() - begin < StopNanoseconds) {
        }

        stopped = platform::MonotonicNanoseconds() - begin;
        engine.ResumeAfterStop(stopped);
    }

    void OnExecutionResumed(Engine&) noexcept override {
        ++resumed;
    }

    bool IsExitPending(Engine&) noexcept override {
        return closing;
    }

    uint32 frames = 0;
    uint32 stopAt = 0;
    uint32 resumed = 0;
    uint64 stopped = 0;
    bool closing = false;
};

} // namespace

// 멈춘 시간은 다음 프레임의 delta에도 그 프레임의 통계에도 없다.
TEST(Engine_StoppedTimeIsNotGameTime) {
    SystemAllocator allocator;
    StoppingHooks hooks;
    hooks.stopAt = 2;
    EngineConfig config;
    config.modules = &test::ProcessModules();
    config.hooks = &hooks;
    Engine engine(allocator);
    REQUIRE(engine.Initialize(config));
    REQUIRE(engine.RunFrame());
    const uint64 before = platform::MonotonicNanoseconds();
    REQUIRE(engine.RunFrame());
    const uint64 frame = engine.Stats().frameNanoseconds;
    const uint64 middle = platform::MonotonicNanoseconds();
    REQUIRE(hooks.stopped >= StopNanoseconds);
    CHECK(hooks.resumed == 1);
    CHECK(frame + hooks.stopped <= middle - before);
    REQUIRE(engine.RunFrame());
    const uint64 after = platform::MonotonicNanoseconds();
    const uint64 delta = static_cast<uint64>(engine.Time().deltaSeconds * 1.0e9);
    CHECK(delta + hooks.stopped <= after - before);
    CHECK(engine.Stats().frameNanoseconds <= after - middle);
    REQUIRE(engine.Shutdown());
}

// 멈춰 있는 쪽은 hook이 알린 창 닫기와 RequestExit를 모두 본다.
TEST(Engine_ExitPendingAsksTheHooks) {
    SystemAllocator allocator;
    StoppingHooks hooks;
    EngineConfig config;
    config.modules = &test::ProcessModules();
    config.hooks = &hooks;
    Engine engine(allocator);
    REQUIRE(engine.Initialize(config));
    CHECK(!engine.IsExitPending());
    hooks.closing = true;
    CHECK(engine.IsExitPending());
    CHECK(!engine.IsExitRequested()); // 묻기만 한다
    hooks.closing = false;
    engine.RequestExit();
    CHECK(engine.IsExitPending());
    REQUIRE(engine.Shutdown());
}

} // namespace engine_stop_tests_file
