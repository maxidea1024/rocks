#include "CompositionClipTestSupport.h"

#include <AnimationRuntime/Composition/AnimationCompositionData.h>
#include <AnimationRuntime/Composition/AnimationCompositionExtraction.h>
#include <AnimationRuntime/Composition/AnimationCompositionSegmentPosition.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/RandomStream.h>
#include <Core/Memory/SystemAllocator.h>
#include <TestSupport/Test.h>

// 세그먼트의 클립 시간이 놓이는 타임라인 위치 시험이다(Docs/Design/AnimationComposition 8.1절).
namespace rocks::test {
namespace composition_segment_position_tests_file {

using composition_test::EditClip;
using composition_test::NewCompositionClip;

AnimationCompositionPlacedSegment Segment(double start, float clipStart, float clipEnd, double rate,
                                          uint32 loops) noexcept {
    AnimationCompositionPlacedSegment segment;
    segment.start = start;
    segment.clipStartTime = clipStart;
    segment.clipEndTime = clipEnd;
    segment.rate = rate;
    segment.loopCount = loops;
    segment.length = static_cast<double>(loops) *
                     (static_cast<double>(clipEnd) - static_cast<double>(clipStart)) /
                     math::Abs(rate);
    return segment;
}

TEST(CompositionSegmentPosition_Forward) {
    const auto segment = Segment(1.0, 0.25f, 0.75f, 2.0, 2);
    CHECK(FindAnimationCompositionSegmentPosition(segment, 0, 0.25f) == 1.0f);
    CHECK(FindAnimationCompositionSegmentPosition(segment, 0, 0.5f) == 1.125f);
    CHECK(FindAnimationCompositionSegmentPosition(segment, 0, 0.75f) == 1.25f);
    CHECK(FindAnimationCompositionSegmentPosition(segment, 1, 0.5f) == 1.375f);
    // 쓰는 범위 밖은 그 반복의 끝이다.
    CHECK(FindAnimationCompositionSegmentPosition(segment, 1, 0.0f) == 1.25f);
    CHECK(FindAnimationCompositionSegmentPosition(segment, 1, 1.0f) == 1.5f);
}

TEST(CompositionSegmentPosition_Reverse) {
    const auto segment = Segment(1.0, 0.25f, 0.75f, -1.0, 2);
    CHECK(FindAnimationCompositionSegmentPosition(segment, 0, 0.75f) == 1.0f);
    CHECK(FindAnimationCompositionSegmentPosition(segment, 0, 0.5f) == 1.25f);
    CHECK(FindAnimationCompositionSegmentPosition(segment, 0, 0.25f) == 1.5f);
    CHECK(FindAnimationCompositionSegmentPosition(segment, 1, 1.0f) == 1.5f);
    CHECK(FindAnimationCompositionSegmentPosition(segment, 1, 0.0f) == 2.0f);
}

// 이벤트를 뽑는 함수가 알리는 시작과 끝에 정확히 놓인다.
TEST(CompositionSegmentPosition_MatchesEvents) {
    constexpr uint32 Rounds = 2000;
    constexpr float PlayLength = 1.0f;
    SystemAllocator allocator;
    RandomStream random(41);
    const auto next = [&](float low, float high) noexcept {
        return low + (high - low) * random.NextFloat01();
    };
    uint32 compared = 0;
    for (uint32 round = 0; round < Rounds; ++round) {
        AnimationCompositionData data(allocator);
        SharedAnimationClip clip = NewCompositionClip(allocator);
        REQUIRE(clip.data);
        EditClip(clip).playLength = PlayLength;
        ClipEvent event;
        event.time = next(0.0f, 0.8f);
        event.duration = next(0.05f, PlayLength - event.time);
        const float eventEnd = math::Min(event.time + event.duration, PlayLength);
        const float eventStart = event.time;
        const float clipStart = next(0.0f, 0.4f);
        const float clipEnd = next(0.6f, PlayLength);
        const double rate = static_cast<double>(next(0.3f, 3.0f)) * (round % 2 == 0 ? 1.0 : -1.0);
        const uint32 loops = 1 + round % 4;
        const auto segment =
            Segment(static_cast<double>(next(0.0f, 3.0f)), clipStart, clipEnd, rate, loops);
        AnimationCompositionTrack track(allocator);
        REQUIRE(EditClip(clip).events.TryPushBack(Move(event)) &&
                data.clips.TryPushBack(Move(clip)) && track.segments.TryPushBack(segment));
        track.length = segment.start + segment.length;
        data.length = static_cast<float>(track.length);
        REQUIRE(data.tracks.TryPushBack(Move(track)));

        AnimationCompositionRange range;
        range.begin = static_cast<float>(segment.start);
        range.end = data.length;
        range.enteredPosition = range.begin;
        range.leavesAt = 100.0;
        AnimationCompositionStart start;
        start.position = range.begin;
        Array<AnimationCompositionEventHit> hits(allocator);
        REQUIRE(ExtractAnimationCompositionEvents(
            data, start, Span<const AnimationCompositionRange>(&range, 1), hits));
        for (const AnimationCompositionEventHit& hit : hits) {
            const float first =
                FindAnimationCompositionSegmentPosition(segment, hit.loop, eventStart);
            const float second =
                FindAnimationCompositionSegmentPosition(segment, hit.loop, eventEnd);
            CHECK(hit.position == math::Min(first, second));
            CHECK(hit.endPosition == math::Max(first, second));
            ++compared;
        }
    }

    CHECK(compared > Rounds);
}

} // namespace composition_segment_position_tests_file
} // namespace rocks::test
