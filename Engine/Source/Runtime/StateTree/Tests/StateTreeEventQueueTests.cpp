#include "StateTreeTestSupport.h"

#include <StateTree/Execution/StateTreeEventQueue.h>
#include <StateTree/StateTreeEvent.generated.h>
#include <StateTree/StateTreeEvent.h>

// StateTree event 대기열 시험이다(Docs/Design/StateTree 9.5·9.9절, SR3a): 보낸 순서, 상한, 거부,
// 순회 중 보내기와 빼기, 할당 실패.
namespace rocks::test {

namespace state_tree_event_queue_tests_file {

namespace {

constexpr uint64 TagHigh = 0x5352336100000000ull;

// 태그 하위 값이 number인 event다.
StateTreeSharedEvent MakeEvent(Allocator& allocator, uint64 number) noexcept {
    StateTreeEvent event;
    event.tag.id = Guid{TagHigh, number};
    auto made = SharedPtr<StateTreeEvent>::TryMake(allocator, Move(event));
    return made ? StateTreeSharedEvent(Move(made.Value())) : StateTreeSharedEvent();
}

// 대기열에 남은 태그 번호가 순서대로 expected인지다.
template <class... Numbers>
bool Holds(const StateTreeEventQueue& queue, Numbers... expected) noexcept {
    const uint64 numbers[] = {static_cast<uint64>(expected)..., 0};
    uint64 sequence = 0;
    usize count = 0;
    while (const StateTreeSharedEvent* event = queue.Next(sequence, queue.LastSequence())) {
        if (count == sizeof...(expected) || (*event)->tag.id.low != numbers[count]) {
            return false;
        }

        ++count;
    }

    return count == sizeof...(expected) && queue.Size() == count &&
           queue.HasEvents() == (count != 0);
}

} // namespace

TEST(StateTreeEventQueue_Order) {
    SystemAllocator allocator;
    StateTreeEventQueue queue(allocator);
    CHECK(Holds(queue));
    CHECK(queue.LastSequence() == 0);

    const StateTreeSharedEvent first = MakeEvent(allocator, 1);
    const StateTreeSharedEvent second = MakeEvent(allocator, 2);
    REQUIRE(queue.Push(first));
    REQUIRE(queue.Push(second));
    REQUIRE(queue.Push(MakeEvent(allocator, 3)));
    REQUIRE(queue.Push(MakeEvent(allocator, 4)));
    CHECK(Holds(queue, 1, 2, 3, 4));

    // 하나를 빼도 남은 순서가 그대로다(UE는 마지막 것이 그 자리로 온다 — SRD62).
    CHECK(queue.Consume(first));
    CHECK(Holds(queue, 2, 3, 4));
    CHECK(!queue.Consume(first));
    CHECK(!queue.Consume(StateTreeSharedEvent()));
    CHECK(queue.Consume(second));
    CHECK(Holds(queue, 3, 4));
    CHECK(queue.LastSequence() == 4);

    // 내용이 같아도 다른 event는 빼지 않는다.
    CHECK(!queue.Consume(MakeEvent(allocator, 3)));

    // 비워도 순번은 이어 간다.
    queue.Clear();
    CHECK(Holds(queue));
    CHECK(queue.LastSequence() == 4);
    REQUIRE(queue.Push(first));
    CHECK(queue.LastSequence() == 5);
    CHECK(Holds(queue, 1));
}

TEST(StateTreeEventQueue_Limits) {
    SystemAllocator allocator;
    StateTreeEventQueue queue(allocator);
    const auto empty = queue.Push(StateTreeSharedEvent());
    REQUIRE(!empty);
    CHECK(empty.Error() == ErrorCode::InvalidArgument);
    CHECK(Holds(queue));

    for (uint64 number = 1; number <= StateTreeMaxQueuedEvents; ++number) {
        REQUIRE(queue.Push(MakeEvent(allocator, number)));
    }

    const auto full = queue.Push(MakeEvent(allocator, StateTreeMaxQueuedEvents + 1));
    REQUIRE(!full);
    CHECK(full.Error() == ErrorCode::CapacityExceeded);
    CHECK(queue.Size() == StateTreeMaxQueuedEvents);
    CHECK(queue.LastSequence() == StateTreeMaxQueuedEvents);

    // 하나를 빼면 다시 들어간다.
    uint64 sequence = 0;
    const StateTreeSharedEvent* const oldest = queue.Next(sequence, queue.LastSequence());
    REQUIRE(oldest != nullptr);
    CHECK(queue.Consume(*oldest));
    CHECK(queue.Push(MakeEvent(allocator, StateTreeMaxQueuedEvents + 1)));
    CHECK(queue.Size() == StateTreeMaxQueuedEvents);
}

// 남기기 범위에서 넣은 것만 판정 끝을 한 번 넘긴다. 순서는 그대로다.
TEST(StateTreeEventQueue_Hold) {
    SystemAllocator allocator;
    StateTreeEventQueue queue(allocator);
    REQUIRE(queue.Push(MakeEvent(allocator, 1)));
    queue.BeginHold();
    REQUIRE(queue.Push(MakeEvent(allocator, 2)));
    queue.BeginHold();
    REQUIRE(queue.Push(MakeEvent(allocator, 3)));
    queue.EndHold();
    // 바깥 범위가 아직 있다.
    REQUIRE(queue.Push(MakeEvent(allocator, 4)));
    queue.EndHold();
    REQUIRE(queue.Push(MakeEvent(allocator, 5)));
    CHECK(Holds(queue, 1, 2, 3, 4, 5));
    queue.FinishProcessing();
    CHECK(Holds(queue, 2, 3, 4));
    REQUIRE(queue.Push(MakeEvent(allocator, 6)));
    queue.FinishProcessing();
    CHECK(Holds(queue));
    CHECK(queue.LastSequence() == 6);
}

// 남긴 event도 상한에 든다.
TEST(StateTreeEventQueue_HoldCountsTowardLimit) {
    SystemAllocator allocator;
    StateTreeEventQueue queue(allocator);
    queue.BeginHold();
    for (uint32 number = 1; number <= StateTreeMaxQueuedEvents; ++number) {
        REQUIRE(queue.Push(MakeEvent(allocator, number)));
    }

    queue.EndHold();
    queue.FinishProcessing();
    CHECK(queue.Size() == StateTreeMaxQueuedEvents);
    CHECK(!queue.Push(MakeEvent(allocator, 0)));
    queue.FinishProcessing();
    CHECK(queue.Push(MakeEvent(allocator, 0)));
    CHECK(Holds(queue, 0));
}

// 순회는 시작할 때의 마지막 순번까지만 본다. 도는 동안 뺀 것은 건너뛰고 넣은 것은 보지 않는다.
TEST(StateTreeEventQueue_ChangeWhileVisiting) {
    SystemAllocator allocator;
    StateTreeEventQueue queue(allocator);
    const StateTreeSharedEvent third = MakeEvent(allocator, 3);
    REQUIRE(queue.Push(MakeEvent(allocator, 1)));
    REQUIRE(queue.Push(MakeEvent(allocator, 2)));
    REQUIRE(queue.Push(third));
    REQUIRE(queue.Push(MakeEvent(allocator, 4)));
    uint64 sequence = 0;
    const uint64 last = queue.LastSequence();
    uint64 visited = 0;
    while (const StateTreeSharedEvent* event = queue.Next(sequence, last)) {
        const StateTreeSharedEvent current = *event;
        visited = visited * 10 + current->tag.id.low;
        // 보는 것마다 하나를 새로 넣어 배열을 옮기고, 1에서 지금 것을, 2에서 뒤의 3을 뺀다.
        REQUIRE(queue.Push(MakeEvent(allocator, 9)));
        if (current->tag.id.low == 1) {
            CHECK(queue.Consume(current));
        } else if (current->tag.id.low == 2) {
            CHECK(queue.Consume(third));
        }
    }

    CHECK(visited == 124);
    CHECK(Holds(queue, 2, 4, 9, 9, 9));

    // 도는 동안 비우면 끝난다.
    sequence = 0;
    REQUIRE(queue.Next(sequence, queue.LastSequence()) != nullptr);
    queue.Clear();
    CHECK(queue.Next(sequence, queue.LastSequence()) == nullptr);
}

TEST(StateTreeEventQueue_AllocationFailure) {
    SystemAllocator events;
    state_tree_test::TreeLiveAllocator allocator(events);
    {
        StateTreeEventQueue queue(allocator);
        allocator.FailFrom(1);
        const auto failed = queue.Push(MakeEvent(events, 1));
        REQUIRE(!failed);
        CHECK(failed.Error() == ErrorCode::OutOfMemory);
        CHECK(Holds(queue));
        CHECK(queue.LastSequence() == 0);

        allocator.FailFrom(0);
        CHECK(queue.Push(MakeEvent(events, 2)));
        CHECK(Holds(queue, 2));
    }

    CHECK(allocator.live == 0);
}

} // namespace state_tree_event_queue_tests_file

} // namespace rocks::test
