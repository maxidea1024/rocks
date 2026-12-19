#include <AnimationRuntime/ClipEventStateTracker.h>
#include <Core/Memory/SystemAllocator.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

#include <Base/InitializerList.h>

// AR5c 시험이다(Docs/Design/AnimationRuntime 8.5절): 구간 이벤트 상태.
namespace rocks::test {
namespace clip_event_state_tracker_tests_file {

// 이벤트 번호: 일반 하나, 구간 셋.
constexpr uint32 Plain = 0;
constexpr uint32 StateA = 1;
constexpr uint32 StateB = 2;
constexpr uint32 StateC = 3;
// 할당 실패 시험에서 시도할 실패 위치 수의 상한이다.
constexpr uint64 MaxFailureAttempts = 64;

struct Expected {
    uint32 eventIndex = 0;
    uint64 instanceId = 0;
};

QueuedClipEvent MakeQueued(uint32 eventIndex, bool reachedEnd = false) noexcept {
    QueuedClipEvent event;
    event.source = &Plain;
    event.eventIndex = eventIndex;
    event.reachedEnd = reachedEnd;
    event.isState = eventIndex != Plain;
    return event;
}

bool Same(const Array<DispatchedClipEvent>& actual,
          std::initializer_list<Expected> expected) noexcept {
    if (actual.Size() != expected.size()) {
        return false;
    }

    usize index = 0;
    for (const Expected& entry : expected) {
        if (actual[index].event.eventIndex != entry.eventIndex ||
            actual[index].instanceId != entry.instanceId) {
            return false;
        }

        ++index;
    }

    return true;
}

struct TrackerFixture {
    TrackerFixture() noexcept : queue(allocator), tracker(allocator), out(allocator) {
    }

    bool Update(std::initializer_list<QueuedClipEvent> events) noexcept {
        queue.Clear();
        for (const QueuedClipEvent& event : events) {
            if (!queue.TryPushBack(event)) {
                return false;
            }
        }

        return tracker.Update(queue.View(), out).IsOk();
    }

    SystemAllocator allocator;
    Array<QueuedClipEvent> queue;
    ClipEventStateTracker tracker;
    ClipEventDispatch out;
};

// 시작 → 진행(같은 instanceId, 새 reachedEnd) → 끝 → 다시 시작(새 instanceId). 일반 이벤트는
// triggered(instanceId 0)만.
TEST(ClipEventStateTracker_Lifecycle) {
    TrackerFixture fixture;
    REQUIRE(fixture.Update({MakeQueued(Plain), MakeQueued(StateA)}));
    CHECK(Same(fixture.out.triggered, {{Plain, 0}}));
    CHECK(Same(fixture.out.began, {{StateA, 1}}));
    CHECK(Same(fixture.out.ended, {}));
    CHECK(Same(fixture.out.ticked, {{StateA, 1}}));

    REQUIRE(fixture.Update({MakeQueued(StateA, true)}));
    CHECK(Same(fixture.out.triggered, {}) && Same(fixture.out.began, {}) &&
          Same(fixture.out.ended, {}));
    CHECK(Same(fixture.out.ticked, {{StateA, 1}}) && fixture.out.ticked[0].event.reachedEnd);
    CHECK(fixture.tracker.Active().Size() == 1 && fixture.tracker.Active()[0].event.reachedEnd);

    REQUIRE(fixture.Update({}));
    CHECK(Same(fixture.out.ended, {{StateA, 1}}) && Same(fixture.out.ticked, {}));
    CHECK(fixture.tracker.Active().IsEmpty());

    REQUIRE(fixture.Update({MakeQueued(StateA)}));
    CHECK(Same(fixture.out.began, {{StateA, 2}}));

    // 다른 source의 같은 번호는 다른 구간 이벤트다.
    QueuedClipEvent other = MakeQueued(StateA);
    other.source = &StateA;
    REQUIRE(fixture.Update({MakeQueued(StateA), other}));
    CHECK(Same(fixture.out.began, {{StateA, 3}}) &&
          Same(fixture.out.ticked, {{StateA, 2}, {StateA, 3}}));
}

// 끝 순서는 UE RemoveAtSwap과 같다: [A, B, C]에서 A만 이어지면 남은 것은 [C, B]다.
TEST(ClipEventStateTracker_SwapOrder) {
    TrackerFixture fixture;
    REQUIRE(fixture.Update({MakeQueued(StateA), MakeQueued(StateB), MakeQueued(StateC)}));
    REQUIRE(fixture.Update({MakeQueued(StateA)}));
    CHECK(Same(fixture.out.ended, {{StateC, 3}, {StateB, 2}}));
    CHECK(Same(fixture.out.ticked, {{StateA, 1}}));

    // queue 순서가 바뀌면 ticked도 queue 순서다.
    REQUIRE(fixture.Update({MakeQueued(StateB), MakeQueued(StateA)}));
    CHECK(Same(fixture.out.began, {{StateB, 4}}) &&
          Same(fixture.out.ticked, {{StateB, 4}, {StateA, 1}}));
}

// EndAll은 활성 전부를 끝내고 다른 목록은 비운다. Reset은 끝을 내지 않고 비우며 instanceId는
// 이어진다.
TEST(ClipEventStateTracker_EndAllReset) {
    TrackerFixture fixture;
    REQUIRE(fixture.Update({MakeQueued(Plain), MakeQueued(StateA), MakeQueued(StateB)}));
    REQUIRE(fixture.tracker.EndAll(fixture.out));
    CHECK(Same(fixture.out.ended, {{StateA, 1}, {StateB, 2}}));
    CHECK(Same(fixture.out.triggered, {}) && Same(fixture.out.began, {}) &&
          Same(fixture.out.ticked, {}));
    CHECK(fixture.tracker.Active().IsEmpty());

    REQUIRE(fixture.Update({MakeQueued(StateA)}));
    fixture.tracker.Reset();
    CHECK(fixture.tracker.Active().IsEmpty());
    REQUIRE(fixture.Update({MakeQueued(StateA)}));
    CHECK(Same(fixture.out.began, {{StateA, 4}}) && Same(fixture.out.ended, {}));
}

// queue에 같은 구간 이벤트가 둘이면 시작도 둘이다(UE와 같다 — 보통은 QueueClipEvents가 막는다).
TEST(ClipEventStateTracker_DuplicateQueue) {
    TrackerFixture fixture;
    REQUIRE(fixture.Update({MakeQueued(StateA), MakeQueued(StateA)}));
    CHECK(Same(fixture.out.began, {{StateA, 1}, {StateA, 2}}));
    CHECK(Same(fixture.out.ticked, {{StateA, 1}, {StateA, 2}}));
    // 다음 프레임에 하나만 이어지면 먼저 찾은 것(1)이 이어지고 나머지(2)는 끝난다.
    REQUIRE(fixture.Update({MakeQueued(StateA)}));
    CHECK(Same(fixture.out.ticked, {{StateA, 1}}) && Same(fixture.out.ended, {{StateA, 2}}));
}

// EndAll 할당 실패면 활성 목록이 그대로다.
TEST(ClipEventStateTracker_EndAllFailure) {
    SystemAllocator system;
    NFailAllocator failing(system);
    Array<QueuedClipEvent> queue(system);
    ClipEventStateTracker tracker(system);
    ClipEventDispatch out(failing);
    REQUIRE(queue.TryPushBack(MakeQueued(StateA)) && queue.TryPushBack(MakeQueued(StateB)));
    REQUIRE(tracker.Update(queue.View(), out));
    ClipEventDispatch fresh(failing);
    failing.FailOnAttempt(1);
    CHECK(!tracker.EndAll(fresh));
    CHECK(tracker.Active().Size() == 2);
    failing.DisableFailure();
    REQUIRE(tracker.EndAll(fresh));
    CHECK(Same(fresh.ended, {{StateA, 1}, {StateB, 2}}) && tracker.Active().IsEmpty());
}

// 할당 실패면 활성 목록·instanceId가 그대로다(모든 실패 위치).
TEST(ClipEventStateTracker_AllocationFailure) {
    SystemAllocator system;
    usize failures = 0;
    for (uint64 attempt = 1; attempt <= MaxFailureAttempts; ++attempt) {
        NFailAllocator failing(system);
        Array<QueuedClipEvent> queue(system);
        ClipEventStateTracker tracker(failing);
        ClipEventDispatch out(failing);
        REQUIRE(queue.TryPushBack(MakeQueued(StateA)) && queue.TryPushBack(MakeQueued(StateB)));
        REQUIRE(tracker.Update(queue.View(), out));
        queue.Clear();
        REQUIRE(queue.TryPushBack(MakeQueued(StateB)) && queue.TryPushBack(MakeQueued(StateC)) &&
                queue.TryPushBack(MakeQueued(Plain)));
        failing.FailOnAttempt(attempt);
        if (tracker.Update(queue.View(), out)) {
            break;
        }

        ++failures;
        CHECK(tracker.Active().Size() == 2 && tracker.Active()[0].event.eventIndex == StateA &&
              tracker.Active()[0].instanceId == 1 &&
              tracker.Active()[1].event.eventIndex == StateB &&
              tracker.Active()[1].instanceId == 2);
        failing.DisableFailure();
        REQUIRE(tracker.Update(queue.View(), out));
        CHECK(Same(out.began, {{StateC, 3}}) && Same(out.ended, {{StateA, 1}}));
    }

    CHECK(failures > 0);
}

} // namespace clip_event_state_tracker_tests_file
} // namespace rocks::test
