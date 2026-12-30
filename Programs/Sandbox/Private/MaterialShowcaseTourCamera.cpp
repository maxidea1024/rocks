#include "MaterialShowcaseTourCamera.h"

#include <World/Actor.generated.h>
#include <World/Spline/SplineComponent.generated.h>
#include <World/Spline/SplineComponent.h>
#include <World/World.h>

namespace sandbox {

rocks::Result<ShowcaseTourPose> MaterialShowcaseTourCamera::PoseAt(double seconds) noexcept {
    const double distance = MaterialShowcaseRideDistanceAt(ride_, seconds);
    return GetWorld().With<rocks::SplineComponent>(
        track_, [distance](rocks::SplineComponent& track) noexcept {
            return MaterialShowcaseRidePoseAt(track, distance);
        });
}

double MaterialShowcaseTourCamera::LapSeconds() const noexcept {
    return MaterialShowcaseRideLapSeconds(ride_);
}

} // namespace sandbox
