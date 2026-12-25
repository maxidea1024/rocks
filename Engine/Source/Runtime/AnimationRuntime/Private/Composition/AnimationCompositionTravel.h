#pragma once

#include <Base/Types.h>

namespace rocks::animation_composition_detail {

// 이벤트가 타임라인 위치의 어느 쪽에 놓였는지다(Docs/Design/AnimationComposition 8.1절). UE가
// 시간을 0.0001초 옮겨서 하는 일을 옮기지 않고 한다.
enum class AnimationCompositionPointSide : uint8 {
    JustBefore,
    At,
    JustAfter
};

// 타임라인 위의 점이다.
struct AnimationCompositionPoint {
    float position = 0.0f;
    AnimationCompositionPointSide side = AnimationCompositionPointSide::At;
};

// 타임라인을 begin에서 end까지 이어서 지나가는 이동이다. begin > end면 역방향이다.
//
// 지나간 점은 begin을 빼고 end를 넣어 센다. 그래서 이동을 어디에서 나눠도 점 하나는 정확히 한
// 조각에만 속한다.
struct AnimationCompositionTravel {
    float begin = 0.0f;
    float end = 0.0f;

    bool IsForward() const noexcept {
        return begin <= end;
    }

    // begin에서 볼 때 아직 지나지 않은 점인지다.
    bool IsAhead(const AnimationCompositionPoint& point) const noexcept {
        return IsForward() ? !IsAtOrBelow(point, begin) : IsBelow(point, begin);
    }

    // end에 왔을 때 지났거나 닿은 점인지다.
    bool IsReached(const AnimationCompositionPoint& point) const noexcept {
        return IsForward() ? IsAtOrBelow(point, end) : !IsBelow(point, end);
    }

    // point.position에 닿은 채로 끝난 이동에는 들지 않고 다음 이동에 드는 점인지다.
    bool IsAfterPosition(const AnimationCompositionPoint& point) const noexcept {
        return point.side == (IsForward() ? AnimationCompositionPointSide::JustAfter
                                          : AnimationCompositionPointSide::JustBefore);
    }

private:
    static bool IsAtOrBelow(const AnimationCompositionPoint& point, float position) noexcept {
        return point.position < position ||
               (point.position == position &&
                point.side != AnimationCompositionPointSide::JustAfter);
    }

    static bool IsBelow(const AnimationCompositionPoint& point, float position) noexcept {
        return point.position < position ||
               (point.position == position &&
                point.side == AnimationCompositionPointSide::JustBefore);
    }
};

} // namespace rocks::animation_composition_detail
