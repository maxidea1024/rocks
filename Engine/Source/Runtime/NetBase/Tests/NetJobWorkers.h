#pragma once

#include <Core/Assert.h>
#include <Core/Function.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Move.h>
#include <NetBase/NetJobRunner.h>
#include <Platform/Atomics.h>
#include <Platform/Sync.h>
#include <Task/WorkerScheduler.h>
#include <TestSupport/Test.h>

// NetJobRunner의 Parallel을 시험하는 도구다(Docs/Design/GameNetworking 7.42절).
namespace rocks::net::test {

inline constexpr uint32 NetJobWaitMs = 30'000;

// 시험이 갖는 worker들이다.
//
//   NetJobWorkers workers(4);
//   runner.SetWorkers(&workers.scheduler);
class NetJobWorkers {
public:
    explicit NetJobWorkers(uint32 count) noexcept : scheduler(allocator) {
        WorkerSchedulerConfig config;
        config.workerCount = count;
        REQUIRE(scheduler.Start(config));
    }

    ~NetJobWorkers() noexcept {
        CHECK(scheduler.Shutdown());
    }

    NetJobWorkers(const NetJobWorkers&) = delete;
    NetJobWorkers& operator=(const NetJobWorkers&) = delete;

    SystemAllocator allocator;
    WorkerScheduler scheduler;
};

// 살아 있는 동안 scheduler의 worker를 모두 잡고 있다.
class NetBusyWorkers {
public:
    explicit NetBusyWorkers(WorkerScheduler& scheduler) noexcept
        : count_(scheduler.Stats().workerCount) {
        for (uint32 at = 0; at < count_; ++at) {
            auto body = Function<void(WorkerTaskContext&)>::TryCreate(
                allocator_, [this](WorkerTaskContext&) noexcept {
                    if (platform::AtomicFetchAdd(&held_, 1u) + 1 == count_) {
                        ready_.Signal();
                    }

                    (void)release_.Wait(platform::InfiniteTimeout);
                });
            REQUIRE(body);
            auto handle = scheduler.Submit(Move(body.Value()));
            REQUIRE(handle);
            handles_[at] = Move(handle.Value());
        }

        REQUIRE((ready_.Wait(NetJobWaitMs) == platform::WaitResult::Signaled));
    }

    ~NetBusyWorkers() noexcept {
        release_.Signal();
        for (uint32 at = 0; at < count_; ++at) {
            CHECK(handles_[at].Wait(platform::InfiniteTimeout));
        }
    }

    NetBusyWorkers(const NetBusyWorkers&) = delete;
    NetBusyWorkers& operator=(const NetBusyWorkers&) = delete;

private:
    SystemAllocator allocator_;
    platform::ManualResetEvent ready_;
    platform::ManualResetEvent release_;
    WorkerTaskHandle handles_[NetJobRunner::MaxWorkers];
    uint32 count_;
    uint32 held_ = 0;
};

// count개의 스레드가 모두 들어올 때까지 저마다 기다린다. 정말 함께 도는지를 운에 맡기지 않고 본다.
class NetJobMeeting {
public:
    explicit NetJobMeeting(uint32 count) noexcept : count_(count) {
    }

    // 다 모였으면 참이다. 모이지 않으면 NetJobWaitMs 뒤에 거짓이다.
    bool Join() noexcept {
        if (platform::AtomicFetchAdd(&joined_, 1u) + 1 >= count_) {
            everyone_.Signal();
        }

        return everyone_.Wait(NetJobWaitMs) == platform::WaitResult::Signaled;
    }

private:
    platform::ManualResetEvent everyone_;
    uint32 count_;
    uint32 joined_ = 0;
};

} // namespace rocks::net::test
