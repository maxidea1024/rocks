#pragma once

#include <Core/Math/Vector3.h>
#include <Core/Result.h>
#include <Gameplay/Camera/Shakes/CameraShakeAttenuation.h>
#include <Gameplay/Camera/Shakes/CameraShakeDefinition.h>
#include <Gameplay/Camera/Shakes/CameraShakeStartParams.h>
#include <Meta/Annotations.h>
#include <World/SceneComponent.h>

namespace rocks {

// camera shake 원천이다(UE UCameraShakeSourceComponent — Docs/Design/EngineRuntime 37.12절). 이
// Component에서 시작한 shake는 모든 PlayerController의 CameraDirector에서 재생되고, 갱신마다 view
// 위치와 이 Component 사이 거리로 감쇠한다. 정의(cameraShake)는 이 Component 안 값이고 그 주소가
// shake 종류다(37.7절 29항).
//
// 사용 예(폭발 Actor):
//   auto source = GetWorld().AddComponent<CameraShakeSourceComponent>(Handle());
//   GetWorld().With<CameraShakeSourceComponent>(source.Value(), [](auto& shake) noexcept {
//       (void)shake.SetOuterAttenuationRadius(2000.0);
//       shake.Start();   // cameraShake 정의를 모든 플레이어 카메라에
//   });
//
// 스레드: World의 게임 스레드 전용이다.
ROCKS_CLASS(DisplayName = "Camera Shake Source", Category = "Camera")
class ROCKS_GAMEPLAY_API CameraShakeSourceComponent : public SceneComponent {
    ROCKS_GENERATED_BODY()

public:
    static constexpr double DefaultInnerAttenuationRadius = 100.0;
    static constexpr double DefaultOuterAttenuationRadius = 1000.0;

    explicit CameraShakeSourceComponent(Allocator& allocator) noexcept;

    CameraShakeAttenuation Attenuation() const noexcept {
        return attenuation_;
    }

    void SetAttenuation(CameraShakeAttenuation attenuation) noexcept {
        ChangeField(&CameraShakeSourceComponent::AssignAttenuation, attenuation);
    }

    double InnerAttenuationRadius() const noexcept {
        return innerAttenuationRadius_;
    }

    // 이 거리(cm) 안은 감쇠 없이 1이다. 오류: 비유한(InvalidArgument — 음수는 받는다, UE와 같다).
    Result<void> SetInnerAttenuationRadius(double radius) noexcept;

    double OuterAttenuationRadius() const noexcept {
        return outerAttenuationRadius_;
    }

    // 이 거리(cm) 밖은 0이다. 오류: 비유한(InvalidArgument).
    Result<void> SetOuterAttenuationRadius(double radius) noexcept;

    // 이 Component의 정의다(Start가 쓴다).
    const CameraShakeDefinition& CameraShake() const noexcept {
        return cameraShake_;
    }

    // 정의를 바꾼다. 다음 시작부터 쓰인다. 오류: 할당 실패, 통지의 오류.
    Result<void> SetCameraShake(const CameraShakeDefinition& definition) noexcept {
        return AssignCameraShake(definition);
    }

    bool AutoStart() const noexcept {
        return autoStart_;
    }

    // 참이면 OnStart에 Start()한다(UE bAutoStart).
    void SetAutoStart(bool autoStart) noexcept {
        ChangeField(&CameraShakeSourceComponent::AssignAutoStart, autoStart);
    }

    // location에서의 감쇠 비율 [0, 1]이다(UE GetAttenuationFactor — 37.12.2절). inner < outer면
    // (1 − clamp((거리 − inner) / (outer − inner), 0, 1))^지수, 아니면 outer > 0이면 outer 안 1·밖
    // 0, 아니면 1이다.
    double GetAttenuationFactor(const Vec3d& location) const noexcept;

    // cameraShake 정의로 시작한다(UE Start). 패턴이 없으면 Error 로그만 남긴다.
    void Start() noexcept;

    // definition을 모든 PlayerController의 CameraDirector에서 이 원천으로 시작한다(UE
    // StartCameraShake). params.source는 이 Component로 덮인다. 시작하지 못한 Director는 Warning,
    // 정리 대기 중인 Component면 아무것도 하지 않는다.
    void StartCameraShake(const CameraShakeDefinition& definition,
                          const CameraShakeStartParams& params = {}) noexcept;

    // 이 원천에서 시작한 shake 가운데 definition 것만 멈춘다(UE StopAllCameraShakesOfType).
    void StopAllCameraShakesOfType(const CameraShakeDefinition& definition,
                                   bool immediately = true) noexcept;
    // 이 원천에서 시작한 shake를 모두 멈춘다(UE StopAllCameraShakes).
    void StopAllCameraShakes(bool immediately = true) noexcept;

protected:
    void OnStart() noexcept override;
    void OnDestroy(EndPlayReason reason) noexcept override;

private:
    ROCKS_PROPERTY(ReadOnly, Notify, Name = "attenuation", Edit, Category = "Attenuation",
                   Help = "How the camera shake intensity falls off with distance.")
    CameraShakeAttenuation attenuation_ = CameraShakeAttenuation::Quadratic;
    ROCKS_SETTER(AssignAttenuation, attenuation_)
    ROCKS_PROPERTY(ReadOnly, Notify, Name = "innerAttenuationRadius", Edit,
                   Category = "Attenuation",
                   Help = "Under this distance from the source, shakes are at full intensity.")
    double innerAttenuationRadius_ = DefaultInnerAttenuationRadius;
    ROCKS_SETTER(AssignInnerAttenuationRadius, innerAttenuationRadius_)
    ROCKS_PROPERTY(ReadOnly, Notify, Name = "outerAttenuationRadius", Edit,
                   Category = "Attenuation",
                   Help = "Outside of this distance from the source, shakes do not apply.")
    double outerAttenuationRadius_ = DefaultOuterAttenuationRadius;
    ROCKS_SETTER(AssignOuterAttenuationRadius, outerAttenuationRadius_)
    ROCKS_PROPERTY(ReadOnly, Notify, Name = "cameraShake", Edit, Category = "Camera Shake",
                   Help = "Camera shake this source starts.")
    CameraShakeDefinition cameraShake_;
    ROCKS_SETTER(AssignCameraShake, cameraShake_)
    ROCKS_PROPERTY(ReadOnly, Notify, Name = "autoStart", Edit, Category = "Camera Shake",
                   Help = "Start the camera shake when gameplay starts.")
    bool autoStart_ = false;
    ROCKS_SETTER(AssignAutoStart, autoStart_)
};

} // namespace rocks
