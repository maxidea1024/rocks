#include <AnimationGraph/AnimationSyncPoint.h>

namespace rocks {

bool AnimationSyncPoint::IsBetween(Name before, Name after, bool ordered) const noexcept {
    if (!usesMarkers) {
        return false;
    }

    return (previous == before && next == after) ||
           (!ordered && previous == after && next == before);
}

bool AnimationSyncPoint::HasPassed(Name marker) const noexcept {
    for (const Name& name : passed) {
        if (name == marker) {
            return true;
        }
    }

    return false;
}

Optional<float> AnimationSyncPoint::SecondsTo(Name marker) const noexcept {
    if (!usesMarkers || marker.IsNone()) {
        return Optional<float>();
    }

    const bool isPrevious = previous == marker;
    const bool isNext = next == marker;
    if (isPrevious && (!isNext || -previousSeconds <= nextSeconds)) {
        return Optional<float>(previousSeconds);
    }

    return isNext ? Optional<float>(nextSeconds) : Optional<float>();
}

} // namespace rocks
