#include "PlantedGoal.h"

#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>
#include <Platform/PlatformMath.h>

namespace rocks {

namespace {

// 커브가 사라졌을 때 효과를 없애고, 돌아왔을 때 되돌리는 시간이다(초).
constexpr double PlantFadeSeconds = 0.2;
// 갈 곳에 이만큼 가까우면 붙는다(cm).
constexpr double PlantArrivalDistance = 0.1;
constexpr double PlantMinimumDirection = 1.0e-4;
constexpr double PlantSecondsPerMillisecond = 1.0e-3;

} // namespace

void PlantedGoal::Carry(const Transform3d& motion) noexcept {
    for (Vec3d* const position : {&position_, &plant_, &lastGoal_}) {
        *position = motion.rotation.RotateVector(*position) + motion.translation;
    }

    velocity_ = motion.rotation.RotateVector(velocity_);
}

void PlantedGoal::Advance(const SpeedPlantGoalStepSettings& settings, const Vec3d& goal,
                          Optional<double> speed, double deltaSeconds) noexcept {
    const bool hasSpeed = speed.HasValue() && speed.Value() >= 0.0;
    if (!isStarted_) {
        if (!hasSpeed) {
            return;
        }

        isStarted_ = true;
        position_ = goal;
        lastGoal_ = goal;
        weight_ = 1.0;
    }

    weight_ = math::Clamp(weight_ + (hasSpeed ? deltaSeconds : -deltaSeconds) / PlantFadeSeconds,
                          0.0, 1.0);
    if (weight_ <= 0.0) {
        Forget();
        return;
    }

    const bool wasPlanted = isPlanted_;
    isPlanted_ = hasSpeed && speed.Value() < static_cast<double>(settings.speedThreshold);
    if (isPlanted_ && !wasPlanted) {
        plant_ = goal;
    }

    if (wasPlanted && !isPlanted_) {
        isTracking_ = false;
    }

    const Vec3d destination = isPlanted_ ? plant_ : goal;
    if (settings.blendMethod == PlantBlendMethod::MoveTowards) {
        const Vec3d goalVelocity =
            isPlanted_ ? Vec3d::Zero() : (goal - lastGoal_) * (1.0 / deltaSeconds);
        MoveTowards(settings, destination, goalVelocity, deltaSeconds);
    } else {
        Spring(static_cast<double>(settings.springStrength), destination, deltaSeconds);
    }

    lastGoal_ = goal;
}

void PlantedGoal::Spring(double strength, const Vec3d& destination, double deltaSeconds) noexcept {
    const double frequency = math::TwoPi<double> * strength;
    const double decay = platform::PlatformMath::Exp(-frequency * deltaSeconds);
    const Vec3d error = position_ - destination;
    const Vec3d slope = velocity_ + error * frequency;
    position_ = destination + (error + slope * deltaSeconds) * decay;
    velocity_ = (velocity_ - slope * (frequency * deltaSeconds)) * decay;
}

void PlantedGoal::MoveTowards(const SpeedPlantGoalStepSettings& settings, const Vec3d& destination,
                              const Vec3d& goalVelocity, double deltaSeconds) noexcept {
    if (isTracking_) {
        position_ = destination;
        return;
    }

    const Vec3d remaining = destination - position_;
    const double distance = remaining.Length();
    accelerated_ += deltaSeconds;
    const double ramp = math::Min(accelerated_ / (static_cast<double>(settings.timeToMaxSpeedMs) *
                                                  PlantSecondsPerMillisecond),
                                  1.0);
    const double extra =
        math::Max(static_cast<double>(settings.maxBlendSpeed) - goalVelocity.Length(), 0.0);
    const double boost =
        math::Min(ramp * ramp * extra, distance * static_cast<double>(settings.arrivalSpeedGain));
    const Vec3d direction = remaining.NormalizedOr(Vec3d::Zero(), PlantMinimumDirection);
    const Vec3d move = (goalVelocity + direction * boost) * deltaSeconds;
    if (move.Length() >= distance || distance < PlantArrivalDistance) {
        position_ = destination;
        isTracking_ = true;
        accelerated_ = 0.0;
        return;
    }

    position_ += move;
}

} // namespace rocks
