#include "TrackSnap.h"

#include <Core/Math/MathUtility.h>
#include <ToolElements/Time/TimeScale.h>

namespace rocks::ui {

namespace {

// 프레임 위에 있는 후보가 셈의 오차로 지지 않게 하는 여유(초)다.
constexpr double FrameTieTolerance = 1.0e-9;

} // namespace

Optional<TrackSnap> FindTrackSnap(Span<const TrackSnapTime> times, const TrackItemPlace& start,
                                  TrackItemPart part, double seconds, double reach,
                                  const TimeScale& scale) noexcept {
    const bool isTrim = part == TrackItemPart::Start || part == TrackItemPart::End;
    const double shortest = scale.Format().ShortestStep();
    Optional<TrackSnap> found;
    double nearest = reach;
    // 프레임에도 맞추면 둘 가운데 가까운 쪽이다. 프레임은 끄는 끝(몸이면 시작)을 맞춘다.
    const double dragged = (part == TrackItemPart::End ? start.end : start.start) + seconds;
    const double toFrame = math::Abs(scale.Snap(dragged) - dragged);
    const bool usesFrames = scale.WholeFrames() && scale.Format().rate.HasValue();
    const auto visit = [&](double edge, bool isEnd) noexcept {
        for (const TrackSnapTime& candidate : times) {
            const double distance = math::Abs(candidate.time - (edge + seconds));
            // 비유한 시간은 여기서 빠진다.
            if (!(distance < nearest) || (usesFrames && distance > toFrame + FrameTieTolerance)) {
                continue;
            }

            const bool isTooShort =
                isTrim && (part == TrackItemPart::Start ? candidate.time > start.end - shortest
                                                        : candidate.time < start.start + shortest);
            if (!isTooShort) {
                nearest = distance;
                found = TrackSnap{candidate.time - edge, candidate.time, isEnd};
            }
        }
    };
    if (part != TrackItemPart::End) {
        visit(start.start, false);
    }

    if (part == TrackItemPart::End || (!isTrim && start.end != start.start)) {
        visit(start.end, true);
    }

    return found;
}

} // namespace rocks::ui
