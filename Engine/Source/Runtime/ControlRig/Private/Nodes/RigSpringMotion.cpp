#include "RigSpringMotion.h"

#include "RigNumbers.h"

#include <Core/Math/MathUtility.h>

namespace rocks::rig_nodes {

RigSpringMotion::RigSpringMotion(double strength, double damping) noexcept
    : frequency_(math::Max(strength, 0.0) * math::TwoPi<double>),
      damping_(math::Max(damping, 0.0)) {
}

void RigSpringMotion::Advance(Vec3d& place, Vec3d& velocity, const Vec3d& target,
                              const Vec3d& force, const Vec3d& targetVelocity,
                              double seconds) const noexcept {
    if (frequency_ < NearlyZeroNumber) {
        // 당기는 힘이 없으면 감쇠도 없다.
        place += velocity * seconds + force * (0.5 * seconds * seconds);
        velocity += force * seconds;
        return;
    }

    // 힘과 목표의 속도는 멈출 자리를 옮긴다.
    const double square = frequency_ * frequency_;
    const Vec3d rest = target + force / square + targetVelocity * (2.0 * damping_ / frequency_);
    const Vec3d start = place - rest;
    // 자리는 start × even + (velocity + decay × start) × odd다. 감쇠가 세면 두 지수로, 약하면
    // 떨림으로 나뉜다.
    const double decay = damping_ * frequency_;
    double even = 0.0;
    double odd = 0.0;
    if (damping_ > 1.0) {
        const double spread = frequency_ * math::Sqrt((damping_ - 1.0) * (damping_ + 1.0));
        // 감쇠가 아주 세면 decay − spread가 자리를 잃는다.
        const double slow = platform::PlatformMath::Exp(-square / (decay + spread) * seconds);
        const double fast = platform::PlatformMath::Exp(-(decay + spread) * seconds);
        even = (slow + fast) * 0.5;
        odd = spread * seconds > NearlyZeroNumber ? (slow - fast) / (2.0 * spread) : slow * seconds;
    } else {
        const double turn = frequency_ * math::Sqrt((1.0 - damping_) * (1.0 + damping_));
        const double fade = platform::PlatformMath::Exp(-decay * seconds);
        even = fade * math::Cos(turn * seconds);
        odd = turn * seconds > NearlyZeroNumber ? fade * math::Sin(turn * seconds) / turn
                                                : fade * seconds;
    }

    const Vec3d speed = velocity;
    place = rest + start * even + (speed + start * decay) * odd;
    velocity = speed * even - (speed * decay + start * square) * odd;
}

} // namespace rocks::rig_nodes
