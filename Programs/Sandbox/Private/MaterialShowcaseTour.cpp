#include "MaterialShowcaseTour.h"

#include <Core/Math/MathUtility.h>
#include <World/Spline/SplineComponent.h>

namespace sandbox {

namespace {

// smootherstep 속도 곡선 S(x) = 6x⁵ − 15x⁴ + 10x³의 적분 ∫₀ˣ S다(x는 [0, 1]로 자른다 — 끝값 0.5).
double SmootherstepIntegral(double x) noexcept {
    const double t = rocks::math::Clamp(x, 0.0, 1.0);
    const double t4 = t * t * t * t;
    return t4 * (t * t - 3.0 * t + 2.5);
}

// 가속·감속 시간이다: smootherstep으로 0 ↔ 순항 속도를 바꾸는 동안 평균 속도는 순항의 반이다.
double RampSeconds(double distance) noexcept {
    return 2.0 * distance / showcase_tour::CruiseSpeed;
}

} // namespace

double MaterialShowcaseRideLaunchSeconds(const MaterialShowcaseRide& ride) noexcept {
    return RampSeconds(ride.launchEnd);
}

double MaterialShowcaseRideLapSeconds(const MaterialShowcaseRide& ride) noexcept {
    return showcase_tour::StationDwellSeconds + RampSeconds(ride.launchEnd) +
           (ride.brakeStart - ride.launchEnd) / showcase_tour::CruiseSpeed +
           RampSeconds(ride.length - ride.brakeStart);
}

double MaterialShowcaseRideDistanceAt(const MaterialShowcaseRide& ride, double seconds) noexcept {
    const double lap = MaterialShowcaseRideLapSeconds(ride);
    double t = rocks::math::IsFinite(seconds) && seconds > 0.0 ? seconds : 0.0;
    if (lap > 0.0) {
        t = rocks::math::Fmod(t, lap);
    }

    const double speed = showcase_tour::CruiseSpeed;
    if (t < showcase_tour::StationDwellSeconds) {
        return 0.0;
    }

    t -= showcase_tour::StationDwellSeconds;
    const double launch = RampSeconds(ride.launchEnd);
    if (t < launch) {
        return speed * launch * SmootherstepIntegral(t / launch);
    }

    t -= launch;
    const double cruise = (ride.brakeStart - ride.launchEnd) / speed;
    if (t < cruise) {
        return ride.launchEnd + speed * t;
    }

    t -= cruise;
    const double brake = RampSeconds(ride.length - ride.brakeStart);
    if (brake <= 0.0) {
        return ride.length;
    }

    // 감속은 가속을 거꾸로 돈다: 남은 거리 = 순항 × 시간 × ∫₀^(1−τ) S.
    return ride.brakeStart + speed * brake * (0.5 - SmootherstepIntegral(1.0 - t / brake));
}

rocks::Result<ShowcaseTourPose> MaterialShowcaseRidePoseAt(const rocks::SplineComponent& track,
                                                           double distance) noexcept {
    constexpr rocks::SplineCoordinateSpace world = rocks::SplineCoordinateSpace::World;
    const rocks::Vec3d rail = track.LocationAtDistanceAlongSpline(distance, world);
    const rocks::Vec3d up = track.UpVectorAtDistanceAlongSpline(distance, world);
    auto rotation = rocks::Rotator<double>::TryFromQuaternion(
        track.QuaternionAtDistanceAlongSpline(distance, world));
    if (!rotation) {
        return rocks::Result<ShowcaseTourPose>::Failure(rotation.Error());
    }

    ShowcaseTourPose pose;
    pose.location = rail + up * showcase_tour::SeatHeight;
    pose.rotation = rotation.Value();
    pose.fieldOfView = showcase_tour::FieldOfView;
    return rocks::Result<ShowcaseTourPose>::Success(pose);
}

} // namespace sandbox
