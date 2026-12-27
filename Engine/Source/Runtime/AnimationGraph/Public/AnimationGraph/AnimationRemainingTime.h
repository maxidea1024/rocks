#pragma once

#include <Base/Types.h>
#include <Platform/PlatformMath.h>

namespace rocks {

// 재생 하나가 끝날 때까지 남은 것이다(Docs/Design/AnimationGraph 16.8절). 기본값은 끝나지 않는
// 재생이다.
struct AnimationRemainingTime {
    // 지금 속도로 걸릴 시간(초)이다. 끝나지 않으면 무한대다.
    double seconds = platform::PlatformMath::Infinity<double>();
    // 남은 거리를 길이로 나눈 값이다(0에서 1).
    float fraction = 1.0f;
    // 마지막 진행에서 끝을 넘어 처음으로 돌아왔는지다.
    bool passedEnd = false;

    // 위치(0에서 1)가 1초에 speed만큼 가는 재생이다. 음수면 처음으로 간다. loops는 마지막 진행에서
    // 끝을 넘은 횟수다.
    static AnimationRemainingTime At(double position, double speed, int32 loops) noexcept {
        AnimationRemainingTime remaining;
        remaining.passedEnd = loops != 0;
        if (speed == 0.0) {
            return remaining;
        }

        const double distance = speed > 0.0 ? 1.0 - position : position;
        remaining.seconds = distance / (speed > 0.0 ? speed : -speed);
        remaining.fraction = static_cast<float>(distance);
        return remaining;
    }
};

} // namespace rocks
