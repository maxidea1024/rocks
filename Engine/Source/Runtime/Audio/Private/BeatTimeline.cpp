#include <Audio/BeatTimeline.h>

#include <Base/NumericLimits.h>

// 박자 시계 시간축 계산이다(Docs/Design/AudioSystem 3.52.2·3.57.44절 f7e — BeatScheduler에서 옮김).
namespace rocks::audio {

namespace {

constexpr uint64 BeatTimelineNoFrame = NumericLimits<uint64>::Max();
// 박자표 구간 기준 tick 비교 허용 오차다(BeatClockMath의 격자 오차와 같은 크기).
constexpr double BeatTimelineSectionEpsilon = 1e-9;
// 경계 tick을 반 frame 앞에서 찾는다(from으로 반올림되는 경계를 포함한다).
constexpr double BeatTimelineHalfFrame = 0.5;

BeatTempoSegment TempoOf(const BeatTimelineSegment& segment) noexcept {
    return BeatTempoSegment{segment.startFrame, segment.startTicks, segment.framesPerTick};
}

} // namespace

bool IsBeatHold(double framesPerTick) noexcept {
    return !(framesPerTick > 0.0);
}

uint32 BeatTimelineSegmentAt(const BeatTimeline& timeline, uint64 frame) noexcept {
    uint32 index = 0;
    for (uint32 segment = 1; segment < timeline.segmentCount; ++segment) {
        if (timeline.segments[segment].startFrame <= frame) {
            index = segment;
        }
    }

    return index;
}

const BeatTimelineSection& BeatTimelineSectionAt(const BeatTimeline& timeline,
                                                 uint64 frame) noexcept {
    uint32 index = 0;
    for (uint32 section = 1; section < timeline.sectionCount; ++section) {
        if (timeline.sections[section].startFrame <= frame) {
            index = section;
        }
    }

    return timeline.sections[index];
}

double BeatTimelineTicksAt(const BeatTimeline& timeline, uint64 frame) noexcept {
    if (timeline.segmentCount == 0) {
        return 0.0;
    }

    const BeatTimelineSegment& segment = timeline.segments[BeatTimelineSegmentAt(timeline, frame)];
    if (IsBeatHold(segment.framesPerTick) || frame <= segment.startFrame) {
        return segment.startTicks;
    }

    return BeatTicksAtFrame(TempoOf(segment), frame);
}

uint64 BeatTimelineElapsedAt(const BeatTimeline& timeline, uint64 frame) noexcept {
    if (timeline.segmentCount == 0) {
        return 0;
    }

    const BeatTimelineSegment& segment = timeline.segments[BeatTimelineSegmentAt(timeline, frame)];
    if (IsBeatHold(segment.framesPerTick) || frame <= segment.startFrame) {
        return segment.elapsedFrames;
    }

    return segment.elapsedFrames + (frame - segment.startFrame);
}

double BeatTimelineFramesPerTickAt(const BeatTimeline& timeline, uint64 frame,
                                   double fallback) noexcept {
    double framesPerTick = fallback;
    for (uint32 index = 0; index < timeline.segmentCount; ++index) {
        const BeatTimelineSegment& segment = timeline.segments[index];
        if (segment.startFrame <= frame && !IsBeatHold(segment.framesPerTick)) {
            framesPerTick = segment.framesPerTick;
        }
    }

    return framesPerTick;
}

bool BeatTimelineFrameAtTicks(const BeatTimeline& timeline, double ticks, uint64 fromFrame,
                              uint64& out) noexcept {
    if (timeline.segmentCount == 0) {
        return false;
    }

    for (uint32 index = BeatTimelineSegmentAt(timeline, fromFrame); index < timeline.segmentCount;
         ++index) {
        const BeatTimelineSegment& segment = timeline.segments[index];
        if (IsBeatHold(segment.framesPerTick)) {
            continue;
        }

        const uint64 limit = index + 1 < timeline.segmentCount
                                 ? timeline.segments[index + 1].startFrame
                                 : BeatTimelineNoFrame;
        const uint64 frame = BeatFrameAtTicks(TempoOf(segment), ticks);
        if (frame < limit) {
            out = frame < fromFrame ? fromFrame : frame;
            return true;
        }
    }

    return false;
}

bool BeatTimelineNextBoundary(const BeatTimeline& timeline, const BeatBoundary& boundary,
                              uint64 fromFrame, uint64& out) noexcept {
    if (timeline.segmentCount == 0 || timeline.sectionCount == 0) {
        return false;
    }

    // 경계는 tick 영역에서 센다(tempo 구간은 tick 흐름을 바꾸지 않으므로 tick → frame 변환만 한다).
    uint64 from =
        fromFrame < timeline.segments[0].startFrame ? timeline.segments[0].startFrame : fromFrame;
    BeatBoundary remaining = boundary;
    for (uint32 attempt = 0; attempt <= MaxBeatTimelineSegments + MaxBeatTimelineSections;
         ++attempt) {
        uint32 index = BeatTimelineSegmentAt(timeline, from);
        // 멈춤 구간이면 다음 실행 구간 시작에서 찾는다.
        while (index < timeline.segmentCount &&
               IsBeatHold(timeline.segments[index].framesPerTick)) {
            ++index;
        }

        if (index == timeline.segmentCount) {
            return false;
        }

        const BeatTimelineSegment& segment = timeline.segments[index];
        from = from < segment.startFrame ? segment.startFrame : from;
        const bool transportZero = segment.transportStart && from == segment.startFrame;
        const double ticks = BeatTimelineTicksAt(timeline, from);
        const double search =
            transportZero ? ticks : ticks - BeatTimelineHalfFrame / segment.framesPerTick;

        // 이 transport 안의 다음 박자표 구간(기준 tick)과 다음 transport 재설정 frame이 경계다.
        uint64 resetFrame = BeatTimelineNoFrame;
        for (uint32 other = index + 1; other < timeline.segmentCount; ++other) {
            if (timeline.segments[other].transportStart &&
                timeline.segments[other].startFrame > from) {
                resetFrame = timeline.segments[other].startFrame;
                break;
            }
        }

        const BeatTimelineSection& section = BeatTimelineSectionAt(timeline, from);
        const BeatTimelineSection* nextSection = nullptr;
        for (uint32 other = 0; other < timeline.sectionCount; ++other) {
            const BeatTimelineSection& candidate = timeline.sections[other];
            if (candidate.startFrame > from && candidate.startFrame < resetFrame &&
                (nextSection == nullptr || candidate.startFrame < nextSection->startFrame)) {
                nextSection = &candidate;
            }
        }

        const double target = NextBoundaryTicks(section.info, remaining, search, transportZero);
        if (nextSection != nullptr &&
            target >= nextSection->info.anchorTicks - BeatTimelineSectionEpsilon) {
            // 박자표 구간을 넘는다: 새 박자표에서 기준점(bar 시작)을 첫 격자점으로 포함해 다시
            // 센다. CurrentTimeRelative는 옛 박자표에서 기준점 앞까지 지난 경계 수만큼 multiplier를
            // 줄인다(BarRelative·TransportRelative는 위치가 절대라 그대로).
            if (remaining.reference == BeatReference::CurrentTimeRelative) {
                BeatBoundary single = remaining;
                single.multiplier = 1.0f;
                double cursor = search;
                bool zero = transportZero;
                float passed = 0.0f;
                for (float step = 0.0f; step + 1.0f < remaining.multiplier; step += 1.0f) {
                    const double point = NextBoundaryTicks(section.info, single, cursor, zero);
                    if (point >= nextSection->info.anchorTicks - BeatTimelineSectionEpsilon) {
                        break;
                    }

                    passed += 1.0f;
                    cursor = point;
                    zero = false;
                }

                remaining.multiplier -= passed;
            }

            remaining.fireOnClockStart = false;
            from = nextSection->startFrame;
            continue;
        }

        uint64 frame = 0;
        if (!BeatTimelineFrameAtTicks(timeline, target, from, frame)) {
            return false;
        }

        if (frame >= resetFrame) {
            // transport 재설정을 넘는다: 그 frame에서 다시 센다.
            from = resetFrame;
            continue;
        }

        out = frame;
        return true;
    }

    return false;
}

BeatTransport BeatTimelineTransportAt(const BeatTimeline& timeline, uint64 frame) noexcept {
    if (timeline.sectionCount == 0) {
        return BeatTransport{};
    }

    return BeatTransportAt(BeatTimelineSectionAt(timeline, frame).info,
                           BeatTimelineTicksAt(timeline, frame));
}

} // namespace rocks::audio
