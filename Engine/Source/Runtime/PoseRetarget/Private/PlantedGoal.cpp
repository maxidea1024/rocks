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
// 너무 멀어져 놓은 발은 푸는 거리의 이만큼까지 따라잡아야 다시 고정한다(UE ReplantRadiusRatio).
constexpr double ReplantDistanceRatio = 0.35;

// 앞의 component 공간에 적은 자리를 이번 공간으로 옮긴다.
Vec3d CarriedBy(const Transform3d& motion, const Vec3d& position) noexcept {
    return motion.rotation.RotateVector(position) + motion.translation;
}

// 두 회전 사이를 위에서 보아 돈 각이다(라디안, 0 이상).
double YawBetween(const Quatd& from, const Quatd& to) noexcept {
    const Quatd turn = to * from.Conjugate();
    return 2.0 * math::Atan2(math::Abs(turn.z), math::Abs(turn.w));
}

} // namespace

// 발이 멈춰 있을 때 고정할지다. 앞에서 고정했으면 plant_는 이번 공간으로 옮긴 것이다.
bool PlantedGoal::CanPlant(const SpeedPlantGoalStepSettings& settings,
                           const Input& input) const noexcept {
    const double distance = static_cast<double>(settings.unplantDistance);
    if (isPlanted_) {
        const double angle = math::DegreesToRadians(static_cast<double>(settings.unplantAngle));
        return (distance <= 0.0 || Distance(plant_, input.position) <= distance) &&
               (angle <= 0.0 || YawBetween(plantRotation_, input.rotation) <= angle);
    }

    return !isPulledAway_ || distance <= 0.0 ||
           Distance(position_, input.position) <= distance * ReplantDistanceRatio;
}

void PlantedGoal::Advance(const SpeedPlantGoalStepSettings& settings, const Input& input) noexcept {
    const Vec3d& goal = input.position;
    const double deltaSeconds = input.deltaSeconds;
    const bool hasSpeed = input.speed.HasValue() && input.speed.Value() >= 0.0;
    const bool isStarting = !isStarted_;
    if (isStarting) {
        if (!hasSpeed) {
            return;
        }

        isStarted_ = true;
        position_ = goal;
        weight_ = 1.0;
    }

    weight_ = math::Clamp(weight_ + (hasSpeed ? deltaSeconds : -deltaSeconds) / PlantFadeSeconds,
                          0.0, 1.0);
    if (weight_ <= 0.0) {
        Forget();
        return;
    }

    const bool wasPlanted = isPlanted_;
    if (wasPlanted) {
        plant_ = CarriedBy(input.motion, plant_);
        plantRotation_ = input.motion.rotation * plantRotation_;
    }

    const bool isStill =
        hasSpeed && input.speed.Value() < static_cast<double>(settings.speedThreshold);
    isPlanted_ = isStill && CanPlant(settings, input);
    isPulledAway_ = isStill && !isPlanted_;
    // 시작한 자리는 이미 이번 공간의 것이다.
    const Vec3d carried = isStarting ? position_ : CarriedBy(input.motion, position_);
    // 땅에 붙은 점이 component 공간에서 움직이는 속도다. 고정하거나 놓을 때 속도를 이어 준다.
    const Vec3d ground = (carried - position_) * (1.0 / deltaSeconds);
    if (wasPlanted || isPlanted_) {
        velocity_ = input.motion.rotation.RotateVector(velocity_);
    }

    if (isPlanted_) {
        position_ = carried;
    }

    if (isPlanted_ && !wasPlanted) {
        plant_ = goal;
        plantRotation_ = input.rotation;
        velocity_ -= ground;
    }

    if (wasPlanted && !isPlanted_) {
        velocity_ += ground;
        isTracking_ = false;
    }

    // 이 뒤에 움직인 것이 이번 프레임의 발의 움직임이다.
    const Vec3d before = position_;
    const Vec3d destination = isPlanted_ ? plant_ : goal;
    if (settings.blendMethod == PlantBlendMethod::MoveTowards) {
        const Vec3d goalVelocity =
            isPlanted_ ? Vec3d::Zero() : (goal - lastGoal_) * (1.0 / deltaSeconds);
        MoveTowards(settings, destination, goalVelocity, deltaSeconds);
        // 다음 프레임에 프로필이 스프링으로 바꾸면 이 속도에서 잇는다.
        velocity_ = (position_ - before) * (1.0 / deltaSeconds);
    } else {
        Spring(static_cast<double>(settings.springStrength), destination, deltaSeconds);
        // 스프링은 목표보다 늦다. 프로필이 MoveTowards로 바꾸면 따라잡은 뒤에 붙는다.
        isTracking_ = false;
        accelerated_ = 0.0;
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
