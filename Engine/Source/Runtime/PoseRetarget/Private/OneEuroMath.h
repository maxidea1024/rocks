#pragma once

#include <Core/Math/MathUtility.h>

// One-Euro 필터들이 함께 쓰는 계산이다(Docs/Design/PoseRetarget 4.2절).
namespace rocks::one_euro {

// 한 프레임으로 보는 시간의 범위다(초). 멈칫한 프레임에서 속도가 튀지 않게 한다.
inline constexpr double ShortestFrame = 1.0 / 240.0;
inline constexpr double LongestFrame = 1.0 / 15.0;

inline double FrameOf(double deltaSeconds) noexcept {
    return math::Clamp(deltaSeconds, ShortestFrame, LongestFrame);
}

// 이 프레임률로 볼 수 있는 가장 빠른 진동수(나이퀴스트)를 넘지 않게 한다.
inline double LimitFrequency(double frequency, double frame) noexcept {
    return math::Min(frequency, 0.5 / frame);
}

// 저역 통과 필터가 한 프레임에 새 값으로 가는 정도다(0–1).
inline double LowPassWeight(double frequency, double frame) noexcept {
    const double weight = math::TwoPi<double> * frequency * frame;
    return weight / (1.0 + weight);
}

} // namespace rocks::one_euro
