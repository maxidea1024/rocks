#pragma once

#include <Core/Math/Transform.h>
#include <Core/Math/Vector3.h>
#include <Core/Optional.h>
#include <PoseRetarget/SpeedPlantGoalStepSettings.h>

namespace rocks {

// 고정하거나 풀리는 목표 하나의 기억이다(Docs/Design/PoseRetarget 4.2절 — UE
// FSpeedPlantingGoalState). 자리는 모두 이번 프레임의 component 공간이다.
class PlantedGoal {
public:
    void Forget() noexcept {
        *this = {};
    }

    // 기억이 없으면 거짓이고, 그때는 목표를 바꾸지 않는다.
    bool IsStarted() const noexcept {
        return isStarted_;
    }

    // 앞 프레임의 component 공간에 적은 기억을 이번 공간으로 옮긴다. 회전과 이동만 쓴다.
    void Carry(const Transform3d& motion) noexcept;

    // deltaSeconds(0보다 크다)만큼 나아간다. speed가 비어 있으면 커브가 없는 것이다.
    void Advance(const SpeedPlantGoalStepSettings& settings, const Vec3d& goal,
                 Optional<double> speed, double deltaSeconds) noexcept;

    // 목표를 놓을 자리와, 거기로 섞는 정도(0–1)다.
    const Vec3d& Position() const noexcept {
        return position_;
    }

    double Weight() const noexcept {
        return weight_;
    }

private:
    void Spring(double strength, const Vec3d& destination, double deltaSeconds) noexcept;
    void MoveTowards(const SpeedPlantGoalStepSettings& settings, const Vec3d& destination,
                     const Vec3d& goalVelocity, double deltaSeconds) noexcept;

    bool isStarted_ = false;
    bool isPlanted_ = false;
    // 갈 곳에 붙어 있는지다(MoveTowards).
    bool isTracking_ = true;
    Vec3d position_ = Vec3d::Zero();
    Vec3d plant_ = Vec3d::Zero();
    Vec3d lastGoal_ = Vec3d::Zero();
    // 스프링의 속도다(cm/s).
    Vec3d velocity_ = Vec3d::Zero();
    // 풀린 뒤 따라잡으며 가속한 시간이다(초).
    double accelerated_ = 0.0;
    double weight_ = 0.0;
};

} // namespace rocks
