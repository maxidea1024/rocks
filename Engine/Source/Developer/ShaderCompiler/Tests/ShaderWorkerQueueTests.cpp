#include "ShaderSourceTestSupport.h"

#include <Platform/Sync.h>
#include <Platform/Thread.h>
#include <ShaderCompiler/ShaderWorkerChannel.h>
#include <ShaderCompiler/ShaderWorkerCompletions.h>
#include <ShaderCompiler/ShaderWorkerQueue.h>
#include <TestSupport/Test.h>

// 워커 채널의 공유 큐 시험이다(Docs/Design/ShaderSystem 16.7절 SSD108). 워커를 띄우지 않고 자리가
// 묶음을 받는 순서와 멈춤만 본다. 자리를 시험 스레드가 직접 돌리므로 실행 시간에 기대지 않는다.
namespace rocks::shader_worker_queue_test {

using namespace rocks::shader;
using namespace rocks::shader_source_test;

namespace {

constexpr usize MaxTestBatches = 6;

// 결과 칸을 단 묶음 여럿이다.
struct Batches {
    Batches() noexcept {
        for (usize index = 0; index < MaxTestBatches; ++index) {
            tickets[index].out = &results[index];
            pointers[index] = &tickets[index];
        }
    }

    Span<ShaderWorkerTicket* const> Range(usize first, usize count) const noexcept {
        return Span<ShaderWorkerTicket* const>(pointers + first, count);
    }

    bool IsDone(usize index) noexcept {
        return tickets[index].done.Wait(0) == platform::WaitResult::Signaled;
    }

    ShaderWorkerBatchResult results[MaxTestBatches] = {
        ShaderWorkerBatchResult(TestAllocator()), ShaderWorkerBatchResult(TestAllocator()),
        ShaderWorkerBatchResult(TestAllocator()), ShaderWorkerBatchResult(TestAllocator()),
        ShaderWorkerBatchResult(TestAllocator()), ShaderWorkerBatchResult(TestAllocator())};
    ShaderWorkerTicket tickets[MaxTestBatches];
    ShaderWorkerTicket* pointers[MaxTestBatches] = {};
};

// 다른 스레드에서 Next를 한 번 부른다.
struct NextCall {
    static void Entry(void* context) noexcept {
        auto& self = *static_cast<NextCall*>(context);
        self.received = self.queue->Next(self.seat, self.finished);
    }

    ShaderWorkerQueue* queue = nullptr;
    uint32 seat = 0;
    ShaderWorkerTicket* finished = nullptr;
    ShaderWorkerTicket* received = nullptr;
};

} // namespace

TEST(ShaderWorkerQueue_FreeSeatsTakeTheRemainingBatches) {
    ShaderWorkerQueue queue(TestAllocator());
    for (uint32 seat = 0; seat < 3; ++seat) {
        auto joined = queue.Join();
        REQUIRE(joined);
        CHECK(joined.Value() == seat);
    }

    Batches batches;
    queue.Post(batches.Range(0, 6));
    // 빈 자리는 번호 순서로 하나씩 받는다. 자리가 묶음을 찾는 순서와는 무관하다.
    CHECK(queue.Next(2, nullptr) == &batches.tickets[2]);
    CHECK(queue.Next(0, nullptr) == &batches.tickets[0]);
    CHECK(queue.Next(1, nullptr) == &batches.tickets[1]);
    // 자리 0과 2가 오래 도는 동안 자리 1이 남은 묶음을 들어온 순서로 모두 가져간다.
    CHECK(queue.Next(1, &batches.tickets[1]) == &batches.tickets[3]);
    CHECK(batches.IsDone(1) && !batches.IsDone(3));
    CHECK(queue.Next(1, &batches.tickets[3]) == &batches.tickets[4]);
    CHECK(queue.Next(1, &batches.tickets[4]) == &batches.tickets[5]);
    CHECK(batches.IsDone(3) && batches.IsDone(4) && !batches.IsDone(5));
    CHECK(!batches.IsDone(0) && !batches.IsDone(2));
}

TEST(ShaderWorkerQueue_GivesNewBatchesToTheLowestFreeSeat) {
    ShaderWorkerQueue queue(TestAllocator());
    for (uint32 seat = 0; seat < 3; ++seat) {
        REQUIRE(queue.Join());
    }

    Batches batches;
    queue.Post(batches.Range(0, 1));
    CHECK(queue.Next(0, nullptr) == &batches.tickets[0]);
    // 자리 0이 바쁘면 다음 번호가 받는다.
    queue.Post(batches.Range(1, 1));
    CHECK(queue.Next(1, nullptr) == &batches.tickets[1]);
    // 끝을 기다린 쪽이 바로 넣은 묶음은 방금 빈 자리 0이 다시 받는다(done은 자리가 빈 뒤에 켜진다).
    NextCall call;
    call.queue = &queue;
    call.finished = &batches.tickets[0];
    platform::Thread thread;
    REQUIRE(thread.Start(&NextCall::Entry, &call, platform::ThreadOptions{}) ==
            platform::ThreadStatus::Success);
    CHECK(batches.tickets[0].done.Wait() == platform::WaitResult::Signaled);
    queue.Post(batches.Range(2, 1));
    (void)thread.Join();
    CHECK(call.received == &batches.tickets[2]);
}

TEST(ShaderWorkerQueue_StoppedSeatsLeaveTheRestToLiveSeats) {
    ShaderWorkerQueue queue(TestAllocator());
    REQUIRE(queue.Join());
    REQUIRE(queue.Join());
    Batches batches;
    queue.Post(batches.Range(0, 5));
    CHECK(queue.Next(0, nullptr) == &batches.tickets[0]);
    // 바로 받은 묶음은 멈춘 뒤에도 끝낸다. 기다리던 묶음은 살아 있는 자리에 맡기고 떠난다.
    queue.Stop(1);
    CHECK(queue.Next(1, nullptr) == &batches.tickets[1]);
    CHECK(queue.Next(1, &batches.tickets[1]) == nullptr);
    CHECK(batches.IsDone(1));
    CHECK(queue.Next(0, &batches.tickets[0]) == &batches.tickets[2]);
    // 마지막 자리는 멈추기 전에 남은 묶음을 모두 끝낸다.
    queue.Stop(0);
    CHECK(queue.Next(0, &batches.tickets[2]) == &batches.tickets[3]);
    CHECK(queue.Next(0, &batches.tickets[3]) == &batches.tickets[4]);
    CHECK(queue.Next(0, &batches.tickets[4]) == nullptr);
    CHECK(batches.IsDone(4));
    // 살아 있는 자리가 없으면 넣은 묶음은 바로 끝난다.
    queue.Post(batches.Range(5, 1));
    CHECK(batches.IsDone(5) && batches.results[5].outcome == ShaderWorkerBatchOutcome::ShutDown);
}

TEST(ShaderWorkerQueue_StopWakesAWaitingSeat) {
    ShaderWorkerQueue queue(TestAllocator());
    REQUIRE(queue.Join());
    Batches batches;
    queue.Post(batches.Range(0, 1));
    CHECK(queue.Next(0, nullptr) == &batches.tickets[0]);
    NextCall call;
    call.queue = &queue;
    call.finished = &batches.tickets[0];
    call.received = &batches.tickets[0];
    platform::Thread thread;
    REQUIRE(thread.Start(&NextCall::Entry, &call, platform::ThreadOptions{}) ==
            platform::ThreadStatus::Success);
    // done이 켜졌으면 자리 0은 이미 빈 자리로 기다린다.
    CHECK(batches.tickets[0].done.Wait() == platform::WaitResult::Signaled);
    queue.Stop(0);
    (void)thread.Join();
    CHECK(call.received == nullptr);
}

// 끝난 묶음은 넣은 순서가 아니라 끝난 순서로 받는다(16.7절 SSD110). 앞에 넣은 묶음이 아직 돌아도 뒤
// 묶음을 받고, 받은 묶음은 done이 켜져 있다.
TEST(ShaderWorkerCompletions_GivesBatchesInTheOrderTheyFinish) {
    ShaderWorkerQueue queue(TestAllocator());
    REQUIRE(queue.Join());
    REQUIRE(queue.Join());
    Batches batches;
    ShaderWorkerCompletions completions;
    constexpr usize Posted = 4;
    for (usize index = 0; index < Posted; ++index) {
        batches.tickets[index].completions = &completions;
    }

    queue.Post(batches.Range(0, Posted));
    CHECK(queue.Next(0, nullptr) == &batches.tickets[0]);
    CHECK(queue.Next(1, nullptr) == &batches.tickets[1]);
    // 자리 0이 첫 묶음을 붙든 동안 자리 1이 셋을 차례로 받는다.
    CHECK(queue.Next(1, &batches.tickets[1]) == &batches.tickets[2]);
    CHECK(queue.Next(1, &batches.tickets[2]) == &batches.tickets[3]);
    ShaderWorkerTicket* const taken = completions.Take();
    REQUIRE(taken == &batches.tickets[1]);
    REQUIRE(taken->next == &batches.tickets[2]);
    CHECK(taken->next->next == nullptr);
    CHECK(batches.IsDone(1) && batches.IsDone(2) && !batches.IsDone(0) && !batches.IsDone(3));
    // 한 번 받은 묶음은 다시 주지 않는다.
    queue.Stop(0);
    queue.Stop(1);
    CHECK(queue.Next(0, &batches.tickets[0]) == nullptr);
    CHECK(queue.Next(1, &batches.tickets[3]) == nullptr);
    ShaderWorkerTicket* const rest = completions.Take();
    REQUIRE(rest == &batches.tickets[0]);
    CHECK(rest->next == &batches.tickets[3] && batches.tickets[3].next == nullptr);
}

// 살아 있는 자리가 없어 바로 끝난 묶음도 목록에 들어간다(받는 쪽이 영원히 기다리지 않는다).
TEST(ShaderWorkerCompletions_IncludesBatchesOfAClosedQueue) {
    ShaderWorkerQueue queue(TestAllocator());
    Batches batches;
    ShaderWorkerCompletions completions;
    constexpr usize Posted = 2;
    for (usize index = 0; index < Posted; ++index) {
        batches.tickets[index].completions = &completions;
    }

    queue.Post(batches.Range(0, Posted));
    ShaderWorkerTicket* const taken = completions.Take();
    REQUIRE(taken == &batches.tickets[0]);
    CHECK(taken->next == &batches.tickets[1] && batches.tickets[1].next == nullptr);
    CHECK(batches.IsDone(0) && batches.IsDone(1) &&
          batches.results[1].outcome == ShaderWorkerBatchOutcome::ShutDown);
}

// 기다리던 쪽은 다른 스레드가 묶음을 끝낼 때 깨어난다.
TEST(ShaderWorkerCompletions_WakesTheWaitingTaker) {
    ShaderWorkerQueue queue(TestAllocator());
    REQUIRE(queue.Join());
    Batches batches;
    ShaderWorkerCompletions completions;
    batches.tickets[0].completions = &completions;
    queue.Post(batches.Range(0, 1));
    CHECK(queue.Next(0, nullptr) == &batches.tickets[0]);
    NextCall call;
    call.queue = &queue;
    call.finished = &batches.tickets[0];
    call.received = &batches.tickets[0];
    platform::Thread thread;
    REQUIRE(thread.Start(&NextCall::Entry, &call, platform::ThreadOptions{}) ==
            platform::ThreadStatus::Success);
    ShaderWorkerTicket* const taken = completions.Take();
    ShaderWorkerChannel::Wait(batches.tickets[0]);
    queue.Stop(0);
    (void)thread.Join();
    CHECK(taken == &batches.tickets[0] && call.received == nullptr);
}

} // namespace rocks::shader_worker_queue_test
