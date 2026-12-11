#pragma once

// navigation tile job 시험 도우미다(Docs/Design/Navigation 4.10절 NV4b): worker scheduler, 시간
// 없이 job을 막는 gate와 그 hook 접점이다.
#include <Core/Memory/SystemAllocator.h>
#include <Navigation/NavTileJobTestHooks.h>
#include <Platform/Atomics.h>
#include <Platform/Sync.h>
#include <Task/WorkerScheduler.h>
#include <TestSupport/Test.h>

namespace rocks::test::nav_tile_job_gate {

// gate에 들어온 수를 세는 semaphore 한도다.
constexpr uint32 MaxGateEntries = 1024;

// tile job worker다(SubsystemFixture scheduler). fixture보다 먼저 만들어 나중에 끝낸다.
struct TileWorkers {
    explicit TileWorkers(uint32 count) noexcept : scheduler(allocator) {
        started = scheduler.Start({.workerCount = count}).IsOk();
    }

    ~TileWorkers() {
        if (started) {
            CHECK(scheduler.Shutdown());
        }
    }

    SystemAllocator allocator;
    WorkerScheduler scheduler;
    bool started = false;
};

// worker를 시험이 풀 때까지 막는 gate다(시간 없이 job을 실행 중·시작 전에 둔다). Pass는 들어온
// 수를 올리고 Open까지 기다린다. 기다리기 전에 job을 냈는지 먼저 단언한다(회귀로 job이 없으면
// 멈추지 않고 실패한다).
class TestGate {
public:
    TestGate() noexcept : entered_(0, MaxGateEntries) {
    }

    void Pass() noexcept {
        (void)platform::AtomicFetchAdd(&entries_, 1u);
        (void)entered_.Release();
        (void)open_.Wait();
    }

    // 하나가 들어올 때까지 기다린다.
    bool WaitEntered() noexcept {
        return entered_.Wait() == platform::WaitResult::Signaled;
    }

    void Open() noexcept {
        open_.Signal();
    }

    // 지금까지 들어온 수다(열린 뒤 지나간 것 포함).
    uint32 Entries() const noexcept {
        return platform::AtomicLoad(&entries_);
    }

private:
    platform::ManualResetEvent open_;
    platform::Semaphore entered_;
    uint32 entries_ = 0;
};

// tile job 몸체가 짓기 전에 gate를 지나게 하는 시험 접점이다(gate·worker보다 늦게 만들고 먼저
// 푼다 — 그때 job이 없어야 한다).
class TileJobHooksScope {
public:
    explicit TileJobHooksScope(TestGate& gate) noexcept {
        hooks_.beforeBuild = &PassGate;
        hooks_.context = &gate;
        navigation::SetTileJobHooksForTesting(&hooks_);
    }

    ~TileJobHooksScope() {
        navigation::SetTileJobHooksForTesting(nullptr);
    }

    TileJobHooksScope(const TileJobHooksScope&) = delete;
    TileJobHooksScope& operator=(const TileJobHooksScope&) = delete;

    // 다음 Submit부터 error로 실패시킨다(None이면 끈다). worker는 이 칸을 읽지 않는다.
    void FailSubmit(ErrorCode error) noexcept {
        hooks_.failSubmit = error;
    }

    // 다음 commit부터 error로 실패시킨다(None이면 끈다).
    void FailCommit(ErrorCode error) noexcept {
        hooks_.failCommit = error;
    }

private:
    static void PassGate(void* gate) noexcept {
        static_cast<TestGate*>(gate)->Pass();
    }

    navigation::NavTileJobTestHooks hooks_;
};

// 끝날 때 gate를 연다(fixture 뒤에 두면 World 정리가 막힌 job을 기다리기 전에 연다 — REQUIRE로
// 일찍 끝나도 멈추지 않는다).
class GateOpener {
public:
    explicit GateOpener(TestGate& gate) noexcept : gate_(gate) {
    }

    ~GateOpener() {
        gate_.Open();
    }

    GateOpener(const GateOpener&) = delete;
    GateOpener& operator=(const GateOpener&) = delete;

private:
    TestGate& gate_;
};

} // namespace rocks::test::nav_tile_job_gate
