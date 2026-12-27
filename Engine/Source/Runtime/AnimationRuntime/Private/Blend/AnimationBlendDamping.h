#pragma once

// 애니메이션 블렌드의 완화 식이다(Docs/Design/AnimationBlend 5장). UE FMath의 식을 double로 옮겼다.
// 저장된 값에 상한이 없어 각진동수와 그 제곱이 float를 넘을 수 있기 때문이다.
namespace rocks::animation_blend_detail {

// 이 시간 이하의 진행으로는 완화를 시작하지 않는다(UE UE_KINDA_SMALL_NUMBER). 입력 완화와 가중
// 완화가 같은 진행에서 시작해야 하므로 함께 쓴다.
inline constexpr double SmoothingMinDeltaSeconds = 1.0e-4;

// 완화하는 값과 그 속도(1초의 변화량)다.
struct DampedValue {
    double value = 0.0;
    double rate = 0.0;
};

// 가중의 속도(1초의 변화량)와 완화 시간을 서로 바꾼다. 같은 식이라 한 함수로 쓴다. 0에 가까운 값은
// "바로 바꾼다"라서 0이다(UE SmoothingTimeFromSpeed, SpeedFromSmoothingTime).
double InvertSmoothing(double value) noexcept;

// from에서 target으로 지수로 다가간다(UE ExponentialSmoothingApprox).
double SmoothExponentially(double from, double target, double deltaSeconds,
                           double smoothingTime) noexcept;

// from에서 target으로 임계 감쇠 스프링으로 다가간다(UE CriticallyDampedSmoothing).
DampedValue SmoothCritically(DampedValue from, double target, double deltaSeconds,
                             double smoothingTime) noexcept;

// from에서 target으로 감쇠 스프링으로 다가간다(UE SpringDamperSmoothing). deltaSeconds는 양수다.
DampedValue SmoothWithSpring(DampedValue from, double target, double deltaSeconds,
                             double smoothingTime, double dampingRatio) noexcept;

} // namespace rocks::animation_blend_detail
