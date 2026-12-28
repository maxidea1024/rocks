#pragma once

#include <Base/Compiler.h>
#include <Core/Math/Quaternion.h>
#include <Core/Math/Vector2.h>
#include <Core/Math/Vector3.h>
#include <Meta/Annotations.h>
#include <World/PostProcess/PostProcessAssets.h>
#include <World/PostProcess/PostProcessSettings.h>
#include <World/SceneComponent.h>

namespace rocks {

// 카메라 투영 방식이다(UE ECameraProjectionMode).
ROCKS_ENUM()
enum class CameraProjection : uint8 {
    Perspective,
    Orthographic
};

// 카메라 Component가 내는 view 값이다(UE FMinimalViewInfo의 이 단계 부분 —
// Docs/Design/EngineRuntime 23.4절). 위치는 cm, 회전은 단위 quaternion, 시야는 수평 도다. 렌더 쪽
// ViewDesc는 RS0의 WorldIntegration이 이 값에서 만든다.
struct CameraViewInfo {
    Vec3d location;
    Quatd rotation = Quatd::Identity();
    double fieldOfView = 90.0;
    CameraProjection projection = CameraProjection::Perspective;
    double orthoWidth = 512.0;
    double aspectRatio = 16.0 / 9.0;
    bool constrainAspectRatio = false;
    // 소유 Pawn의 controlRotation으로 회전을 바꿀지다(판정은 CameraDirector가 한다 — World는 Pawn을
    // 모른다).
    bool usePawnControlRotation = false;
    // 입력: view target Pawn의 control rotation이다(CameraDirector가 GetCameraView 전에 넣는다 —
    // 37.13.1절). usePawnControlRotation이고 hasControlRotation이면 기본 GetCameraView가 rotation을
    // 이 값으로 한다(UE GetCameraView의 SetWorldRotation(PawnViewRotation) — Component는 돌리지
    // 않는다).
    bool hasControlRotation = false;
    Quatd controlRotation = Quatd::Identity();
    // off-center 투영 오프셋이다(UE OffCenterProjectionOffset — 시네마틱 카메라 센서
    // 오프셋, 37.11.5절).
    Vec2d offCenterProjectionOffset;
    // 원근 near clip(cm)이다. 0 이하면 전역 값이다(UE PerspectiveNearClipPlane −1).
    double perspectiveNearClipPlane = DefaultPerspectiveNearClipPlane;
    // 카메라 후처리다(UE FMinimalViewInfo PostProcessSettings·PostProcessBlendWeight — Renderer
    // 51.9.4절). 표지가 켜진 필드만 볼륨 위에 섞인다. 시네마틱 카메라는 렌즈(DOF) 값을 여기에
    // 쓴다(37.11.5절).
    PostProcessSettings postProcessSettings;
    float postProcessBlendWeight = 1.0f;
    // 후처리 텍스처·커브를 가진 CameraComponent다(null이면 에셋이 없다).
    ObjectHandle postProcessSource;

    static constexpr double DefaultPerspectiveNearClipPlane = -1.0;
    // 전역 원근 near clip(cm)이다(UE GNearClippingPlane 기본 10 — r.SetNearClipPlane). near clip이
    // 0 이하인 카메라가 뜻하는 값이다. 전역 near clip 설정은 아직 없다(설정이 생기면 그 값이 이
    // 상수를 대신한다 — Docs/Design/Plume/09-DataPorts/09.18-Pu8g1CameraPort.ko.md 9.18.8절).
    static constexpr double GlobalPerspectiveNearClipPlane = 10.0;
};

// 카메라 시점 Component다(UE UCameraComponent, 23.4절). Actor에 붙이면 그 Actor가 view target일 때
// CameraDirector가 켜진 첫 CameraComponent의 GetCameraView를 쓴다(UE CalcCamera). 위치·회전은
// Component 월드 Transform이다.
//
// 사용 예(Pawn 생성자·OnAwake):
//   auto camera = GetWorld().AddComponent<CameraComponent>(Handle());
//   GetWorld().With<CameraComponent>(camera.Value(), [](CameraComponent& value) noexcept {
//       value.SetUsePawnControlRotation(true);   // 1인칭: 조준 방향으로
//       return value.SetFieldOfView(100.0);
//   });
//
// 스레드: World의 게임 스레드 전용이다.
ROCKS_CLASS(DisplayName = "Camera", Category = "Camera")
class ROCKS_WORLD_API CameraComponent : public SceneComponent {
    ROCKS_GENERATED_BODY()

public:
    // 기본 수평 시야(도, UE FieldOfView 90)·직교 폭(cm, UE OrthoWidth 512)·종횡비(UE 16:9)다.
    static constexpr double DefaultFieldOfView = 90.0;
    static constexpr double DefaultOrthoWidth = 512.0;
    static constexpr double DefaultAspectRatio = 16.0 / 9.0;
    // 시야 허용 범위다(UE FieldOfView ClampMin 5·ClampMax 170 — 그 밖은 거부한다).
    static constexpr double MinFieldOfView = 5.0;
    static constexpr double MaxFieldOfView = 170.0;
    // 편집한 값이 범위를 벗어나면 옮기는 끝이다(직교 폭은 0보다 커야 한다. 종횡비는 UE ClampMin·
    // ClampMax다 — 실행 중 setter는 0보다 큰 값을 모두 받는다).
    static constexpr double MinOrthoWidth = 0.001;
    static constexpr double MinEditedAspectRatio = 0.1;
    static constexpr double MaxEditedAspectRatio = 100.0;

    explicit CameraComponent(Allocator& allocator) noexcept
        : SceneComponent(allocator), postProcessAssets_(allocator) {
    }

    double FieldOfView() const noexcept {
        return fieldOfView_;
    }

    // 오류: [MinFieldOfView, MaxFieldOfView] 밖·비유한 값은 InvalidArgument(값 유지). 파생이
    // 재정의할 수 있다(시네마틱 카메라는 초점 거리를 맞춘다 — UE virtual SetFieldOfView).
    virtual Result<void> SetFieldOfView(double degrees) noexcept;

    CameraProjection Projection() const noexcept {
        return projection_;
    }

    void SetProjection(CameraProjection projection) noexcept {
        ChangeField(&CameraComponent::AssignProjection, projection);
    }

    double OrthoWidth() const noexcept {
        return orthoWidth_;
    }

    // 오류: 0 이하·비유한 값은 InvalidArgument.
    Result<void> SetOrthoWidth(double width) noexcept;

    double AspectRatio() const noexcept {
        return aspectRatio_;
    }

    // 오류: 0 이하·비유한 값은 InvalidArgument.
    Result<void> SetAspectRatio(double ratio) noexcept;

    bool ConstrainsAspectRatio() const noexcept {
        return constrainAspectRatio_;
    }

    void SetConstrainAspectRatio(bool constrain) noexcept {
        ChangeField(&CameraComponent::AssignConstrainAspectRatio, constrain);
    }

    bool UsesPawnControlRotation() const noexcept {
        return usePawnControlRotation_;
    }

    void SetUsePawnControlRotation(bool use) noexcept {
        ChangeField(&CameraComponent::AssignUsePawnControlRotation, use);
    }

    // 이 카메라로 볼 때 볼륨 위에 섞는 후처리 숫자 설정이다(UE PostProcessSettings — Renderer
    // 51.9.4절). 표지가 켜진 필드만 쓴다.
    const PostProcessSettings& PostProcess() const noexcept {
        return postProcessSettings_;
    }

    // 오류: 범위 밖(IsValidPostProcessSettings 거짓 — InvalidArgument, 바뀌지 않는다).
    //
    // 사용 예(카메라를 한 단계 밝게):
    //   PostProcessSettings settings = camera.PostProcess();
    //   settings.overrideAutoExposureBias = true;
    //   settings.autoExposureBias = 2.0f;
    //   (void)camera.SetPostProcess(settings);
    Result<void> SetPostProcess(const PostProcessSettings& settings) noexcept;

    // 카메라 후처리의 텍스처·커브다(LUT·렌즈 먼지 등).
    const PostProcessAssets& PostProcessAssetValues() const noexcept {
        return postProcessAssets_;
    }

    // 오류: 규칙에 안 맞는 참조·범위 밖 숫자(InvalidArgument), OutOfMemory. 실패하면 바뀌지 않는다.
    Result<void> SetPostProcessAssets(const PostProcessAssets& assets) noexcept;

    // 카메라 후처리 전체의 가중치다(0이면 쓰지 않는다).
    float PostProcessBlendWeight() const noexcept {
        return postProcessBlendWeight_;
    }

    // 오류: 비유한(UE는 UIMin·UIMax [0, 1]뿐이다 — 섞을 때 1 넘는 값을 1로 자른다).
    Result<void> SetPostProcessBlendWeight(float weight) noexcept;

    // view 값을 채운다(UE GetCameraView — CameraComponent.cpp:418). 파생은 재정의해 흔들림 등을
    // 더할 수 있다(기본: 월드 Transform·필드 값, out.hasControlRotation 입력은 위 설명). 파생이
    // 상태(초점 보간 등)를 고칠 수 있어 const가 아니다.
    virtual void GetCameraView(double deltaSeconds, CameraViewInfo& out) noexcept;

    // camera cut을 알린다(UE NotifyCameraCut — 이 view가 이전 view와 이어지지 않는다). 기본은
    // 아무것도 하지 않고, 시네마틱 카메라는 초점 보간을 재설정한다. 부르는 쪽은 Sequencer camera
    // cut 트랙(아직 없음)이나 사용자 코드다.
    virtual void NotifyCameraCut() noexcept {
    }

protected:
#if ROCKS_WITH_EDITOR_DATA
    Result<void> SettleEditedField(Guid field) noexcept override;

    // 파생이 편집을 막거나 맞출 때 쓰는 필드 id다.
    static Guid FieldOfViewField() noexcept;
    static Guid AspectRatioField() noexcept;
#endif
    // Render 상태는 World 후처리 원천 목록에 있는 것이다(에셋을 미리 준비한다 — Renderer 51.9.4절).
    bool WantsSystemState(SystemStateKind kind) const noexcept override;
    Result<void> CreateSystemState(SystemStateKind kind) noexcept override;
    void DestroySystemState(SystemStateKind kind) noexcept override;

private:
    ROCKS_PROPERTY(ReadOnly, Notify, Name = "fieldOfView", Edit, Category = "Camera Settings",
                   Min = 5, Max = 170, Units = "Degrees",
                   Help = "Horizontal field of view in perspective mode.")
    double fieldOfView_ = DefaultFieldOfView;
    ROCKS_SETTER(AssignFieldOfView, fieldOfView_)
    ROCKS_PROPERTY(ReadOnly, Notify, Name = "projection", Edit, Category = "Camera Settings",
                   DisplayName = "Projection Mode")
    CameraProjection projection_ = CameraProjection::Perspective;
    ROCKS_SETTER(AssignProjection, projection_)
    ROCKS_PROPERTY(ReadOnly, Notify, Name = "orthoWidth", Edit, Category = "Camera Settings",
                   Min = 0, ExclusiveMin, Units = "Centimeters",
                   Help = "Width of the view in orthographic mode.")
    double orthoWidth_ = DefaultOrthoWidth;
    ROCKS_SETTER(AssignOrthoWidth, orthoWidth_)
    ROCKS_PROPERTY(ReadOnly, Notify, Name = "aspectRatio", Edit, Category = "Camera Settings",
                   Min = 0.1, Max = 100, EnableIf = "constrainAspectRatio",
                   Help = "Width divided by height.")
    double aspectRatio_ = DefaultAspectRatio;
    ROCKS_SETTER(AssignAspectRatio, aspectRatio_)
    ROCKS_PROPERTY(ReadOnly, Notify, Name = "constrainAspectRatio", Edit,
                   Category = "Camera Options",
                   Help = "Add black bars when the view does not match the aspect ratio.")
    bool constrainAspectRatio_ = false;
    ROCKS_SETTER(AssignConstrainAspectRatio, constrainAspectRatio_)
    ROCKS_PROPERTY(ReadOnly, Notify, Name = "usePawnControlRotation", Edit,
                   Category = "Camera Options",
                   Help = "Use the view rotation of the controlling pawn.")
    bool usePawnControlRotation_ = false;
    ROCKS_SETTER(AssignUsePawnControlRotation, usePawnControlRotation_)
    ROCKS_PROPERTY(ReadOnly, Notify, Name = "postProcessSettings", Edit, Category = "Post Process",
                   FlattenStruct)
    PostProcessSettings postProcessSettings_;
    ROCKS_SETTER(AssignPostProcessSettings, postProcessSettings_)
    ROCKS_PROPERTY(ReadOnly, Notify, Name = "postProcessAssets", Edit, Category = "Post Process",
                   FlattenStruct)
    PostProcessAssets postProcessAssets_;
    ROCKS_SETTER(AssignPostProcessAssets, postProcessAssets_)
    ROCKS_PROPERTY(ReadOnly, Notify, Name = "postProcessBlendWeight", Edit,
                   Category = "Post Process", SliderMin = 0, SliderMax = 1,
                   Help = "Weight of the camera post process settings. One is full.")
    float postProcessBlendWeight_ = 1.0f;
    ROCKS_SETTER(AssignPostProcessBlendWeight, postProcessBlendWeight_)
};

} // namespace rocks
