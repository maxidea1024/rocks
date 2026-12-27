#include <Animation/AnimationClip.h>
#include <AnimationRuntime/ClipEventExtraction.h>
#include <Core/Memory/SystemAllocator.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

#include <Base/InitializerList.h>

// AR5 시험이다(Docs/Design/AnimationRuntime 8.6절): 이벤트 뽑기.
namespace rocks::test {
namespace clip_event_tests_file {

constexpr float PlayLength = 4.0f;
// 이벤트 번호: 1초 일반, 2–3초 구간, 0초 일반, 끝(4초) 일반.
constexpr uint32 AtOne = 0;
constexpr uint32 StateTwo = 1;
constexpr uint32 AtZero = 2;
constexpr uint32 AtEnd = 3;

struct Expected {
    uint32 eventIndex = 0;
    bool reachedEnd = false;
};

struct EventFixture {
    EventFixture() noexcept : events(allocator), hits(allocator) {
        ready = Add(1.0f, 0.0f) && Add(2.0f, 1.0f) && Add(0.0f, 0.0f) && Add(PlayLength, 0.0f);
    }

    bool Add(float time, float duration) noexcept {
        ClipEvent event;
        event.time = time;
        event.duration = duration;
        return events.TryPushBack(Move(event)).IsOk();
    }

    // startTime에서 delta만큼 뽑은 결과가 expected(순서 포함)인지다.
    bool Matches(float startTime, float delta, bool loop,
                 std::initializer_list<Expected> expected) noexcept {
        hits.Clear();
        if (!ExtractClipEvents(events.View(), PlayLength, startTime, delta, loop, hits)) {
            return false;
        }

        if (hits.Size() != expected.size()) {
            return false;
        }

        usize index = 0;
        for (const Expected& entry : expected) {
            if (hits[index].eventIndex != entry.eventIndex ||
                hits[index].reachedEnd != entry.reachedEnd) {
                return false;
            }

            ++index;
        }

        return true;
    }

    SystemAllocator allocator;
    Array<ClipEvent> events;
    Array<ClipEventHit> hits;
    bool ready = false;
};

// 앞으로: 일반 이벤트는 구간 안이면 걸리고 끝에 닿은 것으로 본다. 구간 이벤트는 겹치면 걸린다.
TEST(ClipEvent_Forward) {
    EventFixture fixture;
    REQUIRE(fixture.ready);
    CHECK(fixture.Matches(0.5f, 1.0f, false, {{AtOne, true}}));
    CHECK(fixture.Matches(1.5f, 1.0f, false, {{StateTwo, false}}));
    CHECK(fixture.Matches(2.5f, 1.0f, false, {{StateTwo, true}}));
    // 이동 0이면 구간 이벤트만 걸린다.
    CHECK(fixture.Matches(2.5f, 0.0f, false, {{StateTwo, false}}));
    CHECK(fixture.Matches(1.0f, 0.0f, false, {}));
}

// 시간 0·끝 이벤트의 오프셋: 0초 이벤트는 0에 머물면 안 걸리고 움직이면 걸린다. 끝 이벤트는 끝에
// 닿으면 걸린다.
TEST(ClipEvent_TriggerOffsets) {
    EventFixture fixture;
    REQUIRE(fixture.ready);
    CHECK(fixture.Matches(0.0f, 0.0f, false, {}));
    CHECK(fixture.Matches(0.0f, 0.5f, false, {{AtZero, true}}));
    CHECK(fixture.Matches(3.5f, 0.5f, false, {{AtEnd, true}}));
    // 끝 이벤트(3.9999)를 지나기 전이면 안 걸린다.
    CHECK(fixture.Matches(3.5f, 0.49f, false, {}));
}

// 끝 넘김: 반복 끔은 끝에서 멈추고, 반복 켬은 처음부터 이어서 뽑는다.
TEST(ClipEvent_Loop) {
    EventFixture fixture;
    REQUIRE(fixture.ready);
    CHECK(fixture.Matches(3.5f, 1.0f, false, {{AtEnd, true}}));
    CHECK(fixture.Matches(3.5f, 1.0f, true, {{AtEnd, true}, {AtZero, true}}));
    // 여러 바퀴: 10초 = 2.5바퀴 → 최대 2구간, 20초 = 5바퀴 → 5구간.
    const std::initializer_list<Expected> lap = {
        {AtOne, true}, {StateTwo, true}, {AtZero, true}, {AtEnd, true}};
    CHECK(fixture.Matches(0.0f, 10.0f, true,
                          {{AtOne, true},
                           {StateTwo, true},
                           {AtZero, true},
                           {AtEnd, true},
                           {AtOne, true},
                           {StateTwo, true},
                           {AtZero, true},
                           {AtEnd, true}}));
    fixture.hits.Clear();
    REQUIRE(ExtractClipEvents(fixture.events.View(), PlayLength, 0.0f, 20.0f, true, fixture.hits));
    CHECK(fixture.hits.Size() == lap.size() * 5);
    // 상한 1000구간.
    constexpr float ManyLaps = 5000.0f;
    fixture.hits.Clear();
    REQUIRE(ExtractClipEvents(fixture.events.View(), PlayLength, 0.0f, PlayLength * ManyLaps, true,
                              fixture.hits));
    CHECK(fixture.hits.Size() == lap.size() * 1000);
    // 역재생 3.7바퀴는 부분 바퀴까지 돈다(x64 UE 결과): [2, 0] 둘, 온 바퀴 셋, [4, 3.2] 하나.
    fixture.hits.Clear();
    REQUIRE(ExtractClipEvents(fixture.events.View(), PlayLength, 2.0f, -3.7f * PlayLength, true,
                              fixture.hits));
    CHECK(fixture.hits.Size() == 2 + lap.size() * 3 + 1);
    CHECK(fixture.hits[fixture.hits.Size() - 1].eventIndex == AtEnd);
}

// 시작 위치 = 이벤트 시간 경계: 앞으로는 이미 지난 것으로 보고, 역재생은 이전 위치를 넣지 않는다.
TEST(ClipEvent_Boundaries) {
    EventFixture fixture;
    REQUIRE(fixture.ready);
    CHECK(fixture.Matches(1.0f, 0.5f, false, {}));
    CHECK(fixture.Matches(0.5f, 0.5f, false, {{AtOne, true}}));
    CHECK(fixture.Matches(1.0f, -0.5f, false, {}));
    CHECK(fixture.Matches(1.5f, -0.5f, false, {{AtOne, true}}));
}

// 0에서 시작하는 구간(시작 +1e-4)과 끝에서 끝나는 구간(끝 −1e-4)의 reachedEnd 경계.
TEST(ClipEvent_EdgeStates) {
    EventFixture fixture;
    REQUIRE(fixture.ready);
    fixture.events.Clear();
    REQUIRE(fixture.Add(0.0f, 1.0f) && fixture.Add(3.0f, 1.0f));
    constexpr uint32 FromZero = 0;
    constexpr uint32 ToEnd = 1;
    CHECK(fixture.Matches(0.0f, 0.0f, false, {}));
    CHECK(fixture.Matches(0.0f, 0.5f, false, {{FromZero, false}}));
    CHECK(fixture.Matches(0.5f, -0.5f, false, {{FromZero, true}}));
    CHECK(fixture.Matches(0.5f, -0.3f, false, {{FromZero, false}}));
    CHECK(fixture.Matches(3.5f, 0.5f, false, {{ToEnd, true}}));
    CHECK(fixture.Matches(3.5f, 0.49f, false, {{ToEnd, false}}));
}

// 역재생: 시작 < 이전이고 끝 ≥ 현재, 시작(또는 0)에 닿으면 reachedEnd. 반복은 끝부터 이어진다.
TEST(ClipEvent_Backward) {
    EventFixture fixture;
    REQUIRE(fixture.ready);
    CHECK(fixture.Matches(2.5f, -2.0f, false, {{AtOne, true}, {StateTwo, true}}));
    CHECK(fixture.Matches(2.5f, -0.3f, false, {{StateTwo, false}}));
    CHECK(fixture.Matches(0.5f, -1.0f, true, {{AtZero, true}, {AtEnd, true}}));
    CHECK(fixture.Matches(0.5f, -1.0f, false, {{AtZero, true}}));
}

// 덧붙이기, 빈 이벤트, 길이 0, 할당 실패.
TEST(ClipEvent_EdgeCases) {
    EventFixture fixture;
    REQUIRE(fixture.ready);
    fixture.hits.Clear();
    REQUIRE(fixture.hits.TryPushBack(ClipEventHit{7, false}));
    REQUIRE(ExtractClipEvents(fixture.events.View(), PlayLength, 0.5f, 1.0f, false, fixture.hits));
    CHECK(fixture.hits.Size() == 2 && fixture.hits[0].eventIndex == 7 &&
          fixture.hits[1].eventIndex == AtOne);

    fixture.hits.Clear();
    REQUIRE(ExtractClipEvents(Span<const ClipEvent>(), PlayLength, 0.0f, 1.0f, true, fixture.hits));
    CHECK(fixture.hits.Size() == 0);
    REQUIRE(ExtractClipEvents(fixture.events.View(), 0.0f, 0.0f, 1.0f, true, fixture.hits));
    CHECK(fixture.hits.Size() == 0);

    NFailAllocator failing(fixture.allocator);
    Array<ClipEventHit> failingHits(failing);
    failing.FailOnAttempt(1);
    CHECK(!ExtractClipEvents(fixture.events.View(), PlayLength, 0.5f, 1.0f, false, failingHits));
}

} // namespace clip_event_tests_file
} // namespace rocks::test
