#pragma once

#include <AnimationRuntime/Composition/AnimationCompositionEventHit.h>

namespace rocks::animation_composition_detail {

// 한 위치에서 일어나는 일의 차례다. 시간을 그 위치에서 나눠도 차례가 같다.
enum class AnimationCompositionHitOrder : uint8 {
    // 그 위치에 닿으면 난다.
    Reach,
    // 세그먼트나 반복이 구간 이벤트의 중간에서 끝나거나 시작한다.
    Cut,
    // 그 위치를 막 지나면 난다(AnimationCompositionEventHit::afterPosition).
    Leave
};

// 이벤트의 시작이나 끝이 일어나는 자리다. 즉시 이벤트를 부르는 쪽(Docs/Design/AnimationComposition
// 8.2절)과 타이밍의 번호를 구하는 쪽(13.16.5절)이 함께 쓴다.
struct AnimationCompositionHitPoint {
    float position = 0.0f;
    AnimationCompositionHitOrder order = AnimationCompositionHitOrder::Reach;

    bool operator==(const AnimationCompositionHitPoint&) const noexcept = default;

    // 진행 방향에서 other보다 먼저 닿는지다.
    bool IsBefore(const AnimationCompositionHitPoint& other, bool forward) const noexcept {
        return position == other.position ? order < other.order
                                          : forward == (position < other.position);
    }
};

inline AnimationCompositionHitPoint
AnimationCompositionBeginPoint(const AnimationCompositionEventHit& hit) noexcept {
    AnimationCompositionHitPoint point;
    point.position = hit.position;
    if (hit.inProgress) {
        point.order = AnimationCompositionHitOrder::Cut;
    } else if (hit.afterPosition) {
        point.order = AnimationCompositionHitOrder::Leave;
    }

    return point;
}

// 끝에 닿지 못했으면 세그먼트나 반복이 구간을 자른 자리다.
inline AnimationCompositionHitPoint
AnimationCompositionEndPoint(const AnimationCompositionEventHit& hit) noexcept {
    AnimationCompositionHitPoint point;
    point.position = hit.endPosition;
    if (!hit.reachedEnd) {
        point.order = AnimationCompositionHitOrder::Cut;
    } else if (hit.endAfterPosition) {
        point.order = AnimationCompositionHitOrder::Leave;
    }

    return point;
}

// 구간 이벤트의 앞 조각이 end에서 끝날 때, begin에서 시작하는 같은 이벤트의 조각이 그것에 이어진
// 것인지다. reachedEnd는 앞 조각이 이벤트의 끝에 닿았는지다. 겹쳤거나, 잘린 자리에서 다음 반복이
// 구간의 중간부터 시작하면 이어진 것이다.
inline bool ContinuesAnimationCompositionHit(const AnimationCompositionHitPoint& begin,
                                             const AnimationCompositionHitPoint& end,
                                             bool reachedEnd, bool forward) noexcept {
    return (!reachedEnd && begin == end) || begin.IsBefore(end, forward);
}

} // namespace rocks::animation_composition_detail
