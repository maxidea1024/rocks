#include "AnimationBlendDamping.h"

#include <Core/Math/MathUtility.h>

namespace rocks::animation_blend_detail {
namespace {

// 자연 상수 e다(UE UE_EULERS_NUMBER).
constexpr double EulersNumber = 2.71828182845904523536;
// 이 값 이하의 속도와 완화 시간은 0으로 본다(UE FLT_EPSILON).
constexpr double InvertSmoothingEpsilon = 1.192092896e-7;

// 1 ÷ exp(x)의 근사다(UE FMath::InvExpApprox와 같은 계수). x는 0 이상이다. UE와 비교할 때 식의
// 차이가 섞이지 않게 정확한 지수를 쓰지 않는다.
double InverseExponential(double x) noexcept {
    constexpr double A = 1.00746054;
    constexpr double B = 0.45053901;
    constexpr double C = 0.25724632;
    return 1.0 / (1.0 + A * x + B * x * x + C * x * x * x);
}

// 감쇠 비율이 1보다 큰 스프링이다. 두 지수의 합으로 다가간다.
DampedValue SmoothOverdamped(double error, double rate, double target, double deltaSeconds,
                             double frequency, double dampingRatio) noexcept {
    const double root = math::Sqrt(dampingRatio * dampingRatio - 1.0);
    const double damped = frequency * root;
    // 느린 쪽의 계수는 frequency × (dampingRatio − root)다. 비율이 아주 크면 뺄셈이 0이 되므로
    // 분모를 유리화한 식을 쓴다.
    const double slow = frequency / (dampingRatio + root);
    const double fast = damped + dampingRatio * frequency;
    const double fastPart = -(rate + slow * error) / (2.0 * damped);
    const double slowPart = error - fastPart;
    const double slowDecay = InverseExponential(slow * deltaSeconds);
    const double fastDecay = InverseExponential(fast * deltaSeconds);
    return {target + slowDecay * slowPart + fastDecay * fastPart,
            -(slowDecay * slowPart * slow + fastDecay * fastPart * fast)};
}

// 감쇠 비율이 1보다 작은 스프링이다. 목표를 지나쳤다 돌아온다.
DampedValue SmoothUnderdamped(double error, double rate, double target, double deltaSeconds,
                              double frequency, double dampingRatio) noexcept {
    const double damped = frequency * math::Sqrt(1.0 - dampingRatio * dampingRatio);
    const double sinePart = (rate + error * (dampingRatio * frequency)) / damped;
    double sine = 0.0;
    double cosine = 0.0;
    math::SinCos(damped * deltaSeconds, sine, cosine);
    const double decay = InverseExponential(dampingRatio * frequency * deltaSeconds);
    const double offset = decay * (error * cosine + sinePart * sine);
    return {target + offset, -offset * dampingRatio * frequency +
                                 decay * damped * (sinePart * cosine - error * sine)};
}

} // namespace

double InvertSmoothing(double value) noexcept {
    return value > InvertSmoothingEpsilon ? 1.0 / (EulersNumber * value) : 0.0;
}

double SmoothExponentially(double from, double target, double deltaSeconds,
                           double smoothingTime) noexcept {
    if (smoothingTime <= math::KindaSmallNumber<double>) {
        return target;
    }

    return target + (from - target) * InverseExponential(deltaSeconds / smoothingTime);
}

DampedValue SmoothCritically(DampedValue from, double target, double deltaSeconds,
                             double smoothingTime) noexcept {
    if (smoothingTime <= math::KindaSmallNumber<double>) {
        return {target, 0.0};
    }

    const double frequency = 2.0 / smoothingTime;
    const double decay = InverseExponential(frequency * deltaSeconds);
    const double error = from.value - target;
    const double step = (from.rate + error * frequency) * deltaSeconds;
    return {target + (error + step) * decay, (from.rate - step * frequency) * decay};
}

DampedValue SmoothWithSpring(DampedValue from, double target, double deltaSeconds,
                             double smoothingTime, double dampingRatio) noexcept {
    if (smoothingTime < math::SmallNumber<double>) {
        return {target, 0.0};
    }

    const double frequency = 2.0 / smoothingTime;
    const double error = from.value - target;
    if (dampingRatio > 1.0) {
        return SmoothOverdamped(error, from.rate, target, deltaSeconds, frequency, dampingRatio);
    }

    if (dampingRatio < 1.0) {
        return SmoothUnderdamped(error, from.rate, target, deltaSeconds, frequency, dampingRatio);
    }

    const double slope = from.rate + error * frequency;
    const double decay = InverseExponential(frequency * deltaSeconds);
    return {target + (error + slope * deltaSeconds) * decay,
            (slope - error * frequency - slope * (frequency * deltaSeconds)) * decay};
}

} // namespace rocks::animation_blend_detail
