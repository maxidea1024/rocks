#include "RetargetUeGround.h"

#include <Core/Math/MathUtility.h>
#include <Platform/PlatformMath.h>

namespace rocks::retarget_test {

namespace {

constexpr double UeSmall = 1.0e-8;

Vec3d UeSafeNormal(const Vec3d& vector) noexcept {
    const double squared = Dot(vector, vector);
    return squared < UeSmall ? Vec3d::Zero() : vector * (1.0 / math::Sqrt(squared));
}

Vec3d Floored(const Vec3d& vector) noexcept {
    return Vec3d(vector.x, vector.y, 0);
}

Quatd ForwardToRotation(const Vec3d& from, const Vec3d& to) noexcept {
    const Vec3d a = UeSafeNormal(Floored(from));
    const Vec3d b = UeSafeNormal(Floored(to));
    // FQuat::FindBetweenNormals다. 반대쪽을 볼 때는 시험하지 않는다.
    const Vec3d cross = Cross(a, b);
    auto rotation = Quatd(cross.x, cross.y, cross.z, 1.0 + Dot(a, b)).TryNormalize();
    return rotation ? rotation.Value() : Quatd::Identity();
}

} // namespace

UeStrideBody FindStrideBodyFromGoals(Span<const UeStrideGoal> goals) noexcept {
    UeStrideBody body{Vec3d::Zero(), Vec3d::Zero(), Quatd::Identity()};
    for (const UeStrideGoal& goal : goals) {
        body.startCenter += Floored(goal.start);
        body.center += Floored(goal.position);
    }

    body.startCenter *= 1.0 / static_cast<double>(goals.Size());
    body.center *= 1.0 / static_cast<double>(goals.Size());
    if (goals.Size() == 1) {
        return body;
    }

    Vec3d gradient[3] = {Vec3d::Zero(), Vec3d::Zero(), Vec3d::Zero()};
    for (const UeStrideGoal& goal : goals) {
        const Vec3d p = UeSafeNormal(Floored(goal.start) - body.startCenter);
        const Vec3d q = UeSafeNormal(Floored(goal.position) - body.center);
        gradient[0] += q * p.x;
        gradient[1] += q * p.y;
        gradient[2] += q * p.z;
    }

    for (uint32 iteration = 0; iteration < 50; ++iteration) {
        const Vec3d axes[3] = {body.rotation.GetAxisX(), body.rotation.GetAxisY(),
                               body.rotation.GetAxisZ()};
        Vec3d omega = Vec3d::Zero();
        double along = 0.0;
        for (uint32 axis = 0; axis < 3; ++axis) {
            omega += Cross(axes[axis], gradient[axis]);
            along += Dot(axes[axis], gradient[axis]);
        }

        omega *= 1.0 / (math::Abs(along) + UeSmall);
        const double angle = omega.Length();
        if (angle < UeSmall) {
            break;
        }

        const Quatd turned = Quatd::FromUnitAxisAngle(omega * (1.0 / angle), angle) * body.rotation;
        body.rotation = turned.TryNormalize().Value();
    }

    return body;
}

UeStrideBody FindStrideBodyFromChain(Span<const Transform3d> start, Span<const Transform3d> now,
                                     const Vec3d& forward) noexcept {
    UeStrideBody body{Vec3d::Zero(), Vec3d::Zero(), Quatd::Identity()};
    for (usize index = 0; index < start.Size(); ++index) {
        body.startCenter += start[index].translation;
        body.center += now[index].translation;
    }

    body.startCenter *= 1.0 / static_cast<double>(start.Size());
    body.center *= 1.0 / static_cast<double>(start.Size());
    if (start.Size() == 1) {
        const Quatd delta = now[0].rotation * start[0].rotation.Conjugate();
        body.rotation = ForwardToRotation(forward, delta.RotateVector(forward));
    } else {
        body.rotation = ForwardToRotation(start.Last().translation - start[0].translation,
                                          now.Last().translation - now[0].translation);
    }

    return body;
}

Vec3d WarpStrideLikeUe(const UeStrideGoal& goal, const UeStrideBody& body, const Vec3d& forward,
                       const StrideWarpGoalStepSettings& settings) noexcept {
    const Vec3d now = body.rotation.RotateVector(forward);
    const Vec3d side = Cross(now, Vec3d::UnitZ());
    const Vec3d sideStart = Cross(forward, Vec3d::UnitZ());
    const Vec3d startInBody = goal.start - body.startCenter;
    const Vec3d startNow = body.center + body.rotation.RotateVector(startInBody);
    const Vec3d onPlane = goal.position - now * Dot(goal.position - startNow, now);
    Vec3d warped = onPlane + (goal.position - onPlane) * static_cast<double>(settings.warpForwards);
    const double across = Dot(goal.start, sideStart);
    const double which = across > 1.0 ? 1.0 : across < -1.0 ? -1.0 : 0.0;
    warped += side * static_cast<double>(settings.sidewaysOffset) * which;
    const Vec3d origin(body.center.x, body.center.y, warped.z);
    warped = origin + (warped - origin) * static_cast<double>(settings.warpSplay);
    const double alpha = goal.alpha * static_cast<double>(settings.alpha);
    return goal.position + (warped - goal.position) * alpha;
}

Vec3d UePlantState::Update(const Vec3d& goal, double speed, double deltaSeconds, double alpha,
                           const SpeedPlantGoalStepSettings& settings) noexcept {
    if (wasReset) {
        current = goal;
        plant = goal;
        lastTarget = goal;
        accelerationTimer = 0.0;
        isTracking = true;
        wasReset = false;
    }

    const bool wasPlanted = isPlanted;
    isPlanted = speed < static_cast<double>(settings.speedThreshold);
    if (isPlanted && !wasPlanted) {
        plant = goal;
    }

    if (wasPlanted && !isPlanted) {
        isTracking = false;
    }

    const Vec3d target = isPlanted ? plant : goal;
    if (settings.blendMethod == PlantBlendMethod::Spring) {
        // FMath::SpringDamper에서 감쇠비가 1인 갈래다. InvExpApprox는 정확한 exp로 적었다.
        const double w = static_cast<double>(settings.springStrength) * 2.0 * math::Pi<double>;
        const Vec3d c1 = current - target;
        const Vec3d c2 = springVelocity + c1 * w;
        const double e = platform::PlatformMath::Exp(-w * deltaSeconds);
        current = target + (c1 + c2 * deltaSeconds) * e;
        springVelocity = (c2 - c1 * w - c2 * (w * deltaSeconds)) * e;
    } else {
        Vec3d targetVelocity = (goal - lastTarget) * (1.0 / math::Max(0.0001, deltaSeconds));
        if (isPlanted) {
            targetVelocity = Vec3d::Zero();
        }

        if (isTracking) {
            current = target;
        } else {
            const Vec3d toTarget = target - current;
            const double distance = toTarget.Length();
            const double maxBoost = math::Max(0.0, static_cast<double>(settings.maxBlendSpeed) -
                                                       targetVelocity.Length());
            const double limited = distance * static_cast<double>(settings.arrivalSpeedGain);
            accelerationTimer += deltaSeconds;
            double ramp = math::Clamp(accelerationTimer * 1000.0 /
                                          static_cast<double>(settings.timeToMaxSpeedMs),
                                      0.0, 1.0);
            ramp *= ramp;
            const double boost = math::Min(ramp * maxBoost, limited);
            const Vec3d step = (targetVelocity + UeSafeNormal(toTarget) * boost) * deltaSeconds;
            if (step.Length() >= distance || distance < 0.1) {
                current = target;
                isTracking = true;
                accelerationTimer = 0.0;
            } else {
                current += step;
            }
        }
    }

    lastTarget = goal;
    return goal + (current - goal) * (alpha * static_cast<double>(settings.alpha));
}

double ToeAngleLikeUe(const Vec3d& start, const Vec3d& end, const Vec3d& pitchAxis) noexcept {
    if (end.z >= 0.0) {
        return 0.0;
    }

    const Vec3d r = end - start;
    const double c = pitchAxis.z * Dot(pitchAxis, r);
    const double a = r.z - c;
    const double b = Cross(pitchAxis, r).z;
    const double constant = c + start.z;
    const double radius = math::Sqrt(a * a + b * b);
    if (radius < UeSmall) {
        return 0.0;
    }

    const double phi = math::Atan2(b, a);
    const double turn = math::Acos(math::Clamp(-constant / radius, -1.0, 1.0));
    const double thetaA = math::UnwindRadians(phi + turn);
    const double thetaB = math::UnwindRadians(phi - turn);
    if (thetaA >= 0.0 && thetaB >= 0.0) {
        return thetaA <= thetaB ? thetaA : thetaB;
    }

    if (thetaA >= 0.0) {
        return thetaA;
    }

    return thetaB >= 0.0 ? thetaB : 0.0;
}

double UeOneEuro::Update(double value, double deltaTime, double cutoffFrequency,
                         double responsiveness, double velocityCutoffFrequency) noexcept {
    const auto lowPass = [](double before, double current, double alpha) noexcept {
        return alpha * current + (1.0 - alpha) * before;
    };
    const auto alphaFromHz = [](double seconds, double hz) noexcept {
        const double omega = 2.0 * math::Pi<double> * hz * seconds;
        return omega / (1.0 + omega);
    };
    if (isFirstRun) {
        previous = value;
        previousRaw = value;
        previousDerivative = 0.0;
        isFirstRun = false;
    }

    const double step = math::Clamp(deltaTime, 1.0 / 240.0, 1.0 / 15.0);
    const auto clampHz = [step](double hz) noexcept {
        const double nyquist = 0.5 / step;
        return hz > nyquist ? nyquist : hz;
    };
    const double derivative = (value - previousRaw) / step;
    previousRaw = value;
    const double smooth = lowPass(previousDerivative, derivative,
                                  alphaFromHz(step, clampHz(velocityCutoffFrequency)));
    previousDerivative = smooth;
    const double cutoff = clampHz(cutoffFrequency) + responsiveness * math::Abs(smooth);
    previous = lowPass(previous, value, alphaFromHz(step, cutoff));
    return previous;
}

} // namespace rocks::retarget_test
