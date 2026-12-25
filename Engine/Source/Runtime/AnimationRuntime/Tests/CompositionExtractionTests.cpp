#include "CompositionClipTestSupport.h"

#include <Animation/ClipSource.h>
#include <AnimationRuntime/AdditiveEvaluation.h>
#include <AnimationRuntime/ClipEventExtraction.h>
#include <AnimationRuntime/Composition/AnimationCompositionBinding.h>
#include <AnimationRuntime/Composition/AnimationCompositionData.h>
#include <AnimationRuntime/Composition/AnimationCompositionExtraction.h>
#include <AnimationRuntime/Composition/AnimationCompositionLocation.h>
#include <AnimationRuntime/Composition/AnimationCompositionTimeline.h>
#include <AnimationRuntime/PoseSkeleton.h>
#include <AnimationRuntime/RootMotion.h>
#include <AnimationRuntime/RootMotionAccumulator.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <Mesh/SkeletalMesh/SkeletalMesh.h>
#include <TestSupport/MathTestSupport.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

#include <Base/InitializerList.h>

// ACM3 시험이다(Docs/Design/AnimationComposition 8.1, 8.3, 11.2절): 지나간 범위에서 이벤트와 root
// motion 뽑기.
namespace rocks::test {
namespace composition_extraction_tests_file {

using composition_test::EditClip;
using composition_test::NewCompositionClip;

// 클립 번호다. Swing은 1초, Recover는 0.5초다. 시간은 모두 이진 소수라 결과를 정확히 비교한다.
constexpr uint32 Swing = 0;
constexpr uint32 Recover = 1;
constexpr uint32 Own = AnimationCompositionNoClip;
// 섹션 번호다: One [0, 1) → Two, Two [1, 1.5].
constexpr uint32 One = 0;
constexpr uint32 Two = 1;
constexpr float Length = 1.5f;
constexpr double WholeTime = 2.0;
constexpr uint32 ManyRanges = 100000;

struct Expected {
    uint32 clip = Own;
    uint32 track = 0;
    uint32 segment = 0;
    uint32 loop = 0;
    uint32 eventIndex = 0;
    float position = 0.0f;
    double elapsed = 0.0;
    bool reachedEnd = true;
};

AnimationCompositionStart StartAt(uint32 section, float position, float rate) noexcept {
    AnimationCompositionStart start;
    start.section = section;
    start.position = position;
    start.rate = rate;
    return start;
}

struct ExtractionFixture {
    ExtractionFixture() noexcept
        : names(allocator), data(allocator), timeline(allocator), ranges(allocator),
          hits(allocator) {
        ready = names.Initialize(NamePoolConfig{}).IsOk();
    }

    Name N(StringView text) noexcept {
        auto name = names.TryIntern(text);
        return name ? name.Value() : Name{};
    }

    bool AddClip(float length) noexcept {
        AnimationCompositionClip clip = NewCompositionClip(allocator);
        EditClip(clip).playLength = length;
        return data.clips.TryPushBack(Move(clip)).IsOk();
    }

    static bool AddEvent(Array<ClipEvent>& events, float time, float duration = 0.0f) noexcept {
        ClipEvent event;
        event.time = time;
        event.duration = duration;
        return events.TryPushBack(event).IsOk();
    }

    bool AddTrack() noexcept {
        return data.tracks.TryPushBack(AnimationCompositionTrack(allocator)).IsOk();
    }

    // 마지막 트랙 끝에 세그먼트를 붙인다.
    bool AddSegment(uint32 clip, float clipStart, float clipEnd, double rate,
                    uint32 loops) noexcept {
        AnimationCompositionTrack& track = data.tracks.Last();
        AnimationCompositionPlacedSegment segment;
        segment.clip = clip;
        segment.loopCount = loops;
        segment.clipStartTime = clipStart;
        segment.clipEndTime = clipEnd;
        segment.rate = rate;
        segment.start = track.length;
        segment.length = static_cast<double>(loops) *
                         (static_cast<double>(clipEnd) - static_cast<double>(clipStart)) /
                         math::Abs(rate);
        track.length += segment.length;
        data.length = math::Max(data.length, static_cast<float>(track.length));
        return track.segments.TryPushBack(segment).IsOk();
    }

    bool AddSection(StringView name, float start, StringView next) noexcept {
        AnimationCompositionSection section;
        section.name = N(name);
        section.startTime = start;
        section.nextSection = next.IsEmpty() ? Name{} : N(next);
        return data.sections.TryPushBack(section).IsOk();
    }

    bool BuildTimeline() noexcept {
        return BuildAnimationCompositionTimeline(data.sections.View(), data.length, {}, timeline)
            .IsOk();
    }

    // 트랙 0: Swing, 그 뒤 거꾸로 두 배로 두 번 도는 Recover. 트랙 1: Swing.
    bool BuildCombo() noexcept {
        if (!ready || !AddClip(1.0f) || !AddClip(0.5f)) {
            return false;
        }

        Array<ClipEvent>& swing = EditClip(data.clips[Swing]).events;
        Array<ClipEvent>& recover = EditClip(data.clips[Recover]).events;
        return AddEvent(swing, 0.0f) && AddEvent(swing, 0.25f) && AddEvent(swing, 0.5f, 0.25f) &&
               AddEvent(swing, 1.0f) && AddEvent(recover, 0.0f) && AddEvent(recover, 0.5f) &&
               AddTrack() && AddSegment(Swing, 0.0f, 1.0f, 1.0, 1) &&
               AddSegment(Recover, 0.0f, 0.5f, -2.0, 2) && AddTrack() &&
               AddSegment(Swing, 0.0f, 1.0f, 1.0, 1) && AddEvent(data.events, 0.0f) &&
               AddEvent(data.events, 0.75f, 0.5f) && AddEvent(data.events, 1.0f) &&
               AddEvent(data.events, Length) && AddSection("One", 0.0f, "Two") &&
               AddSection("Two", 1.0f, "") && BuildTimeline() && data.length == Length;
    }

    // from부터 to까지 지나간 이벤트를 hits 뒤에 더한다.
    bool Extract(const AnimationCompositionStart& start, double from, double to) noexcept {
        ranges.Clear();
        auto collected =
            CollectAnimationCompositionRanges(timeline, start, from, to, ManyRanges, ranges);
        return collected && collected.Value() &&
               ExtractAnimationCompositionEvents(data, start, ranges.View(), hits).IsOk();
    }

    // hits가 expected와 순서까지 정확히 같은지다.
    bool HitsAre(std::initializer_list<Expected> expected) const noexcept {
        if (hits.Size() != expected.size()) {
            return false;
        }

        usize index = 0;
        for (const Expected& entry : expected) {
            const AnimationCompositionEventHit& hit = hits[index];
            if (hit.clip != entry.clip || hit.track != entry.track ||
                hit.segment != entry.segment || hit.loop != entry.loop ||
                hit.eventIndex != entry.eventIndex || hit.position != entry.position ||
                hit.elapsed != entry.elapsed || hit.reachedEnd != entry.reachedEnd) {
                return false;
            }

            ++index;
        }

        return true;
    }

    bool Matches(const AnimationCompositionStart& start, double to,
                 std::initializer_list<Expected> expected) noexcept {
        hits.Clear();
        return Extract(start, 0.0, to) && HitsAre(expected);
    }

    bool IsState(const AnimationCompositionEventHit& hit) const noexcept {
        const Array<ClipEvent>& events =
            hit.clip == Own ? data.events : EditClip(data.clips[hit.clip]).events;
        return events[hit.eventIndex].duration > 0.0f;
    }

    // 0초부터 total초까지를 cuts에서 나눠 뽑은 일반 이벤트를 out에 담는다.
    bool ExtractWithCuts(const AnimationCompositionStart& start, Span<const double> cuts,
                         double total, Array<AnimationCompositionEventHit>& out) noexcept {
        hits.Clear();
        out.Clear();
        double from = 0.0;
        for (usize index = 0; index <= cuts.Size(); ++index) {
            const double to = index < cuts.Size() ? cuts[index] : total;
            if (!Extract(start, from, to)) {
                return false;
            }

            from = to;
        }

        for (const AnimationCompositionEventHit& hit : hits) {
            if (!IsState(hit) && !out.TryPushBack(hit)) {
                return false;
            }
        }

        return true;
    }

    SystemAllocator allocator;
    NamePool names;
    AnimationCompositionData data;
    AnimationCompositionTimeline timeline;
    Array<AnimationCompositionRange> ranges;
    Array<AnimationCompositionEventHit> hits;
    bool ready = false;
};

bool SameHits(const Array<AnimationCompositionEventHit>& left,
              const Array<AnimationCompositionEventHit>& right) noexcept {
    if (left.Size() != right.Size()) {
        return false;
    }

    for (usize index = 0; index < left.Size(); ++index) {
        const AnimationCompositionEventHit& a = left[index];
        const AnimationCompositionEventHit& b = right[index];
        if (a.clip != b.clip || a.track != b.track || a.segment != b.segment || a.loop != b.loop ||
            a.eventIndex != b.eventIndex || a.position != b.position || a.elapsed != b.elapsed ||
            a.afterPosition != b.afterPosition || a.reachedEnd != b.reachedEnd) {
            return false;
        }
    }

    return true;
}

// 일어난 시간 순서다. 같은 위치면 앞쪽에 놓인 것, 자체 이벤트, 트랙, 세그먼트 순이다. 구간 이벤트는
// 섹션마다 하나씩 나온다.
TEST(CompositionExtraction_ForwardOrder) {
    ExtractionFixture fixture;
    REQUIRE(fixture.BuildCombo());
    CHECK(fixture.Matches(StartAt(One, 0.0f, 1.0f), WholeTime,
                          {{Own, 0, 0, 0, 0, 0.0f, 0.0},
                           {Swing, 0, 0, 0, 0, 0.0f, 0.0},
                           {Swing, 1, 0, 0, 0, 0.0f, 0.0},
                           {Swing, 0, 0, 0, 1, 0.25f, 0.25},
                           {Swing, 1, 0, 0, 1, 0.25f, 0.25},
                           {Swing, 0, 0, 0, 2, 0.5f, 0.5},
                           {Swing, 1, 0, 0, 2, 0.5f, 0.5},
                           {Own, 0, 0, 0, 1, 0.75f, 0.75, false},
                           {Own, 0, 0, 0, 2, 1.0f, 1.0},
                           {Swing, 0, 0, 0, 3, 1.0f, 1.0},
                           {Swing, 1, 0, 0, 3, 1.0f, 1.0},
                           {Own, 0, 0, 0, 1, 1.0f, 1.0},
                           {Recover, 0, 1, 0, 1, 1.0f, 1.0},
                           {Recover, 0, 1, 0, 0, 1.25f, 1.25},
                           {Recover, 0, 1, 1, 1, 1.25f, 1.25},
                           {Own, 0, 0, 0, 3, 1.5f, 1.5},
                           {Recover, 0, 1, 1, 0, 1.5f, 1.5}}));
}

TEST(CompositionExtraction_BackwardOrder) {
    ExtractionFixture fixture;
    REQUIRE(fixture.BuildCombo());
    CHECK(fixture.Matches(StartAt(Two, Length, -1.0f), WholeTime,
                          {{Own, 0, 0, 0, 3, 1.5f, 0.0},
                           {Recover, 0, 1, 1, 0, 1.5f, 0.0},
                           {Own, 0, 0, 0, 1, 1.25f, 0.25, false},
                           {Recover, 0, 1, 1, 1, 1.25f, 0.25},
                           {Recover, 0, 1, 0, 0, 1.25f, 0.25},
                           {Recover, 0, 1, 0, 1, 1.0f, 0.5},
                           {Own, 0, 0, 0, 1, 1.0f, 0.5},
                           {Own, 0, 0, 0, 2, 1.0f, 0.5},
                           {Swing, 0, 0, 0, 3, 1.0f, 0.5},
                           {Swing, 1, 0, 0, 3, 1.0f, 0.5},
                           {Swing, 0, 0, 0, 2, 0.75f, 0.75},
                           {Swing, 1, 0, 0, 2, 0.75f, 0.75},
                           {Swing, 0, 0, 0, 1, 0.25f, 1.25},
                           {Swing, 1, 0, 0, 1, 0.25f, 1.25},
                           {Own, 0, 0, 0, 0, 0.0f, 1.5},
                           {Swing, 0, 0, 0, 0, 0.0f, 1.5},
                           {Swing, 1, 0, 0, 0, 0.0f, 1.5}}));
}

// 섹션 시작의 이벤트는 앞에 놓인 섹션에 속한다. 그 섹션으로 바로 이동하면 자체 이벤트도, 거기서
// 끝나는 세그먼트의 끝 이벤트도 나지 않는다. 역재생으로 앞 섹션의 끝에서 시작하면 바로 난다.
TEST(CompositionExtraction_SectionStart) {
    ExtractionFixture fixture;
    REQUIRE(fixture.BuildCombo());
    CHECK(fixture.Matches(StartAt(Two, 1.0f, 1.0f), 0.125,
                          {{Own, 0, 0, 0, 1, 1.0f, 0.0, false}, {Recover, 0, 1, 0, 1, 1.0f, 0.0}}));
    CHECK(fixture.Matches(StartAt(One, 1.0f, -1.0f), 0.125,
                          {{Own, 0, 0, 0, 1, 1.0f, 0.0, false},
                           {Own, 0, 0, 0, 2, 1.0f, 0.0},
                           {Swing, 0, 0, 0, 3, 1.0f, 0.0},
                           {Swing, 1, 0, 0, 3, 1.0f, 0.0}}));
}

// 세그먼트의 경계가 float로 나타낼 수 없는 자리여도, 거기서 시작하는 섹션으로 이동하면 앞
// 세그먼트의 끝 이벤트는 나지 않고 뒤 세그먼트의 처음 이벤트만 난다.
TEST(CompositionExtraction_RoundedSegmentBoundary) {
    // 30 fps에서 나올 수 있는 클립 길이다. 세 개의 합은 float로 나타낼 수 없다.
    constexpr float ClipLength = 7.0f / 30.0f;
    ExtractionFixture fixture;
    REQUIRE(fixture.ready && fixture.AddClip(ClipLength));
    Array<ClipEvent>& events = EditClip(fixture.data.clips[Swing]).events;
    REQUIRE(fixture.AddEvent(events, 0.0f) && fixture.AddEvent(events, ClipLength) &&
            fixture.AddTrack() && fixture.AddSegment(Swing, 0.0f, ClipLength, 0.7f, 3) &&
            fixture.AddSegment(Swing, 0.0f, ClipLength, 0.7f, 1));
    const double boundary = fixture.data.tracks[0].segments[1].start;
    const float sectionStart = static_cast<float>(boundary);
    REQUIRE(static_cast<double>(sectionStart) != boundary);
    REQUIRE(fixture.AddSection("One", 0.0f, "Two") && fixture.AddSection("Two", sectionStart, "") &&
            fixture.BuildTimeline());
    CHECK(fixture.Matches(StartAt(Two, sectionStart, 1.0f), 0.0625,
                          {{Swing, 0, 1, 0, 0, sectionStart, 0.0}}));
    CHECK(fixture.Matches(StartAt(One, sectionStart, -1.0f), 0.0625,
                          {{Swing, 0, 0, 2, 1, sectionStart, 0.0}}));
}

// 클립의 일부만 쓰는 세그먼트다. 쓰는 범위 밖의 이벤트는 나지 않고, 범위의 끝에 놓인 이벤트는
// 클립이 그쪽으로 움직일 때만 난다(ExtractClipEvents와 같다).
TEST(CompositionExtraction_PartialSegment) {
    ExtractionFixture fixture;
    REQUIRE(fixture.ready && fixture.AddClip(1.0f));
    Array<ClipEvent>& events = EditClip(fixture.data.clips[Swing]).events;
    REQUIRE(fixture.AddEvent(events, 0.25f) && fixture.AddEvent(events, 0.75f) &&
            fixture.AddEvent(events, 1.0f) && fixture.AddEvent(events, 0.0f, 1.0f) &&
            fixture.AddTrack() && fixture.AddSegment(Swing, 0.25f, 0.75f, 1.0, 2) &&
            fixture.AddSection("One", 0.0f, "") && fixture.BuildTimeline());
    CHECK(fixture.Matches(StartAt(One, 0.0f, 1.0f), WholeTime,
                          {{Swing, 0, 0, 0, 3, 0.0f, 0.0, false},
                           {Swing, 0, 0, 0, 1, 0.5f, 0.5},
                           {Swing, 0, 0, 1, 3, 0.5f, 0.5, false},
                           {Swing, 0, 0, 1, 1, 1.0f, 1.0}}));
    CHECK(fixture.Matches(StartAt(One, 1.0f, -1.0f), WholeTime,
                          {{Swing, 0, 0, 1, 3, 1.0f, 0.0, false},
                           {Swing, 0, 0, 0, 3, 0.5f, 0.5, false},
                           {Swing, 0, 0, 1, 0, 0.5f, 0.5},
                           {Swing, 0, 0, 0, 0, 0.0f, 1.0}}));
}

// 쓰는 범위의 끝이 클립 길이보다 허용 오차 안에서 짧으면 클립 끝의 이벤트가 난다. 더 짧으면 나지
// 않는다.
TEST(CompositionExtraction_ClipEndTolerance) {
    constexpr float SmallGap = 0.00005f;
    constexpr float LargeGap = 0.001f;
    for (const float gap : {SmallGap, LargeGap}) {
        ExtractionFixture fixture;
        REQUIRE(fixture.ready && fixture.AddClip(1.0f) &&
                fixture.AddEvent(EditClip(fixture.data.clips[Swing]).events, 1.0f) &&
                fixture.AddTrack() && fixture.AddSegment(Swing, 0.0f, 1.0f - gap, 1.0, 1) &&
                fixture.AddSection("One", 0.0f, "") && fixture.BuildTimeline() &&
                fixture.Extract(StartAt(One, 0.0f, 1.0f), 0.0, WholeTime));
        CHECK(fixture.hits.Size() == (gap == SmallGap ? 1u : 0u));
        CHECK(fixture.hits.IsEmpty() || fixture.hits[0].position == fixture.data.length);
    }
}

// 구간 이벤트는 지나는 범위마다 나오고 끝에 닿은 범위에서 reachedEnd다. 움직이지 않은 범위에서는
// 진행 중인 것만 나온다.
TEST(CompositionExtraction_States) {
    ExtractionFixture fixture;
    REQUIRE(fixture.BuildCombo());
    const AnimationCompositionStart start = StartAt(One, 0.0f, 1.0f);
    fixture.hits.Clear();
    REQUIRE(fixture.Extract(start, 0.375, 0.5625));
    CHECK(fixture.HitsAre(
        {{Swing, 0, 0, 0, 2, 0.5f, 0.5, false}, {Swing, 1, 0, 0, 2, 0.5f, 0.5, false}}));
    // 이미 진행 중이면 범위가 시작하는 시간이다.
    fixture.hits.Clear();
    REQUIRE(fixture.Extract(start, 0.5625, 0.625));
    CHECK(fixture.HitsAre({{Swing, 0, 0, 0, 2, 0.5625f, 0.5625, false},
                           {Swing, 1, 0, 0, 2, 0.5625f, 0.5625, false}}));
    fixture.hits.Clear();
    REQUIRE(fixture.Extract(start, 0.625, 0.75));
    CHECK(fixture.HitsAre({{Swing, 0, 0, 0, 2, 0.625f, 0.625},
                           {Swing, 1, 0, 0, 2, 0.625f, 0.625},
                           {Own, 0, 0, 0, 1, 0.75f, 0.75, false}}));

    // 배율 0으로 멈춘 자리다.
    AnimationCompositionRange still;
    still.section = One;
    still.begin = 0.625f;
    still.end = 0.625f;
    still.enteredPosition = 0.625f;
    const AnimationCompositionStart paused = StartAt(One, 0.625f, 0.0f);
    fixture.hits.Clear();
    REQUIRE(ExtractAnimationCompositionEvents(
        fixture.data, paused, Span<const AnimationCompositionRange>(&still, 1), fixture.hits));
    CHECK(fixture.HitsAre(
        {{Swing, 0, 0, 0, 2, 0.625f, 0.0, false}, {Swing, 1, 0, 0, 2, 0.625f, 0.0, false}}));
    // 0초에 멈춰 있으면 그 자리의 일반 이벤트는 나지 않는다.
    still = AnimationCompositionRange{};
    fixture.hits.Clear();
    REQUIRE(ExtractAnimationCompositionEvents(fixture.data, StartAt(One, 0.0f, 0.0f),
                                              Span<const AnimationCompositionRange>(&still, 1),
                                              fixture.hits));
    CHECK(fixture.hits.IsEmpty());
}

// 구간 이벤트는 시간을 나눠도 빠짐없이 이어지고 끝은 한 번만 닿는다.
TEST(CompositionExtraction_StatesAcrossSplits) {
    constexpr uint32 SliceCount = 48;
    constexpr double Slice = 1.0 / 32.0;
    // 자체 구간 이벤트의 번호와 시작, 끝이다. 섹션 경계(1초)에 걸쳐 있다.
    constexpr uint32 StateEvent = 1;
    constexpr double StateBegin = 0.75;
    constexpr double StateEnd = 1.25;
    ExtractionFixture fixture;
    REQUIRE(fixture.BuildCombo());
    uint32 endCount = 0;
    for (uint32 index = 0; index < SliceCount; ++index) {
        const double from = Slice * static_cast<double>(index);
        const double to = from + Slice;
        fixture.hits.Clear();
        REQUIRE(fixture.Extract(StartAt(One, 0.0f, 1.0f), from, to));
        uint32 found = 0;
        for (const AnimationCompositionEventHit& hit : fixture.hits) {
            if (hit.clip == Own && hit.eventIndex == StateEvent) {
                ++found;
                endCount += hit.reachedEnd ? 1 : 0;
            }
        }

        const uint32 expected = to >= StateBegin && from < StateEnd ? 1 : 0;
        CHECK(found == expected);
    }

    CHECK(endCount == 1);
}

// 시작 + 길이가 반올림 때문에 섹션 시작을 넘어도 구간은 앞 섹션에서 끝난다.
TEST(CompositionExtraction_StateEndRounding) {
    constexpr float StateBegin = 0.6f;
    constexpr float StateLength = 0.1f;
    constexpr float SectionStart = 0.7f;
    ExtractionFixture fixture;
    REQUIRE(fixture.ready && fixture.AddClip(1.0f) && fixture.AddTrack() &&
            fixture.AddSegment(Swing, 0.0f, 1.0f, 1.0, 1) &&
            fixture.AddEvent(fixture.data.events, StateBegin, StateLength) &&
            fixture.AddSection("One", 0.0f, "Two") && fixture.AddSection("Two", SectionStart, "") &&
            fixture.BuildTimeline());
    const float sum = StateBegin + StateLength;
    REQUIRE(sum > SectionStart);
    CHECK(fixture.Matches(StartAt(One, 0.0f, 1.0f), WholeTime,
                          {{Own, 0, 0, 0, 0, StateBegin, static_cast<double>(StateBegin)}}));
    CHECK(fixture.Matches(StartAt(Two, SectionStart, 1.0f), WholeTime, {}));
    CHECK(fixture.Matches(
        StartAt(Two, 1.0f, -1.0f), WholeTime,
        {{Own, 0, 0, 0, 0, SectionStart, 1.0 - static_cast<double>(SectionStart)}}));
}

// 쓰는 범위 바로 밖의 이벤트는 float로 바꾸면 경계와 같은 위치가 되더라도 나지 않는다.
TEST(CompositionExtraction_OutsideEventRounding) {
    constexpr uint32 LongLoops = 128;
    constexpr float SectionStart = 128.0f;
    constexpr float SectionEnd = 128.5f;
    ExtractionFixture fixture;
    REQUIRE(fixture.ready && fixture.AddClip(1.0f) && fixture.AddClip(1.0f));
    Array<ClipEvent>& events = EditClip(fixture.data.clips[Recover]).events;
    REQUIRE(fixture.AddEvent(events, 0.249999f) && fixture.AddEvent(events, 0.750001f) &&
            fixture.AddTrack() && fixture.AddSegment(Swing, 0.0f, 1.0f, 1.0, LongLoops) &&
            fixture.AddSegment(Recover, 0.25f, 0.75f, 1.0, 1) &&
            fixture.AddSection("One", 0.0f, "") && fixture.AddSection("Two", SectionStart, "") &&
            fixture.BuildTimeline());
    REQUIRE(fixture.data.length == SectionEnd);
    CHECK(fixture.Matches(StartAt(Two, SectionStart, 1.0f), WholeTime, {}));
    CHECK(fixture.Matches(StartAt(Two, SectionEnd, -1.0f), WholeTime, {}));
}

// 거꾸로 움직이는 클립의 두 반복이 만나는 자리에 멈춰 있으면 뒤 반복의 구간 이벤트만 나온다.
TEST(CompositionExtraction_StationaryLoopBoundary) {
    constexpr float Meeting = 0.5f;
    ExtractionFixture fixture;
    REQUIRE(fixture.ready && fixture.AddClip(1.0f) &&
            fixture.AddEvent(EditClip(fixture.data.clips[Swing]).events, 0.0f, 1.0f) &&
            fixture.AddTrack() && fixture.AddSegment(Swing, 0.25f, 0.75f, -1.0, 2) &&
            fixture.AddSection("One", 0.0f, "") && fixture.BuildTimeline());
    AnimationCompositionRange still;
    still.begin = Meeting;
    still.end = Meeting;
    REQUIRE(fixture.ranges.TryPushBack(still));
    REQUIRE(ExtractAnimationCompositionEvents(fixture.data, StartAt(One, Meeting, 0.0f),
                                              fixture.ranges.View(), fixture.hits));
    CHECK(fixture.HitsAre({{Swing, 0, 0, 1, 0, Meeting, 0.0, false}}));
}

// 클립 하나를 그대로 놓은 컴포지션은 단일 클립 재생과 같은 이벤트를 낸다.
TEST(CompositionExtraction_MatchesClipPlayback) {
    constexpr double Step = 3.0 / 64.0;
    constexpr uint32 Steps = 100;
    ExtractionFixture fixture;
    REQUIRE(fixture.ready && fixture.AddClip(1.0f));
    Array<ClipEvent>& events = EditClip(fixture.data.clips[Swing]).events;
    REQUIRE(fixture.AddEvent(events, 0.0f) && fixture.AddEvent(events, 0.25f) &&
            fixture.AddEvent(events, 0.5f, 0.25f) && fixture.AddEvent(events, 0.75f, 0.25f) &&
            fixture.AddEvent(events, 1.0f) && fixture.AddTrack() &&
            fixture.AddSegment(Swing, 0.0f, 1.0f, 1.0, 1) &&
            fixture.AddSection("One", 0.0f, "One") && fixture.BuildTimeline());
    for (const float rate : {1.0f, -1.0f}) {
        const AnimationCompositionStart start = StartAt(One, rate > 0.0f ? 0.0f : 1.0f, rate);
        uint32 total = 0;
        for (uint32 step = 0; step < Steps; ++step) {
            const double from = Step * step;
            Array<ClipEventHit> expected(fixture.allocator);
            REQUIRE(ExtractClipEvents(
                events.View(), 1.0f,
                LocateAnimationComposition(fixture.timeline, start, from).position,
                static_cast<float>(Step) * rate, true, expected));
            fixture.hits.Clear();
            REQUIRE(fixture.Extract(start, from, from + Step));
            CHECK(fixture.hits.Size() == expected.Size());
            total += static_cast<uint32>(expected.Size());
            for (const ClipEventHit& wanted : expected) {
                uint32 found = 0;
                for (const AnimationCompositionEventHit& hit : fixture.hits) {
                    found +=
                        hit.eventIndex == wanted.eventIndex && hit.reachedEnd == wanted.reachedEnd
                            ? 1u
                            : 0u;
                }

                CHECK(found == 1);
            }
        }

        CHECK(total > Steps / 4);
    }
}

// 시간을 어떻게 나눠도 일반 이벤트의 목록, 순서, 시간이 정확히 같다. 이진 소수가 아닌 길이와
// 배율로 정방향·역방향과 반복을 돈다.
TEST(CompositionExtraction_SplitsAgree) {
    constexpr float SwingLength = 31.0f / 30.0f;
    constexpr float RecoverLength = 17.0f / 30.0f;
    constexpr double Total = 23.7;
    ExtractionFixture fixture;
    REQUIRE(fixture.ready && fixture.AddClip(SwingLength) && fixture.AddClip(RecoverLength));
    Array<ClipEvent>& swing = EditClip(fixture.data.clips[Swing]).events;
    Array<ClipEvent>& recover = EditClip(fixture.data.clips[Recover]).events;
    REQUIRE(fixture.AddEvent(swing, 0.0f) && fixture.AddEvent(swing, 11.0f / 30.0f) &&
            fixture.AddEvent(swing, 0.4f, 0.3f) && fixture.AddEvent(swing, SwingLength) &&
            fixture.AddEvent(recover, 0.0f) && fixture.AddEvent(recover, 0.123f) &&
            fixture.AddEvent(recover, RecoverLength) && fixture.AddTrack() &&
            fixture.AddSegment(Swing, 0.0f, SwingLength, 1.3f, 1) &&
            fixture.AddSegment(Recover, 0.0f, RecoverLength, -0.9f, 3) &&
            fixture.AddSegment(Swing, 0.2f, 0.8f, 0.7f, 2) && fixture.AddTrack() &&
            fixture.AddSegment(Recover, 0.0f, RecoverLength, 1.1f, 4));
    const float second = static_cast<float>(fixture.data.tracks[0].segments[1].start);
    const float third = static_cast<float>(fixture.data.tracks[0].segments[2].start);
    REQUIRE(fixture.AddEvent(fixture.data.events, 0.0f) &&
            fixture.AddEvent(fixture.data.events, second) &&
            fixture.AddEvent(fixture.data.events, second, 0.5f) &&
            fixture.AddEvent(fixture.data.events, third) &&
            fixture.AddEvent(fixture.data.events, fixture.data.length) &&
            fixture.AddSection("One", 0.0f, "Three") && fixture.AddSection("Two", second, "One") &&
            fixture.AddSection("Three", third, "Two") && fixture.BuildTimeline());

    Array<AnimationCompositionEventHit> whole(fixture.allocator);
    Array<AnimationCompositionEventHit> split(fixture.allocator);
    Array<double> cuts(fixture.allocator);
    for (const float rate : {1.0f, 1.7f, -1.0f, -2.3f}) {
        const AnimationCompositionStart start =
            StartAt(One, rate > 0.0f ? 0.0f : fixture.timeline.Section(One).end, rate);
        REQUIRE(fixture.ExtractWithCuts(start, {}, Total, whole));
        CHECK(whole.Size() > 50);
        for (usize index = 1; index < whole.Size(); ++index) {
            CHECK(whole[index - 1].elapsed <= whole[index].elapsed);
        }

        for (const uint32 parts : {7u, 1000u}) {
            cuts.Clear();
            for (uint32 index = 1; index < parts; ++index) {
                REQUIRE(cuts.TryPushBack(Total * index / parts));
            }

            REQUIRE(fixture.ExtractWithCuts(start, cuts.View(), Total, split));
            CHECK(SameHits(whole, split));
        }

        // 이벤트가 나는 시간마다 바로 앞, 그 시간, 바로 뒤에서 나눈다.
        cuts.Clear();
        for (const AnimationCompositionEventHit& hit : whole) {
            for (const double cut :
                 {math::NextDown(hit.elapsed), hit.elapsed, math::NextUp(hit.elapsed)}) {
                const double last = cuts.IsEmpty() ? 0.0 : cuts.Last();
                if (cut > last && cut < Total) {
                    REQUIRE(cuts.TryPushBack(cut));
                }
            }
        }

        REQUIRE(fixture.ExtractWithCuts(start, cuts.View(), Total, split));
        CHECK(SameHits(whole, split));
    }
}

TEST(CompositionExtraction_AllocationFailure) {
    ExtractionFixture fixture;
    REQUIRE(fixture.BuildCombo());
    const AnimationCompositionStart start = StartAt(One, 0.0f, 1.0f);
    REQUIRE(fixture.Extract(start, 0.0, WholeTime));
    NFailAllocator failing(fixture.allocator);
    Array<AnimationCompositionEventHit> hits(failing);
    failing.FailOnAttempt(1);
    const auto failed =
        ExtractAnimationCompositionEvents(fixture.data, start, fixture.ranges.View(), hits);
    failing.DisableFailure();
    CHECK(!failed && failed.Error() == ErrorCode::OutOfMemory);
}

constexpr float Tolerance = 1.0e-3f;
// 1000번으로 나눠 이어 붙인 결과의 오차 한도(cm)다.
constexpr float SplitTolerance = 2.0e-2f;

Quat Yaw(float degrees) noexcept {
    return Quat::FromUnitAxisAngle(Vec3::Up(), degrees * math::Pi<float> / 180.0f);
}

bool NearMotion(const Transform3f& motion, const Vec3& translation, const Quat& rotation,
                float tolerance = Tolerance) noexcept {
    const float dot = motion.rotation.x * rotation.x + motion.rotation.y * rotation.y +
                      motion.rotation.z * rotation.z + motion.rotation.w * rotation.w;
    return Near(motion.translation.x, translation.x, tolerance) &&
           Near(motion.translation.y, translation.y, tolerance) &&
           Near(motion.translation.z, translation.z, tolerance) &&
           Near(math::Abs(dot), 1.0f, 1.0e-4f);
}

// BuildCombo의 클립에 root 본 하나짜리 재생 데이터를 넣는다(2 fps). Swing은 (0, 0, 0) → (10, 0,
// 0) → (30, 0, 0)으로 가며 yaw 0 → 90 → 90으로 돌고, Recover는 (0, 0, 0) → (0, 4, 0)으로 간다.
struct MotionFixture : ExtractionFixture {
    MotionFixture() noexcept
        : mesh(allocator), skeleton(allocator), bones(allocator), binding(allocator),
          warnings(allocator) {
        ready = BuildCombo() && AddRoot();
        ClipPlaybackTrack swing(allocator);
        ClipPlaybackTrack recover(allocator);
        ready = ready && swing.translation.TryPushBack(Vec3::Zero()) &&
                swing.translation.TryPushBack(Vec3(10.0f, 0.0f, 0.0f)) &&
                swing.translation.TryPushBack(Vec3(30.0f, 0.0f, 0.0f)) &&
                swing.rotation.TryPushBack(Quat::Identity()) &&
                swing.rotation.TryPushBack(Yaw(90.0f)) && swing.rotation.TryPushBack(Yaw(90.0f)) &&
                swing.scale.TryPushBack(Vec3::One()) &&
                recover.translation.TryPushBack(Vec3::Zero()) &&
                recover.translation.TryPushBack(Vec3(0.0f, 4.0f, 0.0f)) &&
                recover.rotation.TryPushBack(Quat::Identity()) &&
                recover.scale.TryPushBack(Vec3::One()) && Store(Swing, Move(swing), 3) &&
                Store(Recover, Move(recover), 2);
        data.hasRootMotion = true;
    }

    bool AddRoot() noexcept {
        for (BoneHierarchy* hierarchy : {&mesh.bones, &skeleton.bones}) {
            BoneInfo bone(allocator);
            bone.name = N("root");
            bone.parentIndex = NoParentBone;
            if (!hierarchy->bones.TryPushBack(Move(bone)) ||
                !hierarchy->referencePose.TryPushBack(
                    Transform(Quatd::Identity(), Vec3d::Zero(), Vec3d::One()))) {
                return false;
            }
        }

        PoseSkeletonReport report(allocator);
        return skeleton.retargetModes.TryPushBack(BoneTranslationRetarget::Animation).IsOk() &&
               BuildPoseSkeleton(mesh, skeleton, bones, report).IsOk();
    }

    bool Store(uint32 clip, ClipPlaybackTrack&& track, uint32 samples) noexcept {
        AnimationClipData& value = EditClip(data.clips[clip]);
        value.playback.sampleRate = FrameRate::TryCreate(2, 1).Value();
        value.playback.sampleCount = samples;
        value.rootMotion.enable = true;
        return value.playback.trackToBone.TryPushBack(0) &&
               value.playback.tracks.TryPushBack(Move(track)) &&
               value.skeletonReference.TryAppend(skeleton.bones.referencePose.View());
    }

    bool Bind() noexcept {
        return ready && BuildAnimationCompositionBinding(bones, data, binding, warnings).IsOk();
    }

    Transform3f Motion(const AnimationCompositionStart& start, double from, double to) noexcept {
        ranges.Clear();
        (void)CollectAnimationCompositionRanges(timeline, start, from, to, ManyRanges, ranges);
        return ExtractAnimationCompositionRootMotion(data, binding, ranges.View());
    }

    SkeletalMesh mesh;
    Skeleton skeleton;
    PoseSkeleton bones;
    AnimationCompositionBinding binding;
    Array<AnimationCompositionBindingWarning> warnings;
};

// 세그먼트와 반복을 차례로 이어 붙인다. Recover는 거꾸로 두 번이라 (0, −8, 0)이고, Swing 뒤의 yaw
// 90에서는 (8, 0, 0)이다.
TEST(CompositionExtraction_RootMotion) {
    MotionFixture fixture;
    REQUIRE(fixture.Bind());
    const AnimationCompositionStart forward = StartAt(One, 0.0f, 1.0f);
    const AnimationCompositionStart backward = StartAt(Two, Length, -1.0f);
    CHECK(NearMotion(fixture.Motion(forward, 0.0, 0.5), Vec3(10.0f, 0.0f, 0.0f), Yaw(90.0f)));
    CHECK(NearMotion(fixture.Motion(forward, 0.0, WholeTime), Vec3(38.0f, 0.0f, 0.0f), Yaw(90.0f)));
    // 같은 길을 거꾸로 가면 역변환이다.
    CHECK(
        NearMotion(fixture.Motion(backward, 0.0, WholeTime), Vec3(0.0f, 38.0f, 0.0f), Yaw(-90.0f)));
    // 반복의 가운데에서 가운데까지: Recover의 (0, −2, 0) 둘이다.
    CHECK(NearMotion(fixture.Motion(forward, 1.125, 1.375), Vec3(0.0f, -4.0f, 0.0f),
                     Quat::Identity()));
    CHECK(NearMotion(fixture.Motion(forward, WholeTime, WholeTime + 1.0), Vec3::Zero(),
                     Quat::Identity()));

    // 섹션을 되풀이하면 자리로 돌아가는 차이는 움직임이 아니다.
    REQUIRE(fixture.timeline.SetLink({fixture.N("One"), fixture.N("One")}));
    CHECK(NearMotion(fixture.Motion(forward, 0.0, 2.0), Vec3(30.0f, 30.0f, 0.0f), Yaw(180.0f)));
}

TEST(CompositionExtraction_RootMotionSplitsAgree) {
    constexpr uint32 Parts = 1000;
    MotionFixture fixture;
    REQUIRE(fixture.Bind());
    for (const float rate : {0.7f, -0.7f}) {
        const AnimationCompositionStart start =
            StartAt(rate > 0.0f ? One : Two, rate > 0.0f ? 0.0f : Length, rate);
        const Transform3f whole = fixture.Motion(start, 0.0, 3.0);
        RootMotionAccumulator split;
        for (uint32 part = 0; part < Parts; ++part) {
            split.Accumulate(fixture.Motion(start, 3.0 * part / Parts, 3.0 * (part + 1) / Parts));
        }

        CHECK(NearMotion(split.Transform(), whole.translation, whole.rotation, SplitTolerance));
        CHECK(!NearMotion(whole, Vec3::Zero(), Quat::Identity()));
    }
}

// root motion을 끈 클립과 둘째 트랙, 트랙이 끝난 뒤에는 움직임이 없다.
TEST(CompositionExtraction_RootMotionSources) {
    MotionFixture fixture;
    REQUIRE(fixture.Bind());
    const AnimationCompositionStart start = StartAt(One, 0.0f, 1.0f);
    EditClip(fixture.data.clips[Swing]).rootMotion.enable = false;
    CHECK(NearMotion(fixture.Motion(start, 0.0, WholeTime), Vec3(0.0f, -8.0f, 0.0f),
                     Quat::Identity()));
    EditClip(fixture.data.clips[Swing]).rootMotion.enable = true;

    // Swing만 있는 짧은 트랙을 첫 트랙으로 바꾼다.
    AnimationCompositionTrack first = Move(fixture.data.tracks[0]);
    fixture.data.tracks[0] = Move(fixture.data.tracks[1]);
    fixture.data.tracks[1] = Move(first);
    CHECK(NearMotion(fixture.Motion(start, 0.0, WholeTime), Vec3(30.0f, 0.0f, 0.0f), Yaw(90.0f)));
    EditClip(fixture.data.clips[Swing]).rootMotion.enable = false;
    CHECK(NearMotion(fixture.Motion(start, 0.0, WholeTime), Vec3::Zero(), Quat::Identity()));
}

// 가산 클립은 기준 pose에 대한 차이로 뽑는다.
TEST(CompositionExtraction_RootMotionAdditive) {
    constexpr int32 LastFrame = 2;
    MotionFixture fixture;
    AnimationClipData& recover = EditClip(fixture.data.clips[Recover]);
    recover.additiveType = AdditiveType::LocalSpace;
    recover.additiveBasePose = AdditiveBasePose::Frame;
    recover.additiveBasePoseFrame = LastFrame;
    fixture.data.clips[Recover].baseClip = Swing;
    REQUIRE(fixture.Bind());
    const AdditiveClipInput input =
        AnimationCompositionAdditiveInput(fixture.data, fixture.binding, Recover);
    REQUIRE(IsValidAdditive(input));
    ClipPoseContext context;
    context.rootMotion = recover.rootMotion;
    // 첫 반복은 클립을 0.5초에서 0초로 거꾸로 지난다.
    const Transform3f expected = ExtractRootMotionFromRange(
        fixture.binding.clips[Recover], recover.playback, 0.5, 0.0, context, &input);
    const Transform3f moved = fixture.Motion(StartAt(Two, 1.0f, 1.0f), 0.0, 0.25);
    CHECK(NearMotion(moved, expected.translation, expected.rotation));
    CHECK(!NearMotion(moved, Vec3(0.0f, -4.0f, 0.0f), Quat::Identity()));
}

} // namespace composition_extraction_tests_file
} // namespace rocks::test
