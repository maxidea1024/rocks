#pragma once

#include <Core/Math/Quaternion.h>
#include <Core/Math/Transform.h>
#include <Core/Math/Vector3.h>
#include <Core/Optional.h>
#include <PoseRetarget/SpeedPlantGoalStepSettings.h>

namespace rocks {

// 고정하거나 풀리는 목표 하나의 기억이다(Docs/Design/PoseRetarget 4.2절 — UE
// FSpeedPlantingGoalState). 자리는 모두 이번 프레임의 component 공간이다. 고정한 동안은 땅에 붙어
// 있고, 놓은 뒤에는 목표처럼 메시와 함께 움직인다.
class ROCKS_POSERETARGET_API PlantedGoal {
public:
    void Forget() noexcept {
        *this = {};
    }

    // 기억이 없으면 거짓이고, 그때는 목표를 바꾸지 않는다.
    bool IsStarted() const noexcept {
        return isStarted_;
    }

    // 지금 땅의 한자리에 붙들고 있는지다.
    bool IsPlanted() const noexcept {
        return isStarted_ && isPlanted_;
    }

    // 이번 프레임에서 보는 것이다.
    struct Input {
        // 목표의 자리와 회전이다.
        const Vec3d& position;
        const Quatd& rotation;
        // 원본의 발의 속도다(cm/s). 비어 있거나 음수면 커브가 없는 것이다.
        Optional<double> speed;
        // 앞 프레임의 component 공간에 적은 자리를 이번 공간으로 옮긴다. 회전과 이동만 쓴다.
        const Transform3d& motion;
        // 0보다 크다.
        double deltaSeconds = 0.0;
    };

    void Advance(const SpeedPlantGoalStepSettings& settings, const Input& input) noexcept;

    // 목표를 놓을 자리와, 거기로 섞는 정도(0–1)다.
    const Vec3d& Position() const noexcept {
        return position_;
    }

    double Weight() const noexcept {
        return weight_;
    }

private:
    bool CanPlant(const SpeedPlantGoalStepSettings& settings, const Input& input) const noexcept;
    void Spring(double strength, const Vec3d& destination, double deltaSeconds) noexcept;
    void MoveTowards(const SpeedPlantGoalStepSettings& settings, const Vec3d& destination,
                     const Vec3d& goalVelocity, double deltaSeconds) noexcept;

    bool isStarted_ = false;
    bool isPlanted_ = false;
    // 발이 멈춰 있는데도 목표가 너무 멀어져 놓았는지다.
    bool isPulledAway_ = false;
    // 갈 곳에 붙어 있는지다(MoveTowards). 스프링으로 도는 동안은 거짓이다.
    bool isTracking_ = true;
    Vec3d position_ = Vec3d::Zero();
    // 고정한 자리와, 그때의 목표의 회전이다.
    Vec3d plant_ = Vec3d::Zero();
    Quatd plantRotation_ = Quatd::Identity();
    Vec3d lastGoal_ = Vec3d::Zero();
    // 발의 속도다(cm/s). 고정한 동안은 땅에서, 놓은 뒤에는 component 공간에서 본 것이다. 스프링이
    // 쓴다.
    Vec3d velocity_ = Vec3d::Zero();
    // 풀린 뒤 따라잡으며 가속한 시간이다(초).
    double accelerated_ = 0.0;
    double weight_ = 0.0;
};

} // namespace rocks
