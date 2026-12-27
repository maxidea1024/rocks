#include <Base/Compiler.h>
#include <Base/NumericLimits.h>
#include <Platform/Clock.h>
#include <Platform/Fatal.h>
#include <Platform/Sync.h>
#include <Platform/Thread.h>
#include <Platform/ThreadStack.h>
#include <TestSupport/Test.h>

// 스레드가 서 있는 호출 위치 시험이다(Docs/Design/PlatformLayer "스레드의 호출 위치").
using namespace rocks;
namespace thread_stack_tests_file {

using namespace rocks::platform;

struct Waiter {
    ManualResetEvent started;
    ManualResetEvent release;
    uint64 id = 0;
};

void WaitForRelease(void* raw) noexcept {
    auto& waiter = *static_cast<Waiter*>(raw);
    waiter.id = CurrentThreadId();
    waiter.started.Signal();
    (void)waiter.release.Wait();
}

void StopWaiter(Thread& thread, Waiter& waiter) noexcept {
    waiter.release.Signal();
    if (thread.Join() != ThreadStatus::Success) {
        Fatal("Thread stack fixture failed to terminate");
    }
}

TEST(ThreadStack_ShowsWhereAWaitingThreadStands) {
    Waiter waiter;
    Thread thread;
    REQUIRE(thread.Start(WaitForRelease, &waiter) == ThreadStatus::Success);
    (void)waiter.started.Wait();
    ThreadStackFrame frames[MaxThreadStackFrames];
    const usize count = CaptureThreadStack(waiter.id, frames, MaxThreadStackFrames);
    ThreadStackFrame one[2];
    const usize limited = CaptureThreadStack(waiter.id, one, 1);
    StopWaiter(thread, waiter);
    if (ROCKS_PLATFORM_WINDOWS) {
        // 기다리는 함수, 스레드의 진입 함수, OS의 시작 함수가 있어야 한다.
        CHECK(count >= 3);
        CHECK(limited == 1);
        CHECK(one[1].module[0] == '\0' && one[1].offset == 0);
        for (usize index = 0; index < count; ++index) {
            CHECK(frames[index].module[0] != '\0');
            CHECK(frames[index].offset != 0);
        }
    } else {
        CHECK(count == 0);
        CHECK(limited == 0);
    }
}

TEST(ThreadStack_WorksOnTheCallingThread) {
    ThreadStackFrame frames[8];
    const usize count = CaptureThreadStack(CurrentThreadId(), frames, 8);
    if (ROCKS_PLATFORM_WINDOWS) {
        CHECK(count >= 2);
        CHECK(frames[0].module[0] != '\0');
    } else {
        CHECK(count == 0);
    }
}

TEST(ThreadStack_RefusesWhatItCannotRead) {
    ThreadStackFrame frames[4];
    CHECK(CaptureThreadStack(0, frames, 4) == 0);
    CHECK(CaptureThreadStack(NumericLimits<uint64>::Max(), frames, 4) == 0);
    CHECK(CaptureThreadStack(CurrentThreadId(), nullptr, 4) == 0);
    CHECK(CaptureThreadStack(CurrentThreadId(), frames, 0) == 0);
}

} // namespace thread_stack_tests_file
