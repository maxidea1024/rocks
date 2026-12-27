#include <Animation/AnimationClip.h>
#include <AnimationRuntime/ClipEventQueue.h>
#include <Platform/PlatformMath.h>
#include <Core/Math/RandomStream.h>
#include <Core/Memory/SystemAllocator.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

// AR5b 시험이다(Docs/Design/AnimationRuntime 8.6절): 인스턴스 거르기.
namespace rocks::test {
namespace clip_event_queue_tests_file {

constexpr uint64 QueueSeed = 17;
// Add·Queue의 실패 표지다.
constexpr uint32 NoEvent = ~uint32{0};
constexpr usize QueueFailed = ~usize{0};

struct QueueFixture {
    QueueFixture() noexcept : events(allocator), hits(allocator), queue(allocator) {
    }

    // 이벤트 하나를 더하고 번호를 돌려준다(실패면 NoEvent).
    uint32 Add(ClipEvent event) noexcept {
        if (!events.TryPushBack(Move(event))) {
            return NoEvent;
        }

        return static_cast<uint32>(events.Size() - 1);
    }

    bool Hit(uint32 eventIndex, bool reachedEnd = true) noexcept {
        return hits.TryPushBack(ClipEventHit{eventIndex, reachedEnd}).IsOk();
    }

    // hits를 context로 거른 queue 크기다(실패면 QueueFailed).
    usize Queue(const ClipEventFilterContext& context) noexcept {
        queue.Clear();
        if (!QueueClipEvents(events.View(), this, hits.View(), context, random, queue)) {
            return QueueFailed;
        }

        return queue.Size();
    }

    SystemAllocator allocator;
    Array<ClipEvent> events;
    Array<ClipEventHit> hits;
    Array<QueuedClipEvent> queue;
    RandomStream random{QueueSeed};
};

// 조건 하나씩: follower, 전용 서버, weight 하한(같으면 통과), LOD 거르기.
TEST(ClipEventQueue_Conditions) {
    QueueFixture fixture;
    ClipEvent plain;
    plain.time = 1.0f;
    const uint32 index = fixture.Add(Move(plain));
    REQUIRE(index != NoEvent && fixture.Hit(index));
    ClipEventFilterContext context;
    CHECK(fixture.Queue(context) == 1);
    CHECK(fixture.queue[0].source == &fixture && fixture.queue[0].eventIndex == index &&
          fixture.queue[0].reachedEnd && !fixture.queue[0].isState);

    context.sourceIsLeader = false;
    CHECK(fixture.Queue(context) == 0);
    fixture.events[index].triggerOnFollower = true;
    CHECK(fixture.Queue(context) == 1);

    context.dedicatedServer = true;
    fixture.events[index].triggerOnDedicatedServer = false;
    CHECK(fixture.Queue(context) == 0);
    context.dedicatedServer = false;
    CHECK(fixture.Queue(context) == 1);

    fixture.events[index].triggerWeightThreshold = 0.5f;
    context.instanceWeight = 0.5f;
    CHECK(fixture.Queue(context) == 1);
    context.instanceWeight = 0.49f;
    CHECK(fixture.Queue(context) == 0);
    context.instanceWeight = 1.0f;

    // Lod: filterLod > predictedLod만 낸다. 기본 −1이면 filterLod 0도 낸다.
    fixture.events[index].filterType = ClipEventFilterType::Lod;
    fixture.events[index].filterLod = 0;
    CHECK(fixture.Queue(context) == 1);
    fixture.events[index].filterLod = 2;
    context.predictedLod = 1;
    CHECK(fixture.Queue(context) == 1);
    context.predictedLod = 2;
    CHECK(fixture.Queue(context) == 0);
    fixture.events[index].filterType = ClipEventFilterType::NoFiltering;
    CHECK(fixture.Queue(context) == 1);
}

// 확률: 0은 안 내고 1은 늘 낸다, 0.5는 고정 seed에서 대략 절반이다. 구간 이벤트는 확률을 보지
// 않는다.
TEST(ClipEventQueue_Chance) {
    QueueFixture fixture;
    ClipEvent never;
    never.triggerChance = 0.0f;
    ClipEvent half;
    half.triggerChance = 0.5f;
    ClipEvent state;
    state.triggerChance = 0.0f;
    state.duration = 1.0f;
    const uint32 neverIndex = fixture.Add(Move(never));
    const uint32 halfIndex = fixture.Add(Move(half));
    const uint32 stateIndex = fixture.Add(Move(state));
    REQUIRE(neverIndex != NoEvent && halfIndex != NoEvent && stateIndex != NoEvent);
    REQUIRE(fixture.Hit(neverIndex) && fixture.Hit(stateIndex));
    CHECK(fixture.Queue(ClipEventFilterContext{}) == 1);
    CHECK(fixture.queue[0].eventIndex == stateIndex && fixture.queue[0].isState);

    constexpr usize Trials = 10000;
    constexpr usize Tolerance = 500;
    fixture.hits.Clear();
    for (usize trial = 0; trial < Trials; ++trial) {
        REQUIRE(fixture.Hit(halfIndex));
    }

    const usize passed = fixture.Queue(ClipEventFilterContext{});
    CHECK(passed + Tolerance > Trials / 2 && passed < Trials / 2 + Tolerance);
    // 확률 1은 늘 낸다(NextFloat01 < 1).
    fixture.events[halfIndex].triggerChance = 1.0f;
    CHECK(fixture.Queue(ClipEventFilterContext{}) == Trials);
}

// 앞 조건이 거짓이면 난수를 뽑지 않는다(UE && 순서). 구간 이벤트도 난수를 뽑지 않는다.
TEST(ClipEventQueue_RandomDraws) {
    QueueFixture fixture;
    ClipEvent half;
    half.triggerChance = 0.5f;
    ClipEvent state;
    state.duration = 1.0f;
    const uint32 halfIndex = fixture.Add(Move(half));
    const uint32 stateIndex = fixture.Add(Move(state));
    REQUIRE(halfIndex != NoEvent && stateIndex != NoEvent);
    REQUIRE(fixture.Hit(halfIndex) && fixture.Hit(stateIndex));
    fixture.events[halfIndex].triggerOnDedicatedServer = false;
    fixture.events[halfIndex].triggerWeightThreshold = 0.5f;
    fixture.events[halfIndex].filterType = ClipEventFilterType::Lod;
    fixture.events[halfIndex].filterLod = 2;
    // 거절 사유마다(leader 아님, 전용 서버, weight 미달·NaN, LOD) 난수를 뽑지 않는다.
    constexpr usize Rejections = 5;
    for (usize rejection = 0; rejection < Rejections; ++rejection) {
        ClipEventFilterContext context;
        context.sourceIsLeader = rejection != 0;
        context.dedicatedServer = rejection == 1;
        context.instanceWeight = rejection == 2   ? 0.25f
                                 : rejection == 3 ? platform::PlatformMath::QuietNaN<float>()
                                                  : 1.0f;
        context.predictedLod = rejection == 4 ? 2 : -1;
        RandomStream copy = fixture.random;
        // 구간 이벤트는 일부 거절 조건을 통과할 수 있지만 일반 이벤트는 걸러진다.
        REQUIRE(fixture.Queue(context) != QueueFailed);
        CHECK(fixture.queue.Size() == 0 || (fixture.queue.Size() == 1 && fixture.queue[0].isState));
        CHECK(fixture.random.NextFloat01() == copy.NextFloat01());
    }

    // 조건을 통과한 일반 이벤트 하나만 난수를 하나 뽑는다.
    ClipEventFilterContext context;
    RandomStream copy = fixture.random;
    REQUIRE(fixture.Queue(context) != QueueFailed);
    copy.NextFloat01();
    CHECK(fixture.random.NextFloat01() == copy.NextFloat01());
}

// 구간 이벤트는 source·eventIndex가 같으면 한 번만(먼저 들어간 reachedEnd), 일반 이벤트는 늘
// 넣는다. 덧붙이기와 할당 실패.
TEST(ClipEventQueue_UniqueStates) {
    QueueFixture fixture;
    ClipEvent plain;
    ClipEvent state;
    state.duration = 1.0f;
    const uint32 plainIndex = fixture.Add(Move(plain));
    const uint32 stateIndex = fixture.Add(Move(state));
    REQUIRE(plainIndex != NoEvent && stateIndex != NoEvent);
    REQUIRE(fixture.Hit(stateIndex, false) && fixture.Hit(plainIndex) &&
            fixture.Hit(stateIndex, true) && fixture.Hit(plainIndex));
    CHECK(fixture.Queue(ClipEventFilterContext{}) == 3);
    CHECK(fixture.queue[0].eventIndex == stateIndex && !fixture.queue[0].reachedEnd);
    CHECK(fixture.queue[1].eventIndex == plainIndex && fixture.queue[2].eventIndex == plainIndex);

    // 다른 source의 같은 번호는 다른 이벤트다. 이미 queue에 있는 것도 본다.
    int otherSource = 0;
    REQUIRE(QueueClipEvents(fixture.events.View(), &otherSource, fixture.hits.View(),
                            ClipEventFilterContext{}, fixture.random, fixture.queue));
    CHECK(fixture.queue.Size() == 6 && fixture.queue[3].source == &otherSource);
    REQUIRE(QueueClipEvents(fixture.events.View(), &fixture, fixture.hits.View(),
                            ClipEventFilterContext{}, fixture.random, fixture.queue));
    CHECK(fixture.queue.Size() == 8);

    NFailAllocator failing(fixture.allocator);
    Array<QueuedClipEvent> failingQueue(failing);
    failing.FailOnAttempt(1);
    CHECK(!QueueClipEvents(fixture.events.View(), &fixture, fixture.hits.View(),
                           ClipEventFilterContext{}, fixture.random, failingQueue));
}

// 비활성 재생에서만 나온 이벤트를 적는다. 구간 이벤트는 어느 순서로 와도 활성이 이긴다.
TEST(ClipEventQueue_Inactive) {
    QueueFixture fixture;
    ClipEvent state;
    state.duration = 1.0f;
    REQUIRE(fixture.Add(ClipEvent{}) == 0 && fixture.Add(Move(state)) == 1);
    REQUIRE(fixture.Hit(0) && fixture.Hit(1));
    ClipEventFilterContext inactive;
    inactive.inactive = true;
    const ClipEventFilterContext active;
    const auto queueAgain = [&fixture](const ClipEventFilterContext& context) noexcept {
        return QueueClipEvents(fixture.events.View(), &fixture, fixture.hits.View(), context,
                               fixture.random, fixture.queue)
            .IsOk();
    };
    REQUIRE(fixture.Queue(inactive) == 2);
    CHECK(fixture.queue[0].fromInactive && fixture.queue[1].fromInactive);
    REQUIRE(queueAgain(inactive) && fixture.queue.Size() == 3);
    CHECK(fixture.queue[1].fromInactive);
    REQUIRE(queueAgain(active) && fixture.queue.Size() == 4);
    CHECK(fixture.queue[0].fromInactive && !fixture.queue[1].fromInactive &&
          !fixture.queue[3].fromInactive);

    REQUIRE(fixture.Queue(active) == 2 && queueAgain(inactive));
    CHECK(!fixture.queue[1].fromInactive && fixture.queue[2].fromInactive);
}

} // namespace clip_event_queue_tests_file
} // namespace rocks::test
