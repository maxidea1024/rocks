#include <Core/Memory/SystemAllocator.h>
#include <Engine/AppLifecyclePump.h>
#include <Engine/Engine.h>
#include <Platform/Clock.h>
#include <TestSupport/Test.h>

// 시험 실행기(Programs/FoundationTests/Private/Main.cpp)가 정의한다.
namespace rocks::test {
ModuleLoader& ProcessModules() noexcept;
} // namespace rocks::test

// 앱 수명 이벤트의 전달과 뒤로 간 동안의 기다림이다(Docs/Design/AudioSystem 3.62.4, 3.62.5절).
// 이벤트는 시험용 큐에 직접 넣고, 호스트의 기다림은 다음 이벤트를 넣는 것으로 대신한다(sleep 없음).
using namespace rocks;
namespace app_lifecycle_pump_tests_file {

namespace {

using platform::AppLifecycleEvent;

constexpr uint32 MaxNotes = 16;

struct Note {
    char receiver = 0;
    AppLifecycleEvent event = AppLifecycleEvent::LowMemory;
};

struct Notes {
    void Add(char receiver, AppLifecycleEvent event) noexcept {
        if (count < MaxNotes) {
            notes[count++] = Note{receiver, event};
        }
    }

    bool Is(uint32 index, char receiver, AppLifecycleEvent event) const noexcept {
        return index < count && notes[index].receiver == receiver && notes[index].event == event;
    }

    Note notes[MaxNotes];
    uint32 count = 0;
};

Notes recorded;

class NotingSubsystem final : public EngineSubsystem {
public:
    void OnAppLifecycleEvent(Engine&, AppLifecycleEvent event) noexcept override {
        recorded.Add('s', event);
    }
};

class NotingClient final : public EngineClient {
public:
    void OnAppLifecycleEvent(Engine&, AppLifecycleEvent event) noexcept override {
        recorded.Add('c', event);
    }
};

class PumpHost final : public EngineLoopHooks, public AppLifecyclePump::Host {
public:
    void PumpEvents(Engine& engine) noexcept override {
        ++frames;
        pump.Dispatch(engine);
        pump.WaitWhileInBackground(engine, *this);
    }

    void PumpWindow() noexcept override {
        ++windowPumps;
    }

    void WaitForWork() noexcept override {
        ++waits;
        // 기다림이 실제 시간을 쓰게 해 delta에서 빠지는지 본다.
        const uint64 until = platform::MonotonicNanoseconds() + spinNanoseconds;
        while (platform::MonotonicNanoseconds() < until) {
        }

        if (waits == exitAtWait) {
            exit = true;
        } else if (waits == foregroundAtWait) {
            queue.Post(AppLifecycleEvent::EnteredForeground);
        }
    }

    bool IsExitRequested() noexcept override {
        return exit;
    }

    platform::AppLifecycleQueue queue;
    AppLifecyclePump pump{&queue};
    uint32 frames = 0;
    uint32 windowPumps = 0;
    uint32 waits = 0;
    uint32 exitAtWait = 0;
    uint32 foregroundAtWait = 0;
    uint64 spinNanoseconds = 0;
    bool exit = false;
};

struct Rig {
    Rig() noexcept : engine(allocator) {
        recorded = Notes{};
        EngineConfig config;
        config.modules = &test::ProcessModules();
        config.subsystems = Span<const EngineSubsystemType>(&type, 1);
        config.hooks = &host;
        config.client = &client;
        initialized = engine.Initialize(config).IsOk();
    }

    ~Rig() noexcept {
        CHECK(engine.Shutdown());
    }

    SystemAllocator allocator;
    const EngineSubsystemType type = MakeSubsystemType<EngineSubsystem, NotingSubsystem>("Noting");
    PumpHost host;
    NotingClient client;
    Engine engine;
    bool initialized = false;
};

} // namespace

// Subsystem 다음에 client가 넣은 차례로 받는다.
TEST(Engine_AppLifecycleOrder) {
    Rig rig;
    REQUIRE(rig.initialized);
    rig.host.queue.Post(AppLifecycleEvent::Deactivated);
    rig.host.queue.Post(AppLifecycleEvent::LowMemory);
    CHECK(recorded.count == 0);
    REQUIRE(rig.engine.RunFrame());
    CHECK(recorded.count == 4);
    CHECK(recorded.Is(0, 's', AppLifecycleEvent::Deactivated) &&
          recorded.Is(1, 'c', AppLifecycleEvent::Deactivated));
    CHECK(recorded.Is(2, 's', AppLifecycleEvent::LowMemory) &&
          recorded.Is(3, 'c', AppLifecycleEvent::LowMemory));
    CHECK(rig.host.waits == 0);
}

// 뒤로 간 프레임은 돌아올 때까지 PumpEvents에 머물며 창을 펌프한다. 기다린 시간은 delta에 없다.
TEST(Engine_AppLifecyclePausesLoop) {
    constexpr uint64 SpinNanoseconds = 20000000;
    Rig rig;
    REQUIRE(rig.initialized);
    const uint64 begin = platform::MonotonicNanoseconds();
    REQUIRE(rig.engine.RunFrame());
    rig.host.queue.Post(AppLifecycleEvent::EnteredBackground);
    rig.host.foregroundAtWait = 3;
    rig.host.spinNanoseconds = SpinNanoseconds;
    const uint64 frame = rig.engine.Time().frameIndex;
    REQUIRE(rig.engine.RunFrame());
    const double elapsed = static_cast<double>(platform::MonotonicNanoseconds() - begin) * 1.0e-9;
    CHECK(rig.host.waits == 3 && rig.host.windowPumps == 3 && rig.host.frames == 2);
    CHECK(rig.engine.Time().frameIndex == frame + 1 && !rig.host.pump.IsInBackground());
    CHECK(recorded.count == 4 && recorded.Is(2, 's', AppLifecycleEvent::EnteredForeground));
    // 앞 프레임부터 지난 시간에서 기다린 시간(적어도 3번의 spin)이 빠졌다.
    const double waited = 3.0 * static_cast<double>(SpinNanoseconds) * 1.0e-9;
    CHECK(rig.engine.Time().deltaSeconds <= elapsed - waited);
    CHECK(static_cast<double>(rig.engine.Stats().frameNanoseconds) * 1.0e-9 <= elapsed - waited);
    rig.host.spinNanoseconds = 0;
    REQUIRE(rig.engine.RunFrame());
    CHECK(rig.host.waits == 3);
}

// 뒤에 있는 동안 종료 요청이 오면 깨어난다. 아직 뒤에 있는 채고, 다음 프레임은 기다리지 않는다.
TEST(Engine_AppLifecycleExitsInBackground) {
    Rig rig;
    REQUIRE(rig.initialized);
    rig.host.queue.Post(AppLifecycleEvent::EnteredBackground);
    rig.host.exitAtWait = 2;
    REQUIRE(rig.engine.RunFrame());
    CHECK(rig.host.waits == 2 && rig.host.pump.IsInBackground());
    REQUIRE(rig.engine.RunFrame());
    CHECK(rig.host.waits == 2);
}

// 뺀 시간이 잰 시간보다 길면 delta는 0이고, 다음 프레임부터 다시 잰다.
TEST(Engine_ExcludeElapsedTimeClampsDelta) {
    constexpr uint64 OneHour = 3600000000000ull;
    Rig rig;
    REQUIRE(rig.initialized);
    REQUIRE(rig.engine.RunFrame());
    rig.engine.ExcludeElapsedTime(OneHour);
    REQUIRE(rig.engine.RunFrame());
    CHECK(rig.engine.Time().deltaSeconds == 0.0);
    REQUIRE(rig.engine.RunFrame());
    CHECK(rig.engine.Time().deltaSeconds >= 0.0 && rig.engine.Time().deltaSeconds < 60.0);
}

} // namespace app_lifecycle_pump_tests_file
