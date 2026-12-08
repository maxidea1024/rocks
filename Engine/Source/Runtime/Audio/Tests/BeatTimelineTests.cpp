#include <Audio/BeatTimeline.h>
#include <Platform/Fatal.h>
#include <TestSupport/Test.h>

// AU10f7e 박자 시간축 시험이다(Docs/Design/AudioSystem 3.52.2·3.57.44절): tempo 구간 위 tick·
// transport, transport 시작 경계(첫 frame), Beat·Bar 다음 경계, 멈춤 구간 건너뜀·누계·효력 tempo,
// transport 재설정에서 다시 셈, 박자표 구간(3/4)에서 bar 길이, 빈 시간축.
using namespace rocks;
namespace beat_timeline_tests_file {

using namespace rocks::audio;

namespace {

constexpr double FramesPerTick = 100.0;
constexpr uint64 Start = 1000;
constexpr double BeatTicks = 8.0;
constexpr double BarTicks = 32.0;

BeatSignatureInfo Signature(uint32 beats) noexcept {
    BeatTimeSignature signature;
    signature.beats = beats;
    BeatSignatureInfo info;
    if (!BuildBeatSignature(signature, info)) {
        platform::Fatal("Beat timeline test signature was rejected");
    }

    return info;
}

BeatTimelineSegment Segment(uint64 startFrame, double startTicks, double framesPerTick,
                            bool transportStart = false, uint64 elapsed = 0) noexcept {
    BeatTimelineSegment segment;
    segment.startFrame = startFrame;
    segment.startTicks = startTicks;
    segment.framesPerTick = framesPerTick;
    segment.transportStart = transportStart;
    segment.elapsedFrames = elapsed;
    return segment;
}

// Start에서 transport를 연 4/4 시간축이다(tick당 100 frame — beat 800, bar 3200 frame).
BeatTimeline Running() noexcept {
    BeatTimeline timeline;
    timeline.segments[0] = Segment(Start, 0.0, FramesPerTick, true);
    timeline.segmentCount = 1;
    timeline.sections[0].startFrame = Start;
    timeline.sections[0].info = Signature(4);
    timeline.sectionCount = 1;
    return timeline;
}

uint64 Next(const BeatTimeline& timeline, BeatQuantization quantization, uint64 from) noexcept {
    BeatBoundary boundary;
    boundary.quantization = quantization;
    boundary.reference = BeatReference::TransportRelative;
    uint64 frame = 0;
    return BeatTimelineNextBoundary(timeline, boundary, from, frame) ? frame : 0;
}

} // namespace

// tick·transport: 시작 frame은 tick 0·1·1, beat 하나 뒤 beat 2, bar 하나 뒤 bar 2다. 시작 앞
// frame은 시작 값이다.
TEST(Audio_BeatTimelineTicks) {
    const BeatTimeline timeline = Running();
    CHECK(BeatTimelineTicksAt(timeline, Start) == 0.0);
    CHECK(BeatTimelineTicksAt(timeline, Start / 2) == 0.0);
    CHECK(BeatTimelineTicksAt(timeline, Start + 800) == BeatTicks);
    const BeatTransport first = BeatTimelineTransportAt(timeline, Start);
    CHECK(first.bars == 1);
    CHECK(first.beat == 1);
    const BeatTransport beat = BeatTimelineTransportAt(timeline, Start + 1200);
    CHECK(beat.beat == 2);
    CHECK(beat.beatFraction == 0.5f);
    CHECK(BeatTimelineTransportAt(timeline, Start + 3200).bars == 2);
    CHECK(BeatTimelineElapsedAt(timeline, Start + 500) == 500);
}

// 경계: transport 시작 frame 자신이 첫 Beat·Bar이고, 그 뒤는 다음 격자점이다. 시작 앞에서 찾으면
// 시작 frame이다.
TEST(Audio_BeatTimelineBoundaries) {
    const BeatTimeline timeline = Running();
    CHECK(Next(timeline, BeatQuantization::Beat, Start) == Start);
    CHECK(Next(timeline, BeatQuantization::Bar, 0) == Start);
    CHECK(Next(timeline, BeatQuantization::Beat, Start + 1) == Start + 800);
    CHECK(Next(timeline, BeatQuantization::Beat, Start + 800) == Start + 800);
    CHECK(Next(timeline, BeatQuantization::Bar, Start + 1) == Start + 3200);
}

// 멈춤 구간: tick이 서고 누계가 늘지 않으며, 경계는 다음 실행 구간에서 이어진다. 효력 tempo는 앞
// 실행 구간 값이다.
TEST(Audio_BeatTimelineHold) {
    BeatTimeline timeline = Running();
    timeline.segments[1] = Segment(2000, 10.0, 0.0, false, 1000);
    timeline.segments[2] = Segment(3000, 10.0, FramesPerTick, false, 1000);
    timeline.segmentCount = 3;
    CHECK(BeatTimelineTicksAt(timeline, 2500) == 10.0);
    CHECK(BeatTimelineElapsedAt(timeline, 2500) == 1000);
    CHECK(BeatTimelineElapsedAt(timeline, 3100) == 1100);
    CHECK(BeatTimelineFramesPerTickAt(timeline, 2500, 1.0) == FramesPerTick);
    // tick 16(beat 3)은 멈춤 뒤 3000 + 6 × 100이다.
    CHECK(Next(timeline, BeatQuantization::Beat, 2000) == 3600);

    BeatTimeline empty;
    CHECK(BeatTimelineFramesPerTickAt(empty, 0, 7.0) == 7.0);
}

// transport 재설정: 다음 bar가 재설정 frame 뒤이면 재설정 frame(transport 0)이 그 경계다.
TEST(Audio_BeatTimelineTransportReset) {
    BeatTimeline timeline = Running();
    constexpr uint64 Reset = Start + 3000;
    timeline.segments[1] = Segment(Reset, 0.0, FramesPerTick, true, 3000);
    timeline.segmentCount = 2;
    CHECK(Next(timeline, BeatQuantization::Bar, Start + 1) == Reset);
    CHECK(Next(timeline, BeatQuantization::Beat, Reset + 1) == Reset + 800);
    CHECK(BeatTimelineTransportAt(timeline, Reset).bars == 1);
}

// 박자표 구간: bar 2부터 3/4면 그 bar 길이는 24 tick이고 beat는 8 tick 그대로다.
TEST(Audio_BeatTimelineSections) {
    BeatTimeline timeline = Running();
    BeatTimelineSection& waltz = timeline.sections[1];
    waltz.startFrame = Start + 3200;
    waltz.info = Signature(3);
    waltz.info.anchorTicks = BarTicks;
    waltz.info.anchorBar = 1;
    timeline.sectionCount = 2;
    CHECK(Next(timeline, BeatQuantization::Bar, Start + 1) == Start + 3200);
    CHECK(Next(timeline, BeatQuantization::Bar, Start + 3201) == Start + 5600);
    CHECK(Next(timeline, BeatQuantization::Beat, Start + 3201) == Start + 4000);
    CHECK(BeatTimelineTransportAt(timeline, Start + 5600).bars == 3);
}

// 빈 시간축: 경계 없음, tick 0, transport 1·1이다.
TEST(Audio_BeatTimelineEmpty) {
    const BeatTimeline timeline;
    uint64 frame = 0;
    BeatBoundary boundary;
    boundary.quantization = BeatQuantization::Beat;
    CHECK(!BeatTimelineNextBoundary(timeline, boundary, 0, frame));
    CHECK(BeatTimelineTicksAt(timeline, Start) == 0.0);
    CHECK(BeatTimelineTransportAt(timeline, Start).bars == 1);
}

} // namespace beat_timeline_tests_file
