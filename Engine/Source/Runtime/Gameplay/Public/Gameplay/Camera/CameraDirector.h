#pragma once

#include <Core/Math/Rotator.h>
#include <Core/Math/Vector3.h>
#include <World/Actor.h>
#include <World/Camera/CameraComponent.h>

namespace rocks {

// 카메라 결과다(UE FMinimalViewInfo의 최소 부분, Docs/Design/EngineRuntime 20.6절). 위치는 cm,
// 회전은 도, fov는 수평 도(UE DefaultFOV 90).
struct CameraView {
    static constexpr double DefaultFov = 90.0;

    Vec3d location;
    Rotator<double> rotation;
    double fov = DefaultFov;
    // view target의 CameraComponent가 정한 투영·직교 폭·종횡비다(없으면 기본 — 23.4절).
    CameraProjection projection = CameraProjection::Perspective;
    double orthoWidth = CameraComponent::DefaultOrthoWidth;
    double aspectRatio = CameraComponent::DefaultAspectRatio;
    bool constrainAspectRatio = false;
};

// 플레이어 카메라다(UE APlayerCameraManager 최소 범위, 20.6절). PlayerController가 만들고(Owner =
// PlayerController) 함께 파괴한다. LateUpdate 시작 엔진 단계 CameraUpdate에서 UpdateCamera가 view
// target으로 결과를 만든다(pause 중에는 엔진 단계가 돌지 않는다). blend·modifier·shake·카메라
// 컴포넌트는 CM0·CR29가 더한다.
//
// 사용 예(파생 — 결과 고치기):
//   void OnUpdateView(CameraView& view) noexcept override { view.fov = 75.0; }
//
// 스레드: World의 게임 스레드 전용이다.
ROCKS_CLASS(WorldOnly)
class ROCKS_GAMEPLAY_API CameraDirector : public Actor {
    ROCKS_GENERATED_BODY()

public:
    explicit CameraDirector(Allocator& allocator) noexcept;
    ~CameraDirector() noexcept override;

    // 보는 대상이다(기본은 소유 PlayerController, Possess 뒤 Pawn).
    ObjectHandle ViewTarget() const noexcept {
        return viewTarget_;
    }

    void SetViewTarget(ObjectHandle target) noexcept {
        viewTarget_ = target;
    }

    // 마지막 UpdateCamera의 결과다.
    const CameraView& View() const noexcept {
        return view_;
    }

    // view target으로 결과를 만든다. 대상에 켜진 CameraComponent가 있으면 Component 순서로 첫 것의
    // GetCameraView다(UE CalcCamera — usePawnControlRotation이고 대상이 Pawn이면 회전은
    // GetControlRotation). 없으면 위치는 root SceneComponent의 월드 위치(root가 없으면 직전 값),
    // 회전은 대상이 Controller면 그 controlRotation, Pawn이면 Pawn의 GetControlRotation, 그 밖은
    // root 회전이다 → OnUpdateView. 대상이 없거나 파괴됐으면 소유자로 되돌린다.
    void UpdateCamera(double deltaSeconds) noexcept;

protected:
    // 사용자 hook: 결과를 고친다.
    virtual void OnUpdateView(CameraView&) noexcept {
    }

private:
    ROCKS_NATIVE() CameraView view_;
    ROCKS_NATIVE() ObjectHandle viewTarget_;
};

} // namespace rocks
