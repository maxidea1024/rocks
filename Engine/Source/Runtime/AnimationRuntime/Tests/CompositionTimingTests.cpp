#include "CompositionPlayerTestSupport.h"

#include <AnimationRuntime/Composition/AnimationCompositionTimings.h>
#include <Base/NumericLimits.h>
#include <Platform/PlatformMath.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

#include <Base/InitializerList.h>

// 타이밍 번호의 순서 시험이다(Docs/Design/AnimationComposition 13.16.5·13.16.11절): 같은 위치의
// 차례, 양 끝, 이어지는 구간, 거꾸로 재생하는 세그먼트, 구할 수 없는 자료, 재생과의 비교.
namespace rocks::test {
namespace composition_timing_tests_file {

using composition_player_fixture::MutableData;
using composition_player_fixture::PlayerFixture;
using composition_player_fixture::SeenEvent;
using Timing = AnimationCompositionTimingKind;

// 클립 번호다. 모두 2초다.
constexpr uint32 Swing = 0;
constexpr uint32 Recover = 1;
constexpr uint32 Aim = 2;
constexpr uint32 ClipCount = 3;
constexpr float ClipLength = 2.0f;
constexpr uint32 Own = NoSharedAnimationClip;

struct ExpectedTiming {
    Timing kind = Timing::Section;
    float position = 0.0f;
    // 이벤트를 가진 클립과 이벤트의 번호다. 섹션이면 index가 섹션의 번호다.
    uint32 clip = Own;
    uint32 index = 0;
};

struct TimingScene {
    TimingScene() noexcept
        : names(allocator), swing(allocator), recover(allocator), aim(allocator), own(allocator),
          tracks(allocator), sections(allocator), data(allocator), timings(allocator) {
        ready = names.Initialize(NamePoolConfig{}).IsOk() && AddSection(0.0f);
    }

    static bool AddEvent(Array<ClipEvent>& events, float time, float duration = 0.0f,
                         bool immediate = false) noexcept {
        ClipEvent event;
        event.time = time;
        event.duration = duration;
        event.immediate = immediate;
        return events.TryPushBack(Move(event)).IsOk();
    }

    bool AddSection(float start) noexcept {
        AnimationCompositionSection section;
        section.startTime = start;
        return sections.TryPushBack(section).IsOk();
    }

    bool AddTrack() noexcept {
        return tracks.TryPushBack(AnimationCompositionSlotTrack(allocator)).IsOk();
    }

    // 마지막 트랙의 끝에 붙인다.
    bool AddSegment(uint32 clip, float start, float end, float playRate = 1.0f,
                    uint32 loops = 1) noexcept {
        AnimationCompositionSegment segment;
        segment.clip = clip;
        segment.clipStartTime = start;
        segment.clipEndTime = end;
        segment.playRate = playRate;
        segment.loopCount = loops;
        return tracks.Last().segments.TryPushBack(segment).IsOk();
    }

    Result<void> Read(AnimationCompositionData& out) noexcept {
        const AnimationCompositionTimingClip clips[ClipCount] = {
            {.length = swingLength, .events = swing.View()},
            {.length = ClipLength, .events = recover.View()},
            {.length = ClipLength, .events = aim.View()}};
        AnimationCompositionTimingSource source;
        source.clips = Span<const AnimationCompositionTimingClip>(clips, ClipCount);
        source.slotTracks = tracks.View();
        source.sections = sections.View();
        source.events = own.View();
        return ReadAnimationCompositionTimingData(source, out);
    }

    bool Order() noexcept {
        return Read(data).IsOk() && OrderAnimationCompositionTimings(data, timings).IsOk();
    }

    bool TimingsAre(std::initializer_list<ExpectedTiming> expected) const noexcept {
        bool isSame = timings.Size() == expected.size();
        for (usize at = 0; isSame && at < timings.Size(); ++at) {
            const AnimationCompositionTiming& timing = timings[at];
            const ExpectedTiming& entry = expected.begin()[at];
            const bool isSection = timing.kind == Timing::Section;
            isSame =
                timing.kind == entry.kind && timing.position == entry.position &&
                (isSection ? timing.section == entry.index
                           : timing.hit.clip == entry.clip && timing.hit.eventIndex == entry.index);
        }

        return isSame;
    }

    SystemAllocator allocator;
    NamePool names;
    Array<ClipEvent> swing;
    Array<ClipEvent> recover;
    Array<ClipEvent> aim;
    Array<ClipEvent> own;
    Array<AnimationCompositionSlotTrack> tracks;
    Array<AnimationCompositionSection> sections;
    float swingLength = ClipLength;
    AnimationCompositionData data;
    Array<AnimationCompositionTiming> timings;
    bool ready = false;
};

// 한 위치(1초)에 모든 차례를 하나씩 놓는다.
TEST(CompositionTiming_OrdersOnePosition) {
    TimingScene scene;
    REQUIRE(scene.ready && scene.AddSection(1.0f));
    // 자체 이벤트: 시점, 즉시 시점, 1초에 끝나는 구간, 1초에 끝나는 즉시 구간, 1초에 시작하는 구간,
    // 1초에 시작하는 즉시 구간.
    REQUIRE(scene.AddEvent(scene.own, 1.0f) && scene.AddEvent(scene.own, 1.0f, 0.0f, true) &&
            scene.AddEvent(scene.own, 0.5f, 0.5f) &&
            scene.AddEvent(scene.own, 0.25f, 0.75f, true) &&
            scene.AddEvent(scene.own, 1.0f, 0.5f) && scene.AddEvent(scene.own, 1.0f, 0.75f, true));
    // Swing은 구간의 중간에서 잘리고, Recover는 구간의 중간에서 시작하고, Aim은 처음에 이벤트가
    // 있다.
    REQUIRE(scene.AddEvent(scene.swing, 0.75f, 0.75f) &&
            scene.AddEvent(scene.recover, 0.5f, 1.0f) && scene.AddEvent(scene.aim, 0.0f));
    REQUIRE(scene.AddTrack() && scene.AddSegment(Swing, 0.0f, 1.0f) &&
            scene.AddSegment(Recover, 1.0f, 2.0f));
    REQUIRE(scene.AddTrack() && scene.AddSegment(Aim, 0.5f, 1.5f) &&
            scene.AddSegment(Aim, 0.0f, 1.0f));
    REQUIRE(scene.Order());
    CHECK(scene.TimingsAre({{Timing::Section, 0.0f, Own, 0},
                            {Timing::EventBegin, 0.25f, Own, 3},
                            {Timing::EventBegin, 0.5f, Own, 2},
                            {Timing::EventBegin, 0.75f, Swing, 0},
                            // 닿으면 나는 것이다. 즉시 이벤트가 먼저이고 끝이 앞이다.
                            {Timing::EventEnd, 1.0f, Own, 3},
                            {Timing::Event, 1.0f, Own, 1},
                            {Timing::EventBegin, 1.0f, Own, 5},
                            {Timing::Event, 1.0f, Own, 0},
                            {Timing::EventEnd, 1.0f, Own, 2},
                            {Timing::EventBegin, 1.0f, Own, 4},
                            // 잘린 끝, 섹션, 이어서 시작하는 것, 막 지나면 나는 것이다.
                            {Timing::EventEnd, 1.0f, Swing, 0},
                            {Timing::Section, 1.0f, Own, 1},
                            {Timing::EventBegin, 1.0f, Recover, 0},
                            {Timing::Event, 1.0f, Aim, 0},
                            {Timing::EventEnd, 1.5f, Own, 4},
                            {Timing::EventEnd, 1.5f, Recover, 0},
                            {Timing::EventEnd, 1.75f, Own, 5}}));
}

// 0초의 이벤트는 첫 섹션의 뒤이고, 끝의 이벤트도 난다. 끝을 넘은 자체 이벤트는 끝으로 온다.
TEST(CompositionTiming_BothEnds) {
    TimingScene scene;
    REQUIRE(scene.ready && scene.AddTrack() && scene.AddSegment(Swing, 0.0f, 1.5f));
    REQUIRE(scene.AddEvent(scene.own, 0.0f, 1.5f) && scene.AddEvent(scene.own, 0.0f) &&
            scene.AddEvent(scene.own, 1.5f) && scene.AddEvent(scene.own, 5.0f));
    REQUIRE(scene.Order());
    CHECK(scene.TimingsAre({{Timing::Section, 0.0f, Own, 0},
                            {Timing::Event, 0.0f, Own, 1},
                            {Timing::EventBegin, 0.0f, Own, 0},
                            {Timing::Event, 1.5f, Own, 2},
                            {Timing::Event, 1.5f, Own, 3},
                            {Timing::EventEnd, 1.5f, Own, 0}}));
}

// 반복마다 이어지는 구간은 시작과 끝이 한 번씩이고, 떨어져 있으면 반복마다다.
TEST(CompositionTiming_JoinsLoops) {
    TimingScene scene;
    REQUIRE(scene.ready && scene.AddEvent(scene.swing, 0.0f, 2.0f) &&
            scene.AddEvent(scene.swing, 0.5f, 0.125f));
    REQUIRE(scene.AddTrack() && scene.AddSegment(Swing, 0.25f, 0.75f, 1.0f, 3));
    REQUIRE(scene.Order());
    CHECK(scene.TimingsAre({{Timing::Section, 0.0f, Own, 0},
                            {Timing::EventBegin, 0.0f, Swing, 0},
                            {Timing::EventBegin, 0.25f, Swing, 1},
                            {Timing::EventEnd, 0.375f, Swing, 1},
                            {Timing::EventBegin, 0.75f, Swing, 1},
                            {Timing::EventEnd, 0.875f, Swing, 1},
                            {Timing::EventBegin, 1.25f, Swing, 1},
                            {Timing::EventEnd, 1.375f, Swing, 1},
                            {Timing::EventEnd, 1.5f, Swing, 0}}));
    CHECK(scene.timings[1].hit.loop == 0 && scene.timings[8].hit.loop == 2);
}

// 두 트랙이 같은 클립을 겹쳐 쓰면 구간은 하나다.
TEST(CompositionTiming_JoinsTracks) {
    TimingScene scene;
    REQUIRE(scene.ready && scene.AddEvent(scene.swing, 0.25f, 0.5f));
    REQUIRE(scene.AddTrack() && scene.AddSegment(Swing, 0.0f, 2.0f));
    REQUIRE(scene.AddTrack() && scene.AddSegment(Aim, 0.0f, 0.25f) &&
            scene.AddSegment(Swing, 0.0f, 1.5f));
    REQUIRE(scene.Order());
    CHECK(scene.TimingsAre({{Timing::Section, 0.0f, Own, 0},
                            {Timing::EventBegin, 0.25f, Swing, 0},
                            {Timing::EventEnd, 1.0f, Swing, 0}}));
    CHECK(scene.timings[1].hit.track == 0 && scene.timings[2].hit.track == 1);
}

// 같은 위치에서 한 트랙은 구간의 중간부터, 다른 트랙은 처음부터 시작하면 처음부터의 차례다.
TEST(CompositionTiming_JoinedBeginIsTheEarliest) {
    TimingScene scene;
    REQUIRE(scene.ready && scene.AddSection(1.0f) && scene.AddEvent(scene.swing, 0.25f, 1.0f));
    REQUIRE(scene.AddTrack() && scene.AddSegment(Aim, 0.0f, 1.0f) &&
            scene.AddSegment(Swing, 0.5f, 2.0f));
    REQUIRE(scene.AddTrack() && scene.AddSegment(Aim, 0.0f, 0.75f) &&
            scene.AddSegment(Swing, 0.0f, 1.5f));
    REQUIRE(scene.Order());
    CHECK(scene.TimingsAre({{Timing::Section, 0.0f, Own, 0},
                            {Timing::EventBegin, 1.0f, Swing, 0},
                            {Timing::Section, 1.0f, Own, 1},
                            {Timing::EventEnd, 2.0f, Swing, 0}}));
    CHECK(scene.timings[1].hit.track == 1 && scene.timings[3].hit.track == 1);
}

// 거꾸로 재생하는 세그먼트는 클립의 뒤에 있는 것이 먼저다.
TEST(CompositionTiming_ReverseSegment) {
    TimingScene scene;
    REQUIRE(scene.ready && scene.AddEvent(scene.swing, 0.25f) &&
            scene.AddEvent(scene.swing, 0.5f, 0.25f));
    REQUIRE(scene.AddTrack() && scene.AddSegment(Swing, 0.0f, 1.0f, -1.0f));
    REQUIRE(scene.Order());
    CHECK(scene.TimingsAre({{Timing::Section, 0.0f, Own, 0},
                            {Timing::EventBegin, 0.25f, Swing, 1},
                            {Timing::EventEnd, 0.5f, Swing, 1},
                            {Timing::Event, 0.75f, Swing, 0}}));
}

// 세그먼트가 없으면 섹션만 있다.
TEST(CompositionTiming_NoSegments) {
    TimingScene scene;
    REQUIRE(scene.ready && scene.AddTrack() && scene.AddEvent(scene.own, 0.0f) && scene.Order());
    CHECK(scene.TimingsAre({{Timing::Section, 0.0f, Own, 0}}));
}

// 놓을 수 없으면 까닭을 알리고 자료는 그대로다.
TEST(CompositionTiming_RejectsWhatCannotBePlaced) {
    const float nan = static_cast<float>(platform::PlatformMath::QuietNaN<double>());
    const AnimationCompositionSegment bad[] = {
        {.clip = ClipCount, .clipEndTime = 1.0f},     {.clipEndTime = 1.0f, .playRate = 0.0f},
        {.clipEndTime = 1.0f, .playRate = nan},       {.clipEndTime = 1.0f, .loopCount = 0},
        {.clipStartTime = 1.0f, .clipEndTime = 0.5f}, {.clipEndTime = nan}};
    for (const AnimationCompositionSegment& segment : bad) {
        TimingScene scene;
        scene.data.length = 7.0f;
        REQUIRE(scene.ready && scene.AddTrack() && scene.tracks[0].segments.TryPushBack(segment));
        CHECK(scene.Read(scene.data).Error() == ErrorCode::NotReady);
        CHECK(scene.data.length == 7.0f && scene.data.clips.IsEmpty());
    }

    TimingScene scene;
    scene.swingLength = 0.0f;
    REQUIRE(scene.ready && scene.AddTrack() && scene.AddSegment(Aim, 0.0f, 1.0f));
    // 쓰지 않는 클립은 없어도 된다.
    CHECK(scene.Order());
    REQUIRE(scene.AddSegment(Swing, 0.0f, 1.0f));
    CHECK(scene.Read(scene.data).Error() == ErrorCode::NotReady);
    scene.swingLength = ClipLength;
    CHECK(scene.Order());
    REQUIRE(scene.AddEvent(scene.own, nan));
    CHECK(scene.Read(scene.data).Error() == ErrorCode::NotReady);
    scene.own.Clear();
    REQUIRE(scene.AddSection(nan));
    CHECK(scene.Read(scene.data).Error() == ErrorCode::NotReady);
}

// 뽑기 전에 센다. 아주 많은 반복도 바로 답한다.
TEST(CompositionTiming_Limit) {
    TimingScene scene;
    REQUIRE(scene.ready && scene.AddEvent(scene.swing, 0.5f) && scene.AddTrack() &&
            scene.AddSegment(Swing, 0.0f, 1.0f, 1.0f, MaxAnimationCompositionTimings - 1));
    REQUIRE(scene.Order());
    CHECK(scene.timings.Size() == MaxAnimationCompositionTimings);
    scene.tracks[0].segments[0].loopCount = MaxAnimationCompositionTimings;
    CHECK(scene.Read(scene.data).Error() == ErrorCode::CapacityExceeded);
    scene.tracks[0].segments[0].loopCount = NumericLimits<uint32>::Max();
    CHECK(scene.Read(scene.data).Error() == ErrorCode::CapacityExceeded);
    scene.swing.Clear();
    REQUIRE(scene.Order());
    CHECK(scene.timings.Size() == 1);
}

// 일이 있는 자리마다 멈추고 그 자리에서 빈 갱신을 한 번 더 하면, 재생이 부르는 순서와 같다. 빈
// 갱신이 있어야 일반 구간의 끝을 다음 자리의 이벤트보다 먼저 부른다. 같은 자리의 끝과 시작은
// 갱신이 다르므로 자리가 겹치지 않게 놓는다.
TEST(CompositionTiming_MatchesPlayback) {
    constexpr uint32 Rounds = 32;
    constexpr uint32 Slots = 127;
    constexpr float Step = 1.0f / 64.0f;
    constexpr uint32 EventCount = 12;
    RandomStream random(composition_player_fixture::Seed);
    for (uint32 round = 0; round < Rounds; ++round) {
        PlayerFixture fixture;
        const MutableData data = fixture.MakeEmpty("Body", 2.0f);
        REQUIRE(fixture.ready && data && fixture.AddSection(*data, "A", 0.0f, "") &&
                fixture.AddClipTrack(*data, 1.0f, 1.0f, 2) &&
                fixture.AddClipEvent(*data, 0, 0.3125f, 0.0f) &&
                fixture.AddClipEvent(*data, 0, 0.625f, 0.125f));
        data->autoBlendOut = false;
        data->blendIn.time = 0.0f;
        bool isTaken[Slots + 1] = {};
        // 두 반복의 클립 이벤트 자리다.
        for (const uint32 slot : {20u, 40u, 48u, 84u, 104u, 112u}) {
            isTaken[slot] = true;
        }

        const auto take = [&]() noexcept {
            uint32 slot = 0;
            do {
                slot = 1 + random.NextUInt32Below(Slots);
            } while (isTaken[slot]);

            isTaken[slot] = true;
            return static_cast<float>(slot) * Step;
        };
        for (uint32 index = 0; index < EventCount; ++index) {
            const float first = take();
            const bool isImmediate = random.NextBool();
            if (random.NextBool()) {
                REQUIRE(fixture.AddEvent(*data, first, 0.0f, isImmediate));
                continue;
            }

            const float second = take();
            REQUIRE(fixture.AddEvent(*data, math::Min(first, second), math::Abs(second - first),
                                     isImmediate));
        }

        Array<AnimationCompositionTiming> timings(fixture.allocator);
        REQUIRE(OrderAnimationCompositionTimings(*data, timings));
        REQUIRE(!fixture.Play(data).IsNull());
        double now = 0.0;
        for (const AnimationCompositionTiming& timing : timings) {
            REQUIRE(fixture.Frame(static_cast<double>(timing.position) - now) &&
                    fixture.Frame(0.0));
            now = static_cast<double>(timing.position);
        }

        usize at = 0;
        const auto phaseOf = [](Timing kind) noexcept {
            return kind == Timing::Event        ? AnimationCompositionEventPhase::Triggered
                   : kind == Timing::EventBegin ? AnimationCompositionEventPhase::Began
                                                : AnimationCompositionEventPhase::Ended;
        };
        for (const AnimationCompositionTiming& timing : timings) {
            if (timing.kind == Timing::Section) {
                continue;
            }

            while (at < fixture.events.Size() &&
                   fixture.events[at].phase == AnimationCompositionEventPhase::Ticked) {
                ++at;
            }

            REQUIRE(at < fixture.events.Size());
            const Array<ClipEvent>& events =
                timing.hit.clip == Own ? data->events : data->clips[timing.hit.clip].data->events;
            const SeenEvent& seen = fixture.events[at++];
            CHECK(seen.phase == phaseOf(timing.kind) &&
                  seen.time == events[timing.hit.eventIndex].time);
        }

        while (at < fixture.events.Size()) {
            CHECK(fixture.events[at++].phase == AnimationCompositionEventPhase::Ticked);
        }
    }
}

TEST(CompositionTiming_AllocationFailures) {
    TimingScene scene;
    REQUIRE(scene.ready && scene.AddEvent(scene.swing, 0.25f, 0.5f) &&
            scene.AddEvent(scene.own, 0.5f) && scene.AddTrack() &&
            scene.AddSegment(Swing, 0.0f, 1.0f));
    NFailAllocator failing(scene.allocator);
    // 성공할 때까지 하나씩 뒤에서 실패시킨다.
    constexpr uint32 MaxAttempts = 64;
    uint32 failures = 0;
    for (uint32 attempt = 1; attempt < MaxAttempts; ++attempt) {
        AnimationCompositionData data(failing);
        Array<AnimationCompositionTiming> timings(failing);
        failing.FailOnAttempt(attempt);
        auto done = scene.Read(data);
        done = done ? OrderAnimationCompositionTimings(data, timings) : Move(done);
        failing.DisableFailure();
        if (done) {
            CHECK(timings.Size() == 4);
            break;
        }

        CHECK(done.Error() == ErrorCode::OutOfMemory);
        ++failures;
    }

    CHECK(failures > 0 && failures + 2 < MaxAttempts);
}

} // namespace composition_timing_tests_file
} // namespace rocks::test
