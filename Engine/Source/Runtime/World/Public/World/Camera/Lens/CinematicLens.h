#pragma once

#include <Core/Math/Transform.h>
#include <Core/Math/Vector3.h>
#include <Core/Result.h>
#include <World/Camera/Lens/CinematicFocusState.h>
#include <World/Camera/Lens/CinematicLensSetup.h>
#include <World/PostProcess/PostProcessSettings.h>

namespace rocks {

// 시네마틱 렌즈 계산이다(UE UCineCameraComponent 계산 함수 — Docs/Design/EngineRuntime 37.11.3절).
// 상태가 없고 Component 값은 setup으로 받는다. 각은 도, 센서·초점 거리(focal length)는 mm,
// 초점 거리(focus distance)는 cm다.
//
// 사용 예(시네마틱 카메라 Component의 view 계산):
//   CinematicLens::ClampToLens(setup);
//   info.fieldOfView = CinematicLens::HorizontalFieldOfView(setup);
//   info.aspectRatio = CinematicLens::AspectRatio(setup);
//   CinematicLens::UpdateLensView(setup, focusState, dt, info.location, forward, tracked,
//                                 info.postProcessSettings);
//
// 스레드: 순수 계산이라 어느 스레드에서도 부를 수 있다.
class ROCKS_WORLD_API CinematicLens {
public:
    // mm → cm다(UE WorldToMeters 100 / 1000).
    static constexpr double MillimetersToCentimeters = 0.1;

    CinematicLens() = delete;

    // setup이 계산에 쓸 수 있는지 본다. 오류(InvalidArgument): 센서 폭·높이·초점 거리 한계가 양의
    // 유한 값이 아님, squeeze가 [1, 2] 밖, 날 수가 [4, 16] 밖, 초점 거리·조리개·수동 초점 거리·
    // 오프셋·보간 속도가 비유한. 아래 계산 함수는 이 검사를 통과한 setup을 전제한다.
    static Result<void> Validate(const CinematicLensSetup& setup) noexcept;

    // Validate의 조각이다(Component setter가 바꾸는 칸만 본다 — 37.13.3절). 각 조건은 Validate와
    // 같다. 오류: InvalidArgument.
    static Result<void> ValidateFilmback(const CameraFilmbackSettings& filmback) noexcept;
    static Result<void> ValidateLensSettings(const CameraLensSettings& lens) noexcept;
    static Result<void> ValidateFocusSettings(const CameraFocusSettings& focus) noexcept;
    static Result<void> ValidateCrop(const PlateCropSettings& crop) noexcept;

    // 크롭을 반영한 센서 폭이다(squeeze 포함 — 크롭이 펼친 종횡비보다 좁으면 줄인다).
    static double CroppedSensorWidth(const CinematicLensSetup& setup) noexcept;
    // 크롭을 반영한 센서 높이다(크롭이 펼친 종횡비보다 넓으면 줄인다).
    static double CroppedSensorHeight(const CinematicLensSetup& setup) noexcept;

    // 수평 시야각(도)이다. 초점 거리가 0 이하면 0이다(UE GetHorizontalFieldOfView).
    static double HorizontalFieldOfView(const CinematicLensSetup& setup) noexcept;
    // 수직 시야각(도)이다. 초점 거리가 0 이하면 0이다.
    static double VerticalFieldOfView(const CinematicLensSetup& setup) noexcept;

    // 수평 시야각 fov(도)를 내는 초점 거리(mm)다(UE SetFieldOfView). 오류: fov가 (0, 180) 밖이거나
    // 비유한(InvalidArgument).
    static Result<double> FocalLengthForFieldOfView(const CinematicLensSetup& setup,
                                                    double fov) noexcept;

    // off-center 투영 오프셋이다(센서 오프셋 × 2 / 잘린 크기 — UE Get*ProjectionOffset).
    static double HorizontalProjectionOffset(const CinematicLensSetup& setup) noexcept;
    static double VerticalProjectionOffset(const CinematicLensSetup& setup) noexcept;

    // view 종횡비다(크롭 > 0이면 크롭, 아니면 센서 종횡비 × squeeze).
    static double AspectRatio(const CinematicLensSetup& setup) noexcept;

    // 렌즈의 최소 초점 거리(cm)다.
    static double MinimumFocusDistance(const CameraLensSettings& lens) noexcept;

    // Validate가 거부하는 유한 값을 가까운 값으로 옮긴다(편집한 값에 쓴다 — UE ClampMin·ClampMax).
    static void ClampToValidRange(CinematicLensSetup& setup) noexcept;

    // 값을 렌즈 한계에 맞춘다(UE RecalcDerivedData의 검사): 최대 초점 거리 ≥ 최소, 초점 거리·조리개
    // 자르기(UE Clamp 식 — 최소 > 최대면 값 < 최소일 때 최소, 아니면 최대), 수동 초점 거리 ≥ 최소
    // 초점 거리.
    static void ClampToLens(CinematicLensSetup& setup) noexcept;

    // 바라는 초점 거리(cm)다(UE GetDesiredFocusDistance). forward는 단위 앞 방향, trackedActor는
    // 추적 대상 Actor의 월드 Transform(없으면 null — relativeOffset이 월드 점)이다. 끝에
    // focusOffset을 더한다.
    static double DesiredFocusDistance(const CinematicLensSetup& setup, const Vec3d& viewLocation,
                                       const Vec3d& forward,
                                       const Transform* trackedActor) noexcept;

    // view 후처리의 렌즈(DOF) 필드와 그 표지를 채우고 초점 상태를 나아가게 한다(UE
    // UpdateCameraLens — 다른 후처리 필드는 건드리지 않는다). resetInterpolation은
    // 내리지 않는다(Component가 view 계산 끝에 내린다).
    static void UpdateLensView(const CinematicLensSetup& setup, CinematicFocusState& state,
                               double deltaSeconds, const Vec3d& viewLocation, const Vec3d& forward,
                               const Transform* trackedActor, PostProcessSettings& out) noexcept;
};

} // namespace rocks
