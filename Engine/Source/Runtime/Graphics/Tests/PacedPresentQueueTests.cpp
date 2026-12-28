#include <Graphics/PacedPresentQueue.h>
#include <Platform/Fatal.h>
#include <Platform/Thread.h>
#include <TestSupport/Test.h>

using namespace rocks;
namespace paced_present_queue_tests_file {

using namespace rocks::graphics;

namespace {

void JoinQueueThread(platform::Thread& thread) noexcept {
    if (thread.Join() != platform::ThreadStatus::Success) {
        platform::Fatal("PacedPresentQueue test thread failed to join");
    }
}

// 쌍을 빌려 바로 넘긴다. inputTime은 순서를 알아보는 표시로 쓴다.
bool AcquireAndSubmit(PacedPresentQueue& queue, uint64 inputTime) noexcept {
    auto pair = queue.Acquire(0);
    if (!pair) {
        return false;
    }

    PacedPresentQueue::Submission submission;
    submission.pair = pair.Value();
    submission.hasGenerated = true;
    submission.inputTime = inputTime;
    return static_cast<bool>(queue.Submit(submission));
}

// 다른 스레드의 무한 Acquire다. 시작을 알린 뒤 기다린다.
struct BlockedAcquire {
    PacedPresentQueue* queue = nullptr;
    platform::ManualResetEvent started;
    ErrorCode error = ErrorCode::None;
    uint32 pair = PacedPresentQueue::PairCount;

    static void Run(void* raw) noexcept {
        auto* self = static_cast<BlockedAcquire*>(raw);
        self->started.Signal();
        auto acquired = self->queue->Acquire();
        if (acquired) {
            self->pair = acquired.Value();
        } else {
            self->error = acquired.Error();
        }
    }
};

// 표시 스레드다. 프레임마다 gate가 열려야 돌려준다. 받은 차례를 남긴다.
struct GatedPresenter {
    PacedPresentQueue* queue = nullptr;
    platform::Semaphore gate{0, 8};
    platform::Semaphore taken{0, 8};
    uint64 inputTimes[8] = {};
    uint32 count = 0;

    static void Run(void* raw) noexcept {
        auto* self = static_cast<GatedPresenter*>(raw);
        PacedPresentQueue::Submission next;
        while (self->queue->Take(next)) {
            if (self->count < 8) {
                self->inputTimes[self->count++] = next.inputTime;
            }

            (void)self->taken.Release();
            (void)self->gate.Wait();
            self->queue->Complete();
        }
    }
};

} // namespace

TEST(PacedPresentQueue_LendsTwoPairsThenRunsOut) {
    PacedPresentQueue queue;
    REQUIRE(AcquireAndSubmit(queue, 1));
    REQUIRE(AcquireAndSubmit(queue, 2));
    auto third = queue.Acquire(0);
    CHECK(!third && third.Error() == ErrorCode::NotReady);

    PacedPresentQueue::Submission first;
    REQUIRE(queue.Take(first));
    CHECK(first.inputTime == 1 && first.hasGenerated);
    // 표시 중인 쌍도 아직 빌려주지 않는다.
    CHECK(!queue.Acquire(0));
    queue.Complete();
    auto returned = queue.Acquire(0);
    CHECK(returned && returned.Value() == first.pair);

    PacedPresentQueue::Submission second;
    REQUIRE(queue.Take(second));
    CHECK(second.inputTime == 2 && second.pair != first.pair);
    queue.Complete();
}

TEST(PacedPresentQueue_AlternatesPairs) {
    PacedPresentQueue queue;
    uint32 previous = PacedPresentQueue::PairCount;
    for (uint32 frame = 0; frame < 4; ++frame) {
        REQUIRE(AcquireAndSubmit(queue, frame + 1));
        PacedPresentQueue::Submission next;
        REQUIRE(queue.Take(next));
        queue.Complete();
        // 둘 다 비어 있어도 같은 쌍을 잇달아 빌려주지 않는다.
        CHECK(next.pair != previous);
        previous = next.pair;
    }
}

TEST(PacedPresentQueue_LendsOnePairAtATime) {
    PacedPresentQueue queue;
    uint32 index = PacedPresentQueue::PairCount;
    CHECK(!queue.IsAcquired(index));
    auto pair = queue.Acquire(0);
    REQUIRE(pair);
    CHECK(queue.IsAcquired(index) && index == pair.Value());
    auto again = queue.Acquire(0);
    CHECK(!again && again.Error() == ErrorCode::Busy);
    CHECK(queue.Release());
    CHECK(!queue.IsAcquired(index));
    CHECK(queue.Acquire(0));
}

TEST(PacedPresentQueue_RejectsPairsThatWereNotAcquired) {
    PacedPresentQueue queue;
    auto released = queue.Release();
    CHECK(!released && released.Error() == ErrorCode::InvalidArgument);

    PacedPresentQueue::Submission submission;
    auto submitted = queue.Submit(submission);
    CHECK(!submitted && submitted.Error() == ErrorCode::InvalidArgument);

    auto pair = queue.Acquire(0);
    REQUIRE(pair);
    submission.pair = 1 - pair.Value();
    CHECK(!queue.Submit(submission));
    submission.pair = PacedPresentQueue::PairCount;
    CHECK(!queue.Submit(submission));
    // 틀린 요청은 빌린 쌍을 건드리지 않는다.
    submission.pair = pair.Value();
    CHECK(queue.Submit(submission));
    CHECK(!queue.Submit(submission));
}

TEST(PacedPresentQueue_ReturnedPairWakesTheDrawingThread) {
    PacedPresentQueue queue;
    REQUIRE(AcquireAndSubmit(queue, 1));
    REQUIRE(AcquireAndSubmit(queue, 2));
    PacedPresentQueue::Submission first;
    REQUIRE(queue.Take(first));

    BlockedAcquire waiter;
    waiter.queue = &queue;
    platform::Thread thread;
    REQUIRE(thread.Start(&BlockedAcquire::Run, &waiter) == platform::ThreadStatus::Success);
    REQUIRE(waiter.started.Wait() == platform::WaitResult::Signaled);
    queue.Complete();
    JoinQueueThread(thread);
    CHECK(waiter.error == ErrorCode::None);
    CHECK(waiter.pair == first.pair);
}

TEST(PacedPresentQueue_StopWakesTheDrawingThread) {
    PacedPresentQueue queue;
    REQUIRE(AcquireAndSubmit(queue, 1));
    REQUIRE(AcquireAndSubmit(queue, 2));
    BlockedAcquire waiter;
    waiter.queue = &queue;
    platform::Thread thread;
    REQUIRE(thread.Start(&BlockedAcquire::Run, &waiter) == platform::ThreadStatus::Success);
    REQUIRE(waiter.started.Wait() == platform::WaitResult::Signaled);
    queue.Stop();
    JoinQueueThread(thread);
    CHECK(waiter.error == ErrorCode::ShuttingDown);
}

TEST(PacedPresentQueue_StopStillShowsWhatWasSubmitted) {
    PacedPresentQueue queue;
    REQUIRE(AcquireAndSubmit(queue, 1));
    REQUIRE(AcquireAndSubmit(queue, 2));
    queue.Stop();
    queue.Stop();
    PacedPresentQueue::Submission next;
    CHECK(queue.Take(next) && next.inputTime == 1);
    queue.Complete();
    CHECK(queue.Take(next) && next.inputTime == 2);
    queue.Complete();
    CHECK(!queue.Take(next));
    auto acquired = queue.Acquire(0);
    CHECK(!acquired && acquired.Error() == ErrorCode::ShuttingDown);
}

TEST(PacedPresentQueue_ReportsTheFirstErrorOnce) {
    PacedPresentQueue queue;
    REQUIRE(AcquireAndSubmit(queue, 1));
    PacedPresentQueue::Submission next;
    REQUIRE(queue.Take(next));
    queue.Fail(ErrorCode::OutOfMemory);
    queue.Fail(ErrorCode::NotReady);
    queue.Complete();
    auto failed = queue.Acquire(0);
    CHECK(!failed && failed.Error() == ErrorCode::OutOfMemory);
    // 실패한 쌍도 돌아왔으므로 이어서 두 장을 넘길 수 있다.
    CHECK(AcquireAndSubmit(queue, 2));
    CHECK(AcquireAndSubmit(queue, 3));
}

TEST(PacedPresentQueue_TakesTheErrorBeforeARebuild) {
    PacedPresentQueue queue;
    CHECK(queue.TakeError() == ErrorCode::None);
    queue.Fail(ErrorCode::OutOfMemory);
    CHECK(queue.TakeError() == ErrorCode::OutOfMemory);
    CHECK(queue.Acquire(0));
    queue.Fail(ErrorCode::Destroyed);
    CHECK(queue.TakeError() == ErrorCode::Destroyed);
    CHECK(queue.TakeError() == ErrorCode::Destroyed);
}

TEST(PacedPresentQueue_KeepsReportingALostDevice) {
    PacedPresentQueue queue;
    queue.Fail(ErrorCode::OutOfMemory);
    queue.Fail(ErrorCode::Destroyed);
    for (uint32 index = 0; index < 2; ++index) {
        auto failed = queue.Acquire(0);
        CHECK(!failed && failed.Error() == ErrorCode::Destroyed);
    }
}

TEST(PacedPresentQueue_WaitIdleReturnsAfterEveryPairIsShown) {
    PacedPresentQueue queue;
    GatedPresenter presenter;
    presenter.queue = &queue;
    platform::Thread thread;
    REQUIRE(thread.Start(&GatedPresenter::Run, &presenter) == platform::ThreadStatus::Success);
    REQUIRE(AcquireAndSubmit(queue, 1));
    REQUIRE(AcquireAndSubmit(queue, 2));
    // 첫 프레임을 받은 채 멈춰 있다.
    CHECK(presenter.taken.Wait() == platform::WaitResult::Signaled);
    CHECK(!queue.Acquire(0));
    CHECK(presenter.gate.Release(2));
    queue.WaitIdle();
    // 표시 스레드는 쌍을 돌려주기 전에 기록하고, 돌려줄 때의 잠금이 그 기록을 보이게 한다.
    CHECK(presenter.count == 2);
    CHECK(presenter.inputTimes[0] == 1 && presenter.inputTimes[1] == 2);
    // 빌린 쌍은 기다리지 않는다.
    CHECK(queue.Acquire(0));
    queue.WaitIdle();
    queue.Stop();
    JoinQueueThread(thread);
}

} // namespace paced_present_queue_tests_file
