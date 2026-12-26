#include <Core/Math/InterpTo.h>
#include <Core/Math/MathUtility.h>
#include <World/Camera/Lens/CinematicLens.h>

namespace rocks {

namespace {

constexpr double MaxFieldOfView = 180.0;
// 센서 크기와 초점 거리의 최소(mm)다(UE ClampMin).
constexpr double MinLensMillimeters = 0.001;
constexpr double MinSqueezeFactor = 1.0;
constexpr double MaxSqueezeFactor = 2.0;
constexpr int32 MinDiaphragmBladeCount = 4;
constexpr int32 MaxDiaphragmBladeCount = 16;

bool IsPositiveFinite(double value) noexcept {
    return math::IsFinite(value) && value > 0.0;
}

// 펼친 종횡비다(센서 폭 × squeeze / 센서 높이 — UE DesqueezeAspectRatio).
double DesqueezeAspectRatio(const CinematicLensSetup& setup) noexcept {
    return setup.filmback.sensorWidth * setup.lens.squeezeFactor / setup.filmback.sensorHeight;
}

// UE FMath::Clamp 식이다(최소 > 최대면 값 < 최소일 때 최소, 아니면 최대).
double ClampLikeUnreal(double value, double minimum, double maximum) noexcept {
    return value < minimum ? minimum : (value < maximum ? value : maximum);
}

} // namespace

Result<void> CinematicLens::Validate(const CinematicLensSetup& setup) noexcept {
    const bool valid = ValidateFilmback(setup.filmback) && ValidateLensSettings(setup.lens) &&
                       ValidateFocusSettings(setup.focus) && ValidateCrop(setup.crop) &&
                       math::IsFinite(setup.focalLength) && math::IsFinite(setup.aperture);
    return valid ? Result<void>::Success() : Result<void>::Failure(ErrorCode::InvalidArgument);
}

Result<void> CinematicLens::ValidateFilmback(const CameraFilmbackSettings& filmback) noexcept {
    const bool valid = IsPositiveFinite(filmback.sensorWidth) &&
                       IsPositiveFinite(filmback.sensorHeight) &&
                       math::IsFinite(filmback.sensorHorizontalOffset) &&
                       math::IsFinite(filmback.sensorVerticalOffset);
    return valid ? Result<void>::Success() : Result<void>::Failure(ErrorCode::InvalidArgument);
}

Result<void> CinematicLens::ValidateLensSettings(const CameraLensSettings& lens) noexcept {
    const bool valid = IsPositiveFinite(lens.minFocalLength) &&
                       IsPositiveFinite(lens.maxFocalLength) && math::IsFinite(lens.minFStop) &&
                       math::IsFinite(lens.maxFStop) && math::IsFinite(lens.minimumFocusDistance) &&
                       lens.squeezeFactor >= MinSqueezeFactor &&
                       lens.squeezeFactor <= MaxSqueezeFactor &&
                       lens.diaphragmBladeCount >= MinDiaphragmBladeCount &&
                       lens.diaphragmBladeCount <= MaxDiaphragmBladeCount;
    return valid ? Result<void>::Success() : Result<void>::Failure(ErrorCode::InvalidArgument);
}

Result<void> CinematicLens::ValidateFocusSettings(const CameraFocusSettings& focus) noexcept {
    const Vec3d offset = focus.trackingFocusSettings.relativeOffset;
    const bool valid = math::IsFinite(focus.manualFocusDistance) &&
                       math::IsFinite(focus.focusSmoothingInterpSpeed) &&
                       math::IsFinite(focus.focusOffset) && math::IsFinite(offset.x) &&
                       math::IsFinite(offset.y) && math::IsFinite(offset.z);
    return valid ? Result<void>::Success() : Result<void>::Failure(ErrorCode::InvalidArgument);
}

Result<void> CinematicLens::ValidateCrop(const PlateCropSettings& crop) noexcept {
    const bool valid = crop.aspectRatio >= 0.0 && math::IsFinite(crop.aspectRatio);
    return valid ? Result<void>::Success() : Result<void>::Failure(ErrorCode::InvalidArgument);
}

double CinematicLens::CroppedSensorWidth(const CinematicLensSetup& setup) noexcept {
    double width = setup.filmback.sensorWidth * setup.lens.squeezeFactor;
    if (setup.crop.aspectRatio > 0.0) {
        const double desqueeze = DesqueezeAspectRatio(setup);
        if (setup.crop.aspectRatio < desqueeze) {
            width *= setup.crop.aspectRatio / desqueeze;
        }
    }

    return width;
}

double CinematicLens::CroppedSensorHeight(const CinematicLensSetup& setup) noexcept {
    double height = setup.filmback.sensorHeight;
    if (setup.crop.aspectRatio > 0.0) {
        const double desqueeze = DesqueezeAspectRatio(setup);
        if (desqueeze < setup.crop.aspectRatio) {
            height *= desqueeze / setup.crop.aspectRatio;
        }
    }

    return height;
}

double CinematicLens::HorizontalFieldOfView(const CinematicLensSetup& setup) noexcept {
    if (!(setup.focalLength > 0.0)) {
        return 0.0;
    }

    return math::RadiansToDegrees(
        2.0 * math::Atan(CroppedSensorWidth(setup) / (2.0 * setup.focalLength)));
}

double CinematicLens::VerticalFieldOfView(const CinematicLensSetup& setup) noexcept {
    if (!(setup.focalLength > 0.0)) {
        return 0.0;
    }

    return math::RadiansToDegrees(
        2.0 * math::Atan(CroppedSensorHeight(setup) / (2.0 * setup.focalLength)));
}

Result<double> CinematicLens::FocalLengthForFieldOfView(const CinematicLensSetup& setup,
                                                        double fov) noexcept {
    if (!(fov > 0.0 && fov < MaxFieldOfView)) {
        return Result<double>::Failure(ErrorCode::InvalidArgument);
    }

    return Result<double>::Success((CroppedSensorWidth(setup) * 0.5) /
                                   math::Tan(math::DegreesToRadians(fov * 0.5)));
}

double CinematicLens::HorizontalProjectionOffset(const CinematicLensSetup& setup) noexcept {
    return 2.0 * setup.filmback.sensorHorizontalOffset / CroppedSensorWidth(setup);
}

double CinematicLens::VerticalProjectionOffset(const CinematicLensSetup& setup) noexcept {
    return 2.0 * setup.filmback.sensorVerticalOffset / CroppedSensorHeight(setup);
}

double CinematicLens::AspectRatio(const CinematicLensSetup& setup) noexcept {
    return setup.crop.aspectRatio > 0.0
               ? setup.crop.aspectRatio
               : setup.filmback.SensorAspectRatio() * setup.lens.squeezeFactor;
}

double CinematicLens::MinimumFocusDistance(const CameraLensSettings& lens) noexcept {
    return lens.minimumFocusDistance * MillimetersToCentimeters;
}

void CinematicLens::ClampToValidRange(CinematicLensSetup& setup) noexcept {
    CameraFilmbackSettings& filmback = setup.filmback;
    filmback.sensorWidth = math::Max(filmback.sensorWidth, MinLensMillimeters);
    filmback.sensorHeight = math::Max(filmback.sensorHeight, MinLensMillimeters);
    CameraLensSettings& lens = setup.lens;
    lens.minFocalLength = math::Max(lens.minFocalLength, MinLensMillimeters);
    lens.maxFocalLength = math::Max(lens.maxFocalLength, MinLensMillimeters);
    lens.squeezeFactor = math::Clamp(lens.squeezeFactor, MinSqueezeFactor, MaxSqueezeFactor);
    lens.diaphragmBladeCount =
        math::Clamp(lens.diaphragmBladeCount, MinDiaphragmBladeCount, MaxDiaphragmBladeCount);
    setup.crop.aspectRatio = math::Max(setup.crop.aspectRatio, 0.0);
}

void CinematicLens::ClampToLens(CinematicLensSetup& setup) noexcept {
    CameraLensSettings& lens = setup.lens;
    lens.maxFocalLength = math::Max(lens.minFocalLength, lens.maxFocalLength);
    setup.focalLength =
        ClampLikeUnreal(setup.focalLength, lens.minFocalLength, lens.maxFocalLength);
    setup.aperture = ClampLikeUnreal(setup.aperture, lens.minFStop, lens.maxFStop);
    setup.focus.manualFocusDistance =
        math::Max(setup.focus.manualFocusDistance, MinimumFocusDistance(lens));
}

double CinematicLens::DesiredFocusDistance(const CinematicLensSetup& setup,
                                           const Vec3d& viewLocation, const Vec3d& forward,
                                           const Transform* trackedActor) noexcept {
    const CameraFocusSettings& focus = setup.focus;
    double distance = 0.0;
    switch (focus.focusMethod) {
    case CameraFocusMethod::Manual:
        distance = focus.manualFocusDistance;
        break;
    case CameraFocusMethod::Tracking: {
        const Vec3d offset = focus.trackingFocusSettings.relativeOffset;
        const Vec3d point = trackedActor != nullptr ? trackedActor->TransformPoint(offset) : offset;
        // 앞 방향 직선 위 가장 가까운 점까지의 거리다(뒤면 0 — UE PointDistToLine).
        const double along = Dot(forward, point - viewLocation);
        distance = along < 0.0 ? 0.0 : along;
        break;
    }
    case CameraFocusMethod::DoNotOverride:
    case CameraFocusMethod::Disable:
        break;
    }

    return distance + focus.focusOffset;
}

void CinematicLens::UpdateLensView(const CinematicLensSetup& setup, CinematicFocusState& state,
                                   double deltaSeconds, const Vec3d& viewLocation,
                                   const Vec3d& forward, const Transform* trackedActor,
                                   PostProcessSettings& out) noexcept {
    const CameraFocusMethod method = setup.focus.focusMethod;
    if (setup.exposureMethod == CameraExposureMethod::DoNotOverride &&
        method == CameraFocusMethod::DoNotOverride) {
        out.overrideDepthOfFieldFstop = false;
    } else {
        out.overrideDepthOfFieldFstop = true;
        out.depthOfFieldFstop = static_cast<float>(setup.aperture);
    }

    if (method == CameraFocusMethod::DoNotOverride) {
        out.overrideDepthOfFieldMinFstop = false;
        out.overrideDepthOfFieldBladeCount = false;
        out.overrideDepthOfFieldFocalDistance = false;
        out.overrideDepthOfFieldSensorWidth = false;
        out.overrideDepthOfFieldSqueezeFactor = false;
        return;
    }

    if (method == CameraFocusMethod::Disable) {
        // 장면 후처리의 DOF를 끈다(초점 거리 0).
        out.overrideDepthOfFieldFocalDistance = true;
        out.depthOfFieldFocalDistance = 0.0f;
        return;
    }

    out.overrideDepthOfFieldMinFstop = true;
    out.depthOfFieldMinFstop = static_cast<float>(setup.lens.minFStop);
    out.overrideDepthOfFieldBladeCount = true;
    out.depthOfFieldBladeCount = setup.lens.diaphragmBladeCount;

    double distance = math::Max(DesiredFocusDistance(setup, viewLocation, forward, trackedActor),
                                MinimumFocusDistance(setup.lens));
    if (setup.focus.smoothFocusChanges && !state.resetInterpolation) {
        distance = math::FInterpTo(state.lastFocusDistance, distance, deltaSeconds,
                                   setup.focus.focusSmoothingInterpSpeed);
    }

    state.currentFocusDistance = distance;
    state.lastFocusDistance = distance;
    out.overrideDepthOfFieldFocalDistance = true;
    out.depthOfFieldFocalDistance = static_cast<float>(distance);
    // overscan이 없어 배율은 1이다(37.7절 24항).
    out.overrideDepthOfFieldSensorWidth = true;
    out.depthOfFieldSensorWidth = static_cast<float>(setup.filmback.sensorWidth);
    out.overrideDepthOfFieldSqueezeFactor = true;
    out.depthOfFieldSqueezeFactor = static_cast<float>(setup.lens.squeezeFactor);
    out.overrideDepthOfFieldAspectRatioScalar = true;
    out.depthOfFieldAspectRatioScalar = 1.0f;
}

} // namespace rocks
