#include <AnimationRuntime/InertialOffset.h>
#include <Core/Math/MathUtility.h>

namespace rocks {

float EvaluateInertialOffset(float offset, float speed, float time, float duration) noexcept {
    // 이만큼 남으면 끝난 것으로 본다(UE INERTIALIZATION_TIME_EPSILON). 다섯 번 곱해도 정규 float라
    // 아래의 나눗셈이 안전하다.
    constexpr float TimeEpsilon = 1.0e-7f;
    // 이보다 느리게 줄면 0을 지나칠 수 없다(UE UE_KINDA_SMALL_NUMBER).
    constexpr float MinClosingSpeed = 1.0e-4f;
    if (!math::IsFinite(offset) || !math::IsFinite(speed) || !math::IsFinite(time) ||
        !math::IsFinite(duration)) {
        return 0.0f;
    }

    // 0보다 크다고 놓고 풀고 부호를 되돌린다.
    const float sign = offset < 0.0f ? -1.0f : 1.0f;
    const float x0 = offset * sign;
    const float v0 = math::Min(speed * sign, 0.0f);
    const float t = math::Max(time, 0.0f);
    // 속도의 사중근이 끝에 오는 시간이다. 그보다 늦게 끝내면 0을 지나친다.
    const float t1 = v0 < -MinClosingSpeed ? math::Min(duration, -5.0f * x0 / v0) : duration;
    if (t >= t1 - TimeEpsilon) {
        return 0.0f;
    }

    const float t1Squared = t1 * t1;
    const float t1Cubed = t1Squared * t1;
    // 처음 가속도는 0이 좋지만, 빠르게 줄고 있었으면 끝에서 jerk가 0이 되는 값이 필요하다.
    const float a0 = math::Max(0.0f, (-8.0f * t1 * v0 - 20.0f * x0) / t1Squared);
    const float acceleration = a0 * t1Squared;
    const float velocity = t1 * v0;
    const float a = -0.5f * (acceleration + 6.0f * velocity + 12.0f * x0) / (t1Cubed * t1Squared);
    const float b = 0.5f * (3.0f * acceleration + 16.0f * velocity + 30.0f * x0) / (t1Cubed * t1);
    const float c = -0.5f * (3.0f * acceleration + 12.0f * velocity + 20.0f * x0) / t1Cubed;
    const float d = 0.5f * a0;
    return sign * (((((a * t + b) * t + c) * t + d) * t + v0) * t + x0);
}

} // namespace rocks
