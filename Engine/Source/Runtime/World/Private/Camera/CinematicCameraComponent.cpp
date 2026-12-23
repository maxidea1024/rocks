#include <Config/ConfigContext.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Diagnostics/LogContext.h>
#include <Core/Math/MathUtility.h>
#include <World/Actor.generated.h>
#include <World/Actor.h>
#include <World/Camera/CameraComponent.generated.h>
#include <World/Camera/CinematicCameraComponent.generated.h>
#include <World/Camera/CinematicCameraComponent.h>
#include <World/Camera/Lens/CinematicCameraSettings.generated.h>
#include <World/Camera/Lens/CinematicCameraSettings.h>
#include <World/Camera/Lens/CinematicLens.h>
#include <World/Component.generated.h>
#include <World/SceneComponent.generated.h>
#include <World/World.h>
#include <World/WorldLog.h>

// 시네마틱 카메라다(Docs/Design/EngineRuntime 37.13절, CM15b).
namespace rocks {

namespace {

// World 설정 문맥의 시네마틱 카메라 설정이다(없거나 등록되지 않았으면 null).
const CinematicCameraSettings* FindCinematicSettings(const World& world) noexcept {
    const config::ConfigContext* context = world.Settings();
    if (context == nullptr) {
        return nullptr;
    }

    return static_cast<const CinematicCameraSettings*>(
        context->FindSettings(GeneratedType<CinematicCameraSettings>::Id()));
}

} // namespace

CinematicCameraComponent::CinematicCameraComponent(Allocator& allocator) noexcept
    : CameraComponent(allocator) {
    filmback_.sensorWidth = DefaultSensorWidth;
    filmback_.sensorHeight = DefaultSensorHeight;
    lensSettings_.minFocalLength = DefaultMinFocalLength;
    lensSettings_.maxFocalLength = DefaultMaxFocalLength;
    lensSettings_.minFStop = DefaultMinFStop;
    lensSettings_.maxFStop = DefaultMaxFStop;
    lensSettings_.diaphragmBladeCount = DefaultDiaphragmBladeCount;
    SetConstrainAspectRatio(true);
}

CinematicLensSetup CinematicCameraComponent::LensSetup() const noexcept {
    CinematicLensSetup setup;
    setup.filmback = filmback_;
    setup.lens = lensSettings_;
    setup.crop = cropSettings_;
    setup.focus = focusSettings_;
    setup.exposureMethod = exposureMethod_;
    setup.focalLength = currentFocalLength_;
    setup.aperture = currentAperture_;
    return setup;
}

double CinematicCameraComponent::HorizontalFieldOfView() const noexcept {
    const CinematicLensSetup setup = LensSetup();
    return CinematicLens::Validate(setup) ? CinematicLens::HorizontalFieldOfView(setup) : 0.0;
}

double CinematicCameraComponent::VerticalFieldOfView() const noexcept {
    const CinematicLensSetup setup = LensSetup();
    return CinematicLens::Validate(setup) ? CinematicLens::VerticalFieldOfView(setup) : 0.0;
}

double CinematicCameraComponent::HorizontalProjectionOffset() const noexcept {
    const CinematicLensSetup setup = LensSetup();
    return CinematicLens::Validate(setup) ? CinematicLens::HorizontalProjectionOffset(setup) : 0.0;
}

double CinematicCameraComponent::VerticalProjectionOffset() const noexcept {
    const CinematicLensSetup setup = LensSetup();
    return CinematicLens::Validate(setup) ? CinematicLens::VerticalProjectionOffset(setup) : 0.0;
}

double CinematicCameraComponent::LensAspectRatio() const noexcept {
    const CinematicLensSetup setup = LensSetup();
    return CinematicLens::Validate(setup) ? CinematicLens::AspectRatio(setup) : 0.0;
}

void CinematicCameraComponent::RecalcDerivedData() noexcept {
    CinematicLensSetup setup = LensSetup();
    if (!CinematicLens::Validate(setup)) {
        return;
    }

    CinematicLens::ClampToLens(setup);
    WriteBackClamped(setup);
}

void CinematicCameraComponent::WriteBackClamped(const CinematicLensSetup& clamped) noexcept {
    // 값이 바뀐 칸만 쓴다. 변경 통지는 내지 않는다(UE RecalcDerivedData도 직접 쓴다 — 37.13.3절).
    if (lensSettings_.maxFocalLength != clamped.lens.maxFocalLength) {
        lensSettings_.maxFocalLength = clamped.lens.maxFocalLength;
    }

    if (currentFocalLength_ != clamped.focalLength) {
        currentFocalLength_ = clamped.focalLength;
    }

    if (currentAperture_ != clamped.aperture) {
        currentAperture_ = clamped.aperture;
    }

    if (focusSettings_.manualFocusDistance != clamped.focus.manualFocusDistance) {
        focusSettings_.manualFocusDistance = clamped.focus.manualFocusDistance;
    }
}

Result<void>
CinematicCameraComponent::SetFilmback(const CameraFilmbackSettings& filmback) noexcept {
    if (auto valid = CinematicLens::ValidateFilmback(filmback); !valid) {
        return valid;
    }

    filmback_ = filmback;
    RecalcDerivedData();
    return Result<void>::Success();
}

Result<void> CinematicCameraComponent::SetLensSettings(const CameraLensSettings& lens) noexcept {
    if (auto valid = CinematicLens::ValidateLensSettings(lens); !valid) {
        return valid;
    }

    lensSettings_ = lens;
    RecalcDerivedData();
    return Result<void>::Success();
}

Result<void> CinematicCameraComponent::SetFocusSettings(const CameraFocusSettings& focus) noexcept {
    if (auto valid = CinematicLens::ValidateFocusSettings(focus); !valid) {
        return valid;
    }

    focusSettings_ = focus;
    RecalcDerivedData();
    return Result<void>::Success();
}

Result<void> CinematicCameraComponent::SetCropSettings(const PlateCropSettings& crop) noexcept {
    if (auto valid = CinematicLens::ValidateCrop(crop); !valid) {
        return valid;
    }

    cropSettings_ = crop;
    RecalcDerivedData();
    return Result<void>::Success();
}

Result<void> CinematicCameraComponent::SetCurrentFocalLength(double focalLength) noexcept {
    if (!math::IsFinite(focalLength)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    currentFocalLength_ = focalLength;
    RecalcDerivedData();
    return Result<void>::Success();
}

Result<void> CinematicCameraComponent::SetCurrentAperture(double aperture) noexcept {
    if (!math::IsFinite(aperture)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    currentAperture_ = aperture;
    RecalcDerivedData();
    return Result<void>::Success();
}

Result<void> CinematicCameraComponent::SetCustomNearClippingPlane(double centimeters) noexcept {
    if (!math::IsFinite(centimeters) || centimeters <= 0.0) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    customNearClippingPlane_ = centimeters;
    return Result<void>::Success();
}

Result<void> CinematicCameraComponent::SetFieldOfView(double degrees) noexcept {
    if (!math::IsFinite(degrees) || degrees <= 0.0 || degrees >= MaxLensFieldOfView) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const CinematicLensSetup setup = LensSetup();
    if (auto valid = CinematicLens::Validate(setup); !valid) {
        return valid;
    }

    auto focalLength = CinematicLens::FocalLengthForFieldOfView(setup, degrees);
    if (!focalLength) {
        return Result<void>::Failure(focalLength.Error());
    }

    return SetCurrentFocalLength(focalLength.Value());
}

Result<void> CinematicCameraComponent::SetFilmbackPresetByName(StringView name) noexcept {
    const CinematicCameraSettings* settings = FindCinematicSettings(GetWorld());
    if (settings == nullptr) {
        return Result<void>::Failure(ErrorCode::WrongContext);
    }

    const CameraFilmbackSettings* preset = FindFilmbackPreset(*settings, name);
    if (preset == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    return SetFilmback(*preset);
}

Result<void> CinematicCameraComponent::SetLensPresetByName(StringView name) noexcept {
    const CinematicCameraSettings* settings = FindCinematicSettings(GetWorld());
    if (settings == nullptr) {
        return Result<void>::Failure(ErrorCode::WrongContext);
    }

    const CameraLensSettings* preset = FindLensPreset(*settings, name);
    if (preset == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    return SetLensSettings(*preset);
}

Result<void> CinematicCameraComponent::SetCropPresetByName(StringView name) noexcept {
    const CinematicCameraSettings* settings = FindCinematicSettings(GetWorld());
    if (settings == nullptr) {
        return Result<void>::Failure(ErrorCode::WrongContext);
    }

    const PlateCropSettings* preset = FindCropPreset(*settings, name);
    if (preset == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    return SetCropSettings(*preset);
}

StringView CinematicCameraComponent::FilmbackPresetName() const noexcept {
    const CinematicCameraSettings* settings = FindCinematicSettings(GetWorld());
    return settings != nullptr ? FilmbackPresetNameOf(*settings, filmback_) : StringView();
}

StringView CinematicCameraComponent::LensPresetName() const noexcept {
    const CinematicCameraSettings* settings = FindCinematicSettings(GetWorld());
    return settings != nullptr ? LensPresetNameOf(*settings, lensSettings_) : StringView();
}

StringView CinematicCameraComponent::CropPresetName() const noexcept {
    const CinematicCameraSettings* settings = FindCinematicSettings(GetWorld());
    return settings != nullptr ? CropPresetNameOf(*settings, cropSettings_) : StringView();
}

Result<void> CinematicCameraComponent::ApplyDefaultPresets() noexcept {
    const CinematicCameraSettings* settings = FindCinematicSettings(GetWorld());
    if (settings == nullptr) {
        return Result<void>::Failure(ErrorCode::WrongContext);
    }

    LogContextScope context("World", GetWorld().Name());
    // UE 생성자 순서다(필름백 → 렌즈 → 크롭 → 초점 거리·조리개, 자르기는 마지막 한 번).
    const CameraFilmbackSettings* filmback =
        FindFilmbackPreset(*settings, settings->defaultFilmbackPreset.View());
    if (filmback != nullptr && CinematicLens::ValidateFilmback(*filmback)) {
        filmback_ = *filmback;
    } else {
        Log::Warning(LogWorld,
                     "Cinematic camera #{Slot} default filmback preset '{Preset}' is missing or "
                     "invalid; keeping the current filmback",
                     Handle().slot, settings->defaultFilmbackPreset.View());
    }

    const CameraLensSettings* lens =
        FindLensPreset(*settings, settings->defaultLensPresetName.View());
    if (lens != nullptr && CinematicLens::ValidateLensSettings(*lens)) {
        lensSettings_ = *lens;
    } else {
        Log::Warning(LogWorld,
                     "Cinematic camera #{Slot} default lens preset '{Preset}' is missing or "
                     "invalid; keeping the current lens",
                     Handle().slot, settings->defaultLensPresetName.View());
    }

    const PlateCropSettings* crop =
        FindCropPreset(*settings, settings->defaultCropPresetName.View());
    if (crop != nullptr && CinematicLens::ValidateCrop(*crop)) {
        cropSettings_ = *crop;
    } else {
        Log::Warning(LogWorld,
                     "Cinematic camera #{Slot} default crop preset '{Preset}' is missing or "
                     "invalid; keeping the current crop",
                     Handle().slot, settings->defaultCropPresetName.View());
    }

    if (math::IsFinite(settings->defaultLensFocalLength)) {
        currentFocalLength_ = settings->defaultLensFocalLength;
    } else {
        Log::Warning(LogWorld,
                     "Cinematic camera #{Slot} default focal length is not finite; keeping {Value}",
                     Handle().slot, currentFocalLength_);
    }

    if (math::IsFinite(settings->defaultLensFStop)) {
        currentAperture_ = settings->defaultLensFStop;
    } else {
        Log::Warning(LogWorld,
                     "Cinematic camera #{Slot} default aperture is not finite; keeping {Value}",
                     Handle().slot, currentAperture_);
    }

    RecalcDerivedData();
    return Result<void>::Success();
}

bool CinematicCameraComponent::ResolveTrackedTransform(Transform& out) const noexcept {
    const ObjectHandle actor = focusSettings_.trackingFocusSettings.actorToTrack.Handle();
    if (actor.IsNull()) {
        return false;
    }

    World& world = GetWorld();
    // 파괴 대기 Actor는 없는 것으로 본다(UE Get()이 null — 37.11.3절).
    auto state = world.GetActorState(actor);
    if (!state || state.Value() == ActorState::PendingDestroy) {
        return false;
    }

    auto root =
        world.With<Actor>(actor, [](Actor& value) noexcept { return value.RootComponent(); });
    if (!root || root.Value().IsNull()) {
        return false;
    }

    auto transform = world.With<SceneComponent>(
        root.Value(), [](SceneComponent& scene) noexcept { return scene.TryWorldTransform(); });
    if (!transform) {
        return false;
    }

    out = transform.Value();
    return true;
}

void CinematicCameraComponent::GetCameraView(double deltaSeconds, CameraViewInfo& out) noexcept {
    CinematicLensSetup setup = LensSetup();
    if (!CinematicLens::Validate(setup)) {
        if (!invalidReported_) {
            invalidReported_ = true;
            LogContextScope context("World", GetWorld().Name());
            Log::Error(
                LogWorld,
                "Cinematic camera #{Slot} has invalid filmback, lens, crop, or focus values; "
                "using the plain camera view until they are fixed",
                Handle().slot);
        }

        CameraComponent::GetCameraView(deltaSeconds, out);
        return;
    }

    invalidReported_ = false;
    // UE GetCameraView 순서다(CCC:593–607): 자르기 되쓰기 → 기본 view → 렌즈 값.
    CinematicLens::ClampToLens(setup);
    WriteBackClamped(setup);

    CameraComponent::GetCameraView(deltaSeconds, out);
    out.fieldOfView = CinematicLens::HorizontalFieldOfView(setup);
    out.aspectRatio = CinematicLens::AspectRatio(setup);

    const Vec3d forward = out.rotation.RotateVector(Vec3d(1.0, 0.0, 0.0));
    Transform tracked;
    const bool hasTracked = ResolveTrackedTransform(tracked);
    CinematicLens::UpdateLensView(setup, focusState_, deltaSeconds, out.location, forward,
                                  hasTracked ? &tracked : nullptr, out.postProcessSettings);
    out.perspectiveNearClipPlane = overrideCustomNearClippingPlane_
                                       ? customNearClippingPlane_
                                       : CameraViewInfo::DefaultPerspectiveNearClipPlane;
    out.offCenterProjectionOffset = Vec2d(CinematicLens::HorizontalProjectionOffset(setup),
                                          CinematicLens::VerticalProjectionOffset(setup));
    focusState_.resetInterpolation = false;
}

void CinematicCameraComponent::NotifyCameraCut() noexcept {
    focusState_.resetInterpolation = true;
}

Result<void> CinematicCameraComponent::OnAwake() noexcept {
    RecalcDerivedData();
    return CameraComponent::OnAwake();
}

} // namespace rocks
