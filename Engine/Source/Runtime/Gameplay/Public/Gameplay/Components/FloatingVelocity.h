#pragma once

#include <Core/Math/Vector3.h>

namespace rocks {

// 떠다니는 이동의 수치다. 기본값은 UE UFloatingPawnMovement의 것이다.
struct FloatingVelocityLimits {
    // cm/s다.
    double maxSpeed = 1200.0;
    // 입력 방향의 가속과 입력이 없을 때의 감속이다(cm/s², 절댓값을 쓴다).
    double acceleration = 4000.0;
    double deceleration = 8000.0;
    // 방향을 바꿀 때 속도 크기를 늘리지 않고 방향만 빨리 돌리는 배율이다.
    double turningBoost = 8.0;
};

// deltaSeconds 뒤의 속도다(UE UFloatingPawnMovement::ApplyControlInputToVelocity). input은 방향과
// 세기이고 길이가 1을 넘으면 1로 줄인다. 세기가 작으면 최고 속도도 그만큼 낮다. 방향을 돌리는
// 식도 세기만큼 속도를 줄이므로 약한 입력에서는 그보다 느리게 멈출 수 있다.
//
// 사용 예:
//   velocity = StepFloatingVelocity(velocity, stick, limits, deltaSeconds);
//   location = location + velocity * deltaSeconds;
ROCKS_GAMEPLAY_API Vec3d StepFloatingVelocity(const Vec3d& velocity, const Vec3d& input,
                                              const FloatingVelocityLimits& limits,
                                              double deltaSeconds) noexcept;

} // namespace rocks
