#pragma once

#include <Core/Math/Vector3.h>

// 목표로 당기는 스프링의 식이다(Docs/Design/ControlRig 14.3절).
namespace rocks::rig_nodes {

struct RigSpringMotion {
    // strength는 감쇠가 없을 때 1초에 떠는 수다. damping이 1이면 넘지 않고 가장 빨리 닿는다. 음수는
    // 0으로 본다.
    RigSpringMotion(double strength, double damping) noexcept;

    // seconds만큼 뒤의 자리와 속도다. 걸음을 나누지 않고 식으로 풀어, 아무리 세거나 긴 시간이어도
    // 튀지 않는다. force는 가속도이고, targetVelocity는 목표가 움직이는 속도다.
    void Advance(Vec3d& place, Vec3d& velocity, const Vec3d& target, const Vec3d& force,
                 const Vec3d& targetVelocity, double seconds) const noexcept;

private:
    // 라디안으로 잰 1초의 떨림이다.
    double frequency_;
    double damping_;
};

} // namespace rocks::rig_nodes
