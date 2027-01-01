#include <Base/InitializerList.h>
#include <Core/Memory/SystemAllocator.h>
#include <Platform/Atomics.h>
#include <Platform/Sync.h>
#include <Platform/Thread.h>
#include <Task/WorkerScheduler.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

using namespace rocks;

namespace worker_scheduler_kept_record_tests_file {
namespace {

using Body = Function<void(WorkerTaskContext&)>;

constexpr uint32 Workers = 4;

WorkerSchedulerConfig ConfigOf(uint32 kept) noexcept {
    WorkerSchedulerConfig config;
    config.workerCount = Workers;
    config.keptRecords = kept;
    return config;
}

// 할당이 시도되면 실패하는 동안에도 받는지 본다. 다른 스레드에서 세지 않도록 제출은 한 스레드만
// 한다.
TEST(WorkerSchedulerKeptRecords_SubmitsNeedNoAllocation) {
    constexpr uint32 Together = 8;
    SystemAllocator system;
    ::rocks::test::NFailAllocator counted(system);
    {
        WorkerScheduler scheduler(counted);
        // 기다린 작업의 기록을 worker가 아직 쥐고 있을 수 있다. worker마다 하나다.
        REQUIRE(scheduler.Start(ConfigOf(Together + Workers)));
        const uint64 before = counted.Attempts();
        uint32 ran = 0;
        bool isRight = true;
        for (uint32 round = 0; round < 500; ++round) {
            WorkerTaskHandle handles[Together];
            for (uint32 at = 0; at < Together; ++at) {
                auto body = Body::TryCreate(system, [&ran](WorkerTaskContext&) noexcept {
                    platform::AtomicFetchAdd(&ran, 1u);
                });
                REQUIRE(body);
                // 하나는 앞의 것을 기다린다. 의존도 기록을 쥔다.
                const Span<const WorkerTaskHandle> after(handles, at == Together - 1 ? at : 0);
                auto handle = scheduler.Submit(Move(body.Value()), after);
                REQUIRE(handle);
                handles[at] = Move(handle.Value());
            }
            for (WorkerTaskHandle& handle : handles) {
                auto waited = handle.Wait();
                auto status = handle.Status();
                isRight = isRight && waited && status &&
                          status.Value().state == WorkerTaskState::Succeeded;
            }
        }
        CHECK((isRight && ran == Together * 500));
        CHECK(counted.Attempts() == before);
        REQUIRE(scheduler.Shutdown());
    }
    CHECK(system.Stats().liveAllocations == 0);
}

// 외부 이벤트는 만들고 끝내는 것이 모두 부른 스레드에서 일어나므로 자리의 수를 정확히 볼 수 있다.
TEST(WorkerSchedulerKeptRecords_ExtraRecordsAreGivenBack) {
    constexpr uint32 Kept = 2;
    constexpr uint32 Extra = 3;
    SystemAllocator system;
    ::rocks::test::NFailAllocator counted(system);
    {
        WorkerScheduler scheduler(counted);
        REQUIRE(scheduler.Start(ConfigOf(Kept)));
        const uint64 live = system.Stats().liveAllocations;
        for (uint32 round = 0; round < 3; ++round) {
            const uint64 before = counted.Attempts();
            WorkerTaskEvent events[Kept + Extra];
            for (uint32 at = 0; at < Kept + Extra; ++at) {
                auto event = scheduler.TryCreateEvent();
                REQUIRE(event);
                events[at] = Move(event.Value());
                CHECK(counted.Attempts() - before == (at < Kept ? 0 : at + 1 - Kept));
            }
            CHECK(system.Stats().liveAllocations == live + Extra);
            for (WorkerTaskEvent& event : events) {
                auto triggered = event.TryTrigger();
                CHECK((triggered && triggered.Value()));
                event = WorkerTaskEvent();
            }
            CHECK(system.Stats().liveAllocations == live);
        }

        // 잡아 둔 자리가 없으면 전과 같이 할당 오류를 돌려주고, 있으면 메모리가 없어도 받는다.
        auto first = scheduler.TryCreateEvent();
        auto second = scheduler.TryCreateEvent();
        REQUIRE((first && second));
        counted.FailFromAttempt(1);
        auto third = scheduler.TryCreateEvent();
        CHECK((!third && third.Error() == ErrorCode::OutOfMemory));
        CHECK(scheduler.Stats().reservedSubmissions == 0);
        first.Value() = WorkerTaskEvent();
        counted.DisableFailure();
    }
    CHECK(system.Stats().liveAllocations == 0);
}

// 메모리가 모자라 시작하지 못하면 아무것도 남지 않고, 그 뒤에 다시 시작할 수 있다.
TEST(WorkerSchedulerKeptRecords_AFailedStartLeavesNothing) {
    constexpr uint32 Kept = 3;
    constexpr uint64 Needed = 2 + Kept; // 상태, worker 표, 기록 자리
    SystemAllocator system;
    for (uint64 nth = 1; nth <= Needed + 1; ++nth) {
        {
            ::rocks::test::NFailAllocator failing(system);
            WorkerScheduler scheduler(failing);
            failing.FailOnAttempt(nth);
            auto started = scheduler.Start(ConfigOf(Kept));
            CHECK(started.IsOk() == (nth > Needed));
            if (!started) {
                CHECK(started.Error() == ErrorCode::OutOfMemory);
                CHECK(system.Stats().liveAllocations == (nth == 1 ? 0 : 1)); // 상태만 남는다
                failing.DisableFailure();
                CHECK(scheduler.Start(ConfigOf(Kept)));
            }
            CHECK(system.Stats().liveAllocations == Needed);
        }
        CHECK(system.Stats().liveAllocations == 0);
    }

    // 스레드를 만들지 못한 때다.
    const auto refuse = [](void*, platform::Thread&, platform::Thread::Entry, void*) noexcept {
        return platform::ThreadStatus::SystemError;
    };
    {
        WorkerScheduler scheduler(system);
        WorkerSchedulerConfig config = ConfigOf(Kept);
        config.launch = refuse;
        CHECK(!scheduler.Start(config));
        CHECK(system.Stats().liveAllocations == 1);

        config = ConfigOf(65'537);
        auto tooMany = scheduler.Start(config);
        CHECK((!tooMany && tooMany.Error() == ErrorCode::InvalidArgument));
    }
    CHECK(system.Stats().liveAllocations == 0);
}

// 다시 시작할 때마다 그때의 수를 따르고, scheduler보다 오래 남은 handle의 기록은 마지막 handle이
// 돌려준다.
TEST(WorkerSchedulerKeptRecords_HandlesMayOutliveTheScheduler) {
    SystemAllocator system;
    {
        WorkerTaskHandle left;
        {
            WorkerScheduler scheduler(system);
            for (const uint32 kept : {4u, 0u, 2u}) {
                REQUIRE(scheduler.Start(ConfigOf(kept)));
                auto event = scheduler.TryCreateEvent();
                REQUIRE(event);
                auto handle = event.Value().Handle().Clone();
                REQUIRE(handle);
                CHECK(event.Value().TryTrigger());
                left = Move(handle.Value()); // 앞 세대의 기록을 놓는다
                event.Value() = WorkerTaskEvent();
                REQUIRE(scheduler.Shutdown());
                CHECK(system.Stats().liveAllocations == 2); // 상태와 left의 기록
            }
        }
        auto status = left.Status();
        CHECK((status && status.Value().state == WorkerTaskState::Succeeded));
        CHECK(system.Stats().liveAllocations == 2);
    }
    CHECK(system.Stats().liveAllocations == 0);
}

// 여러 스레드가 함께 내고 놓아도 자리가 겹치지 않고 새지 않는다.
struct Producer {
    WorkerScheduler* scheduler = nullptr;
    Allocator* memory = nullptr;
    uint32* ran = nullptr;
    uint32 wrong = 0;

    static void Main(void* raw) noexcept {
        Producer& self = *static_cast<Producer*>(raw);
        for (uint32 round = 0; round < 2'000; ++round) {
            uint32 value = 0;
            auto body = Body::TryCreate(*self.memory, [&self, &value](WorkerTaskContext&) noexcept {
                value = 1;
                platform::AtomicFetchAdd(self.ran, 1u);
            });
            if (!body) {
                ++self.wrong;
                continue;
            }
            auto handle = self.scheduler->Submit(Move(body.Value()));
            if (!handle) {
                ++self.wrong;
                continue;
            }
            auto waited = handle.Value().Wait();
            self.wrong += waited && value == 1 ? 0 : 1;
        }
    }
};

TEST(WorkerSchedulerKeptRecords_ProducersShareTheKeptRecords) {
    constexpr uint32 Producers = 6;
    SystemAllocator system;
    {
        WorkerScheduler scheduler(system);
        REQUIRE(scheduler.Start(ConfigOf(3))); // 모자라서 할당하는 때와 쓰는 때가 섞인다
        uint32 ran = 0;
        Producer producers[Producers];
        platform::Thread threads[Producers];
        for (uint32 at = 0; at < Producers; ++at) {
            producers[at] = {&scheduler, &system, &ran, 0};
            REQUIRE(threads[at].Start(&Producer::Main, &producers[at]) ==
                    platform::ThreadStatus::Success);
        }
        uint32 wrong = 0;
        for (uint32 at = 0; at < Producers; ++at) {
            CHECK(threads[at].Join() == platform::ThreadStatus::Success);
            wrong += producers[at].wrong;
        }
        CHECK((wrong == 0 && ran == Producers * 2'000));
        REQUIRE(scheduler.Shutdown());
        CHECK(system.Stats().liveAllocations == 1);
    }
    CHECK(system.Stats().liveAllocations == 0);
}

} // namespace
} // namespace worker_scheduler_kept_record_tests_file
