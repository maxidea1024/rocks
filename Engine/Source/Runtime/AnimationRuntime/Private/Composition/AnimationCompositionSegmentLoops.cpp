#include "AnimationCompositionSegmentLoops.h"

#include <Core/Math/MathUtility.h>

namespace rocks::animation_composition_detail {

double AnimationCompositionSegmentLoops::Start(uint32 loop) const noexcept {
    return segment_.start + loopTime_ * static_cast<double>(loop);
}

double AnimationCompositionSegmentLoops::End(uint32 loop) const noexcept {
    return loop + 1 == segment_.loopCount ? segment_.start + segment_.length : Start(loop + 1);
}

uint32 AnimationCompositionSegmentLoops::Near(double position) const noexcept {
    const double last = static_cast<double>(segment_.loopCount - 1);
    const double loop = math::Floor((position - segment_.start) / loopTime_);
    return static_cast<uint32>(math::Clamp(loop, 0.0, last));
}

uint32 AnimationCompositionSegmentLoops::First(double low) const noexcept {
    const uint32 loop = Near(low);
    return loop > 0 ? loop - 1 : loop;
}

uint32 AnimationCompositionSegmentLoops::Last(double high) const noexcept {
    const uint32 loop = Near(high);
    return loop + 1 < segment_.loopCount ? loop + 1 : loop;
}

double AnimationCompositionSegmentLoops::ClipTime(uint32 loop, double position) const noexcept {
    if (position >= End(loop)) {
        return ExitTime();
    }

    return math::Clamp(EntryTime() + (position - Start(loop)) * segment_.rate,
                       static_cast<double>(segment_.clipStartTime),
                       static_cast<double>(segment_.clipEndTime));
}

double AnimationCompositionSegmentLoops::Position(uint32 loop, double clipTime) const noexcept {
    if (clipTime == ExitTime()) {
        return End(loop);
    }

    return Start(loop) + (clipTime - EntryTime()) / segment_.rate;
}

double AnimationCompositionSegmentLoops::EntryTime() const noexcept {
    return static_cast<double>(segment_.rate > 0.0 ? segment_.clipStartTime : segment_.clipEndTime);
}

double AnimationCompositionSegmentLoops::ExitTime() const noexcept {
    return static_cast<double>(segment_.rate > 0.0 ? segment_.clipEndTime : segment_.clipStartTime);
}

} // namespace rocks::animation_composition_detail
