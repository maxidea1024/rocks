#pragma once

#include <Base/Compiler.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <Meta/Annotations.h>
#include <World/Camera/CameraComponent.h>
#include <World/Camera/Lens/CameraExposureMethod.h>
#include <World/Camera/Lens/CameraFilmbackSettings.h>
#include <World/Camera/Lens/CameraFocusSettings.h>
#include <World/Camera/Lens/CameraLensSettings.h>
#include <World/Camera/Lens/CinematicFocusState.h>
#include <World/Camera/Lens/CinematicLensSetup.h>
#include <World/Camera/Lens/PlateCropSettings.h>

namespace rocks {

// 실제 카메라처럼 필름백·렌즈·초점으로 시야와 피사계 심도(DOF) 값을 내는 카메라 Component다
// (UE UCineCameraComponent — Docs/Design/EngineRuntime 37.13절). 시야각·종횡비·off-center 투영·
// near clip·렌즈 값은 GetCameraView가 view에 쓴다(저장된 fieldOfView·aspectRatio는 그대로 —
// 37.7절 32항). 계산은 CinematicLens다.
//
// 생성 값은 UE 기본 프리셋 값(16:9 Digital Film·Universal Zoom·No Crop·35 mm·f/2.8)이다. 프로젝트
// 설정(CinematicCameraSettings)의 기본 프리셋은 ApplyDefaultPresets()가 건다(37.7절 31항).
//
// 사용 예(Actor OnAwake):
//   auto camera = GetWorld().AddComponent<CinematicCameraComponent>(Handle());
//   GetWorld().With<CinematicCameraComponent>(camera.Value(),
//                                             [](CinematicCameraComponent& value) noexcept {
//       (void)value.ApplyDefaultPresets();               // 프로젝트 기본 프리셋
//       (void)value.SetLensPresetByName("50mm Prime");
//       return value.SetCurrentAperture(1.8);
//   });
//
// 값 검사: setter·프리셋 걸기는 바꾸는 칸만 검사하고(잘못되면 InvalidArgument·값 그대로), 받은 뒤
// 전체 값이 맞으면 초점 거리·조리개·수동 초점 거리를 렌즈 범위로 자른다(UE RecalcDerivedData).
// 리플렉션으로 잘못된 값이 들어오면 GetCameraView가 Error를 한 번 남기고 기본 카메라 view만 낸다.
//
// 스레드: World의 게임 스레드 전용이다.
ROCKS_CLASS(DisplayName = "Cinematic Camera", Category = "Camera")
class ROCKS_WORLD_API CinematicCameraComponent : public CameraComponent {
    ROCKS_GENERATED_BODY()

public:
    // 코드 기본값이다(UE BaseEngine.ini 기본 프리셋 — 16:9 Digital Film·Universal Zoom).
    static constexpr double DefaultSensorWidth = 23.76;
    static constexpr double DefaultSensorHeight = 13.365;
    static constexpr double DefaultMinFocalLength = 4.0;
    static constexpr double DefaultMaxFocalLength = 1000.0;
    static constexpr double DefaultMinFStop = 1.2;
    static constexpr double DefaultMaxFStop = 22.0;
    static constexpr int32 DefaultDiaphragmBladeCount = 7;
    // 사용자 지정 near clip 기본값(cm)이다(UE GNearClippingPlane 기본 10).
    static constexpr double DefaultCustomNearClippingPlane = 10.0;
    // 편집한 near clip의 최소(cm)다(0보다 커야 한다).
    static constexpr double MinCustomNearClippingPlane = 0.001;
    // SetFieldOfView 재정의가 받는 범위(도, 끝 제외)다.
    static constexpr double MaxLensFieldOfView = 180.0;

    explicit CinematicCameraComponent(Allocator& allocator) noexcept;

    const CameraFilmbackSettings& Filmback() const noexcept {
        return filmback_;
    }

    const CameraLensSettings& LensSettings() const noexcept {
        return lensSettings_;
    }

    const CameraFocusSettings& FocusSettings() const noexcept {
        return focusSettings_;
    }

    const PlateCropSettings& CropSettings() const noexcept {
        return cropSettings_;
    }

    // 초점 거리(focal length, mm)다.
    double CurrentFocalLength() const noexcept {
        return currentFocalLength_;
    }

    double CurrentAperture() const noexcept {
        return currentAperture_;
    }

    CameraExposureMethod ExposureMethod() const noexcept {
        return exposureMethod_;
    }

    bool OverridesCustomNearClippingPlane() const noexcept {
        return overrideCustomNearClippingPlane_;
    }

    // 사용자 지정 near clip(cm)이다(OverridesCustomNearClippingPlane일 때만 view에 쓴다).
    double CustomNearClippingPlane() const noexcept {
        return customNearClippingPlane_;
    }

    // 마지막 view의 초점 거리(cm)다(UE CurrentFocusDistance). 첫 view 전에는 0이다.
    double CurrentFocusDistance() const noexcept {
        return focusState_.currentFocusDistance;
    }

    // 지금 값으로 만든 렌즈 setup 사본이다(CinematicLens 계산에 넘길 수 있다).
    CinematicLensSetup LensSetup() const noexcept;

    // 지금 값의 렌즈 수평·수직 시야각(도)·투영 오프셋·종횡비다(UE 같은 이름). 값이 잘못돼
    // 있으면(CinematicLens::Validate 실패) 0이다.
    double HorizontalFieldOfView() const noexcept;
    double VerticalFieldOfView() const noexcept;
    double HorizontalProjectionOffset() const noexcept;
    double VerticalProjectionOffset() const noexcept;
    double LensAspectRatio() const noexcept;

    // 값을 바꾼다(UE SetFilmback 등 — 받은 뒤 렌즈 범위로 자른다). 오류: 그 칸이 잘못됨
    // (CinematicLens::Validate* 조건, 초점 거리·조리개는 비유한) InvalidArgument — 값 그대로.
    Result<void> SetFilmback(const CameraFilmbackSettings& filmback) noexcept;
    Result<void> SetLensSettings(const CameraLensSettings& lens) noexcept;
    Result<void> SetFocusSettings(const CameraFocusSettings& focus) noexcept;
    Result<void> SetCropSettings(const PlateCropSettings& crop) noexcept;
    Result<void> SetCurrentFocalLength(double focalLength) noexcept;
    Result<void> SetCurrentAperture(double aperture) noexcept;

    void SetExposureMethod(CameraExposureMethod method) noexcept {
        ChangeField(&CinematicCameraComponent::AssignExposureMethod, method);
    }

    void SetOverrideCustomNearClippingPlane(bool overrides) noexcept {
        ChangeField(&CinematicCameraComponent::AssignOverrideCustomNearClippingPlane, overrides);
    }

    // 오류: 양의 유한 값이 아니면 InvalidArgument(값 그대로).
    Result<void> SetCustomNearClippingPlane(double centimeters) noexcept;

    // 수평 시야각(도)에 맞는 초점 거리로 바꾼다(UE SetFieldOfView 재정의 — 렌즈 범위로 자른다,
    // 37.7절 33항). 저장된 fieldOfView는 바꾸지 않는다. 오류: (0, 180) 밖·비유한이거나 지금 값이
    // 잘못돼 계산할 수 없으면 InvalidArgument.
    Result<void> SetFieldOfView(double degrees) noexcept override;

    // World 설정 문맥의 CinematicCameraSettings 프리셋을 이름으로 건다(UE Set*PresetByName — 받은
    // 뒤 자른다). 오류: 설정 문맥이 없거나 설정이 등록되지 않음 WrongContext, 이름 없음 NotFound,
    // 프리셋 값이 잘못됨 InvalidArgument.
    Result<void> SetFilmbackPresetByName(StringView name) noexcept;
    Result<void> SetLensPresetByName(StringView name) noexcept;
    Result<void> SetCropPresetByName(StringView name) noexcept;

    // 지금 값과 같은 첫 프리셋 이름이다(UE Get*PresetName). 없거나 설정 문맥이 없으면 빈 뷰다. 뷰는
    // 설정의 다음 Sync 전까지 유효하다.
    StringView FilmbackPresetName() const noexcept;
    StringView LensPresetName() const noexcept;
    StringView CropPresetName() const noexcept;

    // 설정의 기본 필름백·렌즈·크롭 프리셋과 기본 초점 거리·조리개를 넣고 마지막에 한 번 자른다
    // (UE 생성자 순서). 없는 이름·잘못된 프리셋 값은 Warning을 남기고 그 칸만 그대로 둔다. 오류:
    // 설정 문맥이 없거나 설정이 등록되지 않음 WrongContext(아무것도 바꾸지 않는다).
    Result<void> ApplyDefaultPresets() noexcept;

    // view 값을 채운다(UE UCineCameraComponent::GetCameraView — 37.13.3절).
    void GetCameraView(double deltaSeconds, CameraViewInfo& out) noexcept override;

    // 초점 보간을 재설정한다(다음 view는 원하는 초점 거리로 바로 간다 — UE NotifyCameraCut).
    void NotifyCameraCut() noexcept override;

protected:
    // 로드·생성 뒤 값을 렌즈 범위로 자른다(UE PostLoad·PostInitProperties의 RecalcDerivedData).
    Result<void> OnAwake() noexcept override;

#if ROCKS_WITH_EDITOR_DATA
    // 최대 초점 거리를 편집하면 최소를 맞춘다(편집한 쪽을 둔다 — UE PostEditChangeProperty).
    void AfterEdit(const EditChange& change) noexcept;
    bool CanEditField(const EditQuery& query) const noexcept override;
    Result<void> AddLinkedFields(Guid field, EditCompanions& out) const noexcept override;
    Result<void> SettleEditedField(Guid field) noexcept override;
#endif

private:
    // 시험이 리플렉션 로드 대신 잘못된 저장값을 넣는다(Tests/CinematicCameraComponentTests.cpp).
    friend struct CinematicCameraComponentTestAccess;

    // 전체 값이 맞으면 ClampToLens 결과를 필드에 되쓴다(UE RecalcDerivedData).
    void RecalcDerivedData() noexcept;
    // ClampToLens 결과 가운데 바뀐 필드를 쓰고 알린다.
    void WriteBackClamped(const CinematicLensSetup& clamped) noexcept;
    // 추적 대상 Actor root의 월드 Transform을 out에 쓴다(없거나 풀리지 않으면 거짓).
    bool ResolveTrackedTransform(Transform& out) const noexcept;

    ROCKS_PROPERTY(ReadOnly, Notify, Name = "filmback", Edit, Category = "Current Camera Settings",
                   Help = "Sensor size and offset of the camera.")
    CameraFilmbackSettings filmback_;
    ROCKS_SETTER(AssignFilmback, filmback_)
    ROCKS_PROPERTY(ReadOnly, Notify, Name = "lensSettings", Edit,
                   Category = "Current Camera Settings", Help = "Physical limits of the lens.")
    CameraLensSettings lensSettings_;
    ROCKS_SETTER(AssignLensSettings, lensSettings_)
    ROCKS_PROPERTY(ReadOnly, Notify, Name = "focusSettings", Edit,
                   Category = "Current Camera Settings", Help = "How the camera focuses.")
    CameraFocusSettings focusSettings_;
    ROCKS_SETTER(AssignFocusSettings, focusSettings_)
    ROCKS_PROPERTY(ReadOnly, Notify, Name = "cropSettings", Edit,
                   Category = "Current Camera Settings", Help = "Crop applied to the sensor.")
    PlateCropSettings cropSettings_;
    ROCKS_SETTER(AssignCropSettings, cropSettings_)
    ROCKS_PROPERTY(ReadOnly, Notify, Name = "currentFocalLength", Edit,
                   Category = "Current Camera Settings", Units = "Millimeters",
                   Help = "Current focal length of the lens.")
    double currentFocalLength_ = CinematicLensSetup::DefaultFocalLength;
    ROCKS_SETTER(AssignCurrentFocalLength, currentFocalLength_)
    ROCKS_PROPERTY(ReadOnly, Notify, Name = "currentAperture", Edit,
                   Category = "Current Camera Settings", Help = "Current aperture as an f-stop.")
    double currentAperture_ = CinematicLensSetup::DefaultAperture;
    ROCKS_SETTER(AssignCurrentAperture, currentAperture_)
    ROCKS_PROPERTY(ReadOnly, Notify, Name = "exposureMethod", Edit,
                   Category = "Current Camera Settings", Help = "Whether the lens drives exposure.")
    CameraExposureMethod exposureMethod_ = CameraExposureMethod::Enabled;
    ROCKS_SETTER(AssignExposureMethod, exposureMethod_)
    ROCKS_PROPERTY(ReadOnly, Notify, Name = "overrideCustomNearClippingPlane", Edit,
                   Category = "Current Camera Settings",
                   Help = "Use the custom near clipping plane instead of the global one.")
    bool overrideCustomNearClippingPlane_ = false;
    ROCKS_SETTER(AssignOverrideCustomNearClippingPlane, overrideCustomNearClippingPlane_)
    ROCKS_PROPERTY(ReadOnly, Notify, Name = "customNearClippingPlane", Edit,
                   Category = "Current Camera Settings", Min = 0, ExclusiveMin,
                   EnableIf = "overrideCustomNearClippingPlane", Units = "Centimeters",
                   Help = "Near clipping plane used when the override is on.")
    double customNearClippingPlane_ = DefaultCustomNearClippingPlane;
    ROCKS_SETTER(AssignCustomNearClippingPlane, customNearClippingPlane_)

    ROCKS_NATIVE() CinematicFocusState focusState_;
    // 잘못된 값의 Error를 이미 남겼다(정상 view가 한 번 나면 내린다).
    ROCKS_NATIVE() bool invalidReported_ = false;
};

} // namespace rocks
