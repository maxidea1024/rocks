#pragma once

// navigation tile job 시험 도우미다(Docs/Design/Navigation 4.10절 NV4b): worker scheduler, 시간
// 없이 job을 막는 gate와 그 hook 접점이다. 비동기 경로 작업 gate(6.5절 NV6c)도 둔다.
#include <Core/Memory/SystemAllocator.h>
#include <Navigation/NavTileJobTestHooks.h>
#include <Navigation/NavigationWorldSubsystem.h>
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

// 비동기 질의 gate다(시간 없이 작업을 질의 사이에 둔다). allowed번째 질의까지는 지나가고 그 뒤
// 질의는 중단 hook(onQueryStop)이 풀 때까지 기다린다. 들어온 수를 세어 시험이 작업 위치를
// 안다. 중단이 worker가 gate에 닿기 전에 와도 막히지 않는다: 중단은 표지(stopPending)를 남기고,
// 기다리는 쪽과 중단 쪽 가운데 표지를 먼저 가져간 쪽 하나만 풀기를 정한다.
class QueryGate {
public:
    QueryGate() noexcept : entered_(0, MaxGateEntries), released_(0, MaxGateEntries) {
    }

    // 허용 수를 바꾸고 남은 중단 표지를 지운다(단계 사이에 부른다).
    void Allow(uint32 count) noexcept {
        platform::AtomicStore(&allowed_, count);
        platform::AtomicStore(&stopPending_, 0u);
    }

    void Pass() noexcept {
        const uint32 entry = platform::AtomicFetchAdd(&entries_, 1u) + 1u;
        if (entry <= platform::AtomicLoad(&allowed_)) {
            (void)entered_.Release();
            return;
        }

        (void)platform::AtomicFetchAdd(&waiting_, 1u);
        (void)entered_.Release();
        if (platform::AtomicExchange(&stopPending_, 0u) == 0u) {
            (void)released_.Wait();
        }

        (void)platform::AtomicFetchSub(&waiting_, 1u);
    }

    // 중단 hook이다(게임 스레드): 그때 navmesh 판·빌드 번호를 남기고 기다리는(또는 곧 기다릴)
    // 질의를 푼다.
    void OnStop() noexcept {
        ++stops;
        if (navigation != nullptr) {
            stopVersion = navigation->AgentNavMesh(0).Version();
            stopSerial = navigation->AgentNavMesh(0).BuildSerial();
        }

        platform::AtomicStore(&stopPending_, 1u);
        if (platform::AtomicLoad(&waiting_) > 0u &&
            platform::AtomicExchange(&stopPending_, 0u) == 1u) {
            (void)released_.Release();
        }
    }

    // count번 들어올 때까지 기다린다.
    bool WaitEntered(uint32 count) noexcept {
        for (uint32 i = 0; i < count; ++i) {
            if (entered_.Wait() != platform::WaitResult::Signaled) {
                return false;
            }
        }

        return true;
    }

    NavigationWorldSubsystem* navigation = nullptr;
    uint32 stops = 0;
    uint64 stopVersion = 0;
    uint64 stopSerial = 0;

private:
    platform::Semaphore entered_;
    platform::Semaphore released_;
    uint32 entries_ = 0;
    uint32 allowed_ = MaxGateEntries;
    uint32 waiting_ = 0;
    uint32 stopPending_ = 0;
};

// 비동기 질의 gate 시험 접점이다(gate·worker보다 늦게, fixture보다 먼저 만든다 — World 정리의
// 중단이 기다리는 질의를 푼다).
class QueryHooksScope {
public:
    explicit QueryHooksScope(QueryGate& gate) noexcept {
        hooks_.beforeQuery = &PassGate;
        hooks_.onQueryStop = &StopGate;
        hooks_.context = &gate;
        navigation::SetTileJobHooksForTesting(&hooks_);
    }

    ~QueryHooksScope() {
        navigation::SetTileJobHooksForTesting(nullptr);
    }

    QueryHooksScope(const QueryHooksScope&) = delete;
    QueryHooksScope& operator=(const QueryHooksScope&) = delete;

    navigation::NavTileJobTestHooks& Hooks() noexcept {
        return hooks_;
    }

private:
    static void PassGate(void* gate) noexcept {
        static_cast<QueryGate*>(gate)->Pass();
    }

    static void StopGate(void* gate) noexcept {
        static_cast<QueryGate*>(gate)->OnStop();
    }

    navigation::NavTileJobTestHooks hooks_;
};

} // namespace rocks::test::nav_tile_job_gate
