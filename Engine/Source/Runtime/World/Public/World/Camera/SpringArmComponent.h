#pragma once

#include <Base/Compiler.h>
#include <Collision/CollisionTypes.h>
#include <Core/Math/Quaternion.h>
#include <Core/Math/Rotator.h>
#include <Core/Math/Vector3.h>
#include <Meta/Annotations.h>
#include <World/SceneComponent.h>

namespace rocks {

// 자식(보통 카메라)을 부모에서 일정 거리 뒤에 두는 팔이다(UE USpringArmComponent — Docs/Design/
// EngineRuntime 26.7절·34.5절). 자식은 socket 이름과 무관하게 팔 끝에 붙는다(UE와 같다 — 26.2절).
// 위치·회전 지연이 있고, doCollisionTest면 팔 시작에서 끝까지 반경 probeSize 구를 probeChannel로
// 쓸어 막히면 팔을 줄인다(소유 Actor는 무시한다).
//
// 사용 예(Pawn OnAwake):
//   auto arm = GetWorld().AddComponent<SpringArmComponent>(Handle());
//   auto camera = GetWorld().AddComponent<CameraComponent>(Handle());
//   GetWorld().With<CameraComponent>(camera.Value(), [&](CameraComponent& c) noexcept {
//       return c.AttachTo(arm.Value());           // 팔 끝
//   });
//
// 스레드: World의 게임 스레드 전용이다.
ROCKS_CLASS(DisplayName = "Spring Arm", Category = "Camera")
class ROCKS_WORLD_API SpringArmComponent : public SceneComponent {
    ROCKS_GENERATED_BODY()

public:
    // 팔 끝 socket 이름(UE USpringArmComponent::SocketName)이다.
    static constexpr const char* SocketName = "SpringEndpoint";
    // UE 생성자 기본값·범위다(SpringArmComponent.cpp:18–47, 헤더 ClampMin·Max, OnRegister 하한).
    static constexpr double DefaultTargetArmLength = 300.0;
    static constexpr double DefaultProbeSize = 12.0;
    static constexpr double DefaultLagSpeed = 10.0;
    static constexpr double MaxLagSpeed = 1000.0;
    static constexpr double DefaultLagMaxTimeStep = 1.0 / 60.0;
    static constexpr double MinLagMaxTimeStep = 0.005;
    static constexpr double MaxLagMaxTimeStep = 0.5;
    // substep 반복을 끝내는 남은 시간(UE KINDA_SMALL_NUMBER)이다.
    static constexpr double LagSubstepEpsilon = 1.0e-4;

    explicit SpringArmComponent(Allocator& allocator) noexcept;

    // --- 데이터 ---

    double TargetArmLength() const noexcept {
        return targetArmLength_;
    }

    // 오류: 비유한(UE는 음수도 받는다 — 팔이 앞으로 간다).
    Result<void> SetTargetArmLength(double length) noexcept;

    // 팔 끝 오프셋(cm, 팔 회전 공간)이다.
    const Vec3d& SocketOffset() const noexcept {
        return socketOffset_;
    }

    Result<void> SetSocketOffset(const Vec3d& offset) noexcept;

    // 팔 시작 오프셋(cm, 월드 공간)이다.
    const Vec3d& TargetOffset() const noexcept {
        return targetOffset_;
    }

    Result<void> SetTargetOffset(const Vec3d& offset) noexcept;

    bool UsesPawnControlRotation() const noexcept {
        return usePawnControlRotation_;
    }

    void SetUsePawnControlRotation(bool use) noexcept {
        (void)ChangeArm(&SpringArmComponent::AssignUsePawnControlRotation, use);
    }

    bool InheritsPitch() const noexcept {
        return inheritPitch_;
    }

    bool InheritsYaw() const noexcept {
        return inheritYaw_;
    }

    bool InheritsRoll() const noexcept {
        return inheritRoll_;
    }

    void SetInherit(bool pitch, bool yaw, bool roll) noexcept {
        (void)ChangeArm(&SpringArmComponent::AssignInheritPitch, pitch);
        (void)ChangeArm(&SpringArmComponent::AssignInheritYaw, yaw);
        (void)ChangeArm(&SpringArmComponent::AssignInheritRoll, roll);
    }

    bool HasCameraLag() const noexcept {
        return enableCameraLag_;
    }

    void SetEnableCameraLag(bool enable) noexcept {
        (void)ChangeArm(&SpringArmComponent::AssignEnableCameraLag, enable);
    }

    bool HasCameraRotationLag() const noexcept {
        return enableCameraRotationLag_;
    }

    void SetEnableCameraRotationLag(bool enable) noexcept {
        (void)ChangeArm(&SpringArmComponent::AssignEnableCameraRotationLag, enable);
    }

    bool UsesCameraLagSubstepping() const noexcept {
        return useCameraLagSubstepping_;
    }

    void SetUseCameraLagSubstepping(bool use) noexcept {
        (void)ChangeArm(&SpringArmComponent::AssignUseCameraLagSubstepping, use);
    }

    double CameraLagSpeed() const noexcept {
        return cameraLagSpeed_;
    }

    // 오류: [0, MaxLagSpeed] 밖·비유한. 회전 지연 속도도 같다.
    Result<void> SetCameraLagSpeed(double speed) noexcept;

    double CameraRotationLagSpeed() const noexcept {
        return cameraRotationLagSpeed_;
    }

    Result<void> SetCameraRotationLagSpeed(double speed) noexcept;

    double CameraLagMaxTimeStep() const noexcept {
        return cameraLagMaxTimeStep_;
    }

    // 오류: [MinLagMaxTimeStep, MaxLagMaxTimeStep] 밖.
    Result<void> SetCameraLagMaxTimeStep(double seconds) noexcept;

    double CameraLagMaxDistance() const noexcept {
        return cameraLagMaxDistance_;
    }

    // 0은 제한 없음이다. 오류: 음수·비유한.
    Result<void> SetCameraLagMaxDistance(double distance) noexcept;

    bool DoesCollisionTest() const noexcept {
        return doCollisionTest_;
    }

    void SetDoCollisionTest(bool test) noexcept {
        (void)ChangeArm(&SpringArmComponent::AssignDoCollisionTest, test);
    }

    // probe 구 반경(cm)이다.
    double ProbeSize() const noexcept {
        return probeSize_;
    }

    // 오류: 음수·비유한.
    Result<void> SetProbeSize(double radius) noexcept;

    // probe가 쓰는 trace 채널이다(UE ProbeChannel — 기본 Camera).
    CollisionChannel ProbeChannel() const noexcept {
        return probeChannel_;
    }

    // 오류: 범위 밖 채널.
    Result<void> SetProbeChannel(CollisionChannel channel) noexcept;

    // 마지막 갱신에서 충돌로 팔이 줄었는지다(UE IsCollisionFixApplied).
    bool IsCollisionFixApplied() const noexcept {
        return cameraFixed_;
    }

    // 충돌로 줄이기 전 팔 끝 월드 위치다(UE GetUnfixedCameraPosition).
    const Vec3d& UnfixedCameraPosition() const noexcept {
        return unfixedCameraPosition_;
    }

    // --- 계산 ---

    // 팔 목표 회전이다(UE GetTargetRotation — 26.7절).
    Rotator<double> TargetRotation() noexcept;

    // 팔 끝을 다시 계산한다(UE UpdateDesiredArmLocation — 34.5절). doTrace이고 팔 길이가 0이
    // 아니면 probe로 막힌 곳까지 줄인다. Tick이 (doCollisionTest, 위치 지연, 회전 지연, dt)로
    // 부른다.
    void UpdateDesiredArmLocation(bool doTrace, bool locationLag, bool rotationLag,
                                  double deltaSeconds) noexcept;

    // 팔 끝의 컴포넌트 기준 상대 위치·회전이다.
    const Vec3d& RelativeSocketLocation() const noexcept {
        return relativeSocketLocation_;
    }

    const Quatd& RelativeSocketRotation() const noexcept {
        return relativeSocketRotation_;
    }

    bool HasAnySockets() const noexcept override {
        return true;
    }

    Result<void> CollectSockets(Array<ComponentSocket>& out) const noexcept override;

    bool HasSocket(StringView socket) const noexcept override;

    // 이름과 무관하게 팔 끝이다(UE GetSocketTransform — SpringArmComponent.cpp:262).
    Result<Transform> GetSocketTransform(StringView socket,
                                         TransformSpace space) const noexcept override;

protected:
    Result<void> OnRegister() noexcept override;
    void OnStart() noexcept override;
    void OnTick(const TickContext& context) noexcept override;

    // probe 결과로 팔 끝을 정한다(UE BlendLocations — 기본은 막혔으면 hit 위치, 아니면 원하는 끝).
    virtual Vec3d BlendLocations(const Vec3d& desiredArmLocation, const Vec3d& traceHitLocation,
                                 bool hitSomething, double deltaSeconds) noexcept;

#if ROCKS_WITH_EDITOR_DATA
    Result<void> SettleEditedField(Guid field) noexcept override;
#endif

    // 편집된 팔 값으로 팔 끝을 다시 계산한다(UE는 편집 뒤 다시 등록한다).
    void ApplyEditEffects(uint16 effects) noexcept override;

private:
    // 팔 필드의 Apply다. 팔 끝 계산은 자식을 부르므로 미룬다.
    void OnArmFieldAssigned() noexcept;

    // 실행 중 API의 쓰기다. 팔 끝은 다음 Tick이 계산하므로 효과를 미루지 않는다.
    template <typename Param, typename Value>
    Result<void> ChangeArm(Result<void> (SpringArmComponent::*assign)(Param) noexcept,
                           const Value& value) noexcept {
        HoldEditEffect(EditEffect::Rebuild);
        auto assigned = (this->*assign)(value);
        ReleaseEditEffect(EditEffect::Rebuild);

        return assigned;
    }

    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "OnArmFieldAssigned", Name = "targetArmLength", Edit,
                   Category = "Camera", Units = "Centimeters",
                   Help = "Natural length of the arm when there is no collision.")
    double targetArmLength_ = DefaultTargetArmLength;
    ROCKS_SETTER(AssignTargetArmLength, targetArmLength_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "OnArmFieldAssigned", Name = "socketOffset", Edit,
                   Category = "Camera", Units = "Centimeters",
                   Help = "Offset at the end of the arm.")
    Vec3d socketOffset_;
    ROCKS_SETTER(AssignSocketOffset, socketOffset_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "OnArmFieldAssigned", Name = "targetOffset", Edit,
                   Category = "Camera", Units = "Centimeters",
                   Help = "Offset at the start of the arm in world space.")
    Vec3d targetOffset_;
    ROCKS_SETTER(AssignTargetOffset, targetOffset_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "OnArmFieldAssigned", Name = "probeSize", Edit,
                   Category = "Camera Collision", Min = 0, EnableIf = "doCollisionTest",
                   Units = "Centimeters", Help = "Radius of the sphere used to test for collision.")
    double probeSize_ = DefaultProbeSize;
    ROCKS_SETTER(AssignProbeSize, probeSize_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "OnArmFieldAssigned", Name = "doCollisionTest", Edit,
                   Category = "Camera Collision",
                   Help = "Pull the arm in when it collides with the world.")
    bool doCollisionTest_ = true;
    ROCKS_SETTER(AssignDoCollisionTest, doCollisionTest_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "OnArmFieldAssigned", Name = "probeChannel", Edit,
                   Category = "Camera Collision", EnableIf = "doCollisionTest",
                   Help = "Collision channel of the probe.")
    CollisionChannel probeChannel_ = CollisionChannel::Camera;
    ROCKS_SETTER(AssignProbeChannel, probeChannel_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "OnArmFieldAssigned", Name = "usePawnControlRotation",
                   Edit, Category = "Camera Settings",
                   Help = "Use the view rotation of the controlling pawn.")
    bool usePawnControlRotation_ = false;
    ROCKS_SETTER(AssignUsePawnControlRotation, usePawnControlRotation_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "OnArmFieldAssigned", Name = "inheritPitch", Edit,
                   Category = "Camera Settings")
    bool inheritPitch_ = true;
    ROCKS_SETTER(AssignInheritPitch, inheritPitch_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "OnArmFieldAssigned", Name = "inheritYaw", Edit,
                   Category = "Camera Settings")
    bool inheritYaw_ = true;
    ROCKS_SETTER(AssignInheritYaw, inheritYaw_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "OnArmFieldAssigned", Name = "inheritRoll", Edit,
                   Category = "Camera Settings")
    bool inheritRoll_ = true;
    ROCKS_SETTER(AssignInheritRoll, inheritRoll_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "OnArmFieldAssigned", Name = "enableCameraLag", Edit,
                   Category = "Lag", Help = "Make the camera lag behind the target position.")
    bool enableCameraLag_ = false;
    ROCKS_SETTER(AssignEnableCameraLag, enableCameraLag_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "OnArmFieldAssigned", Name = "enableCameraRotationLag",
                   Edit, Category = "Lag", Help = "Make the camera lag behind the target rotation.")
    bool enableCameraRotationLag_ = false;
    ROCKS_SETTER(AssignEnableCameraRotationLag, enableCameraRotationLag_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "OnArmFieldAssigned", Name = "useCameraLagSubstepping",
                   Edit, Advanced, Category = "Lag",
                   Help = "Split large frames into fixed steps for stable lag.")
    bool useCameraLagSubstepping_ = true;
    ROCKS_SETTER(AssignUseCameraLagSubstepping, useCameraLagSubstepping_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "OnArmFieldAssigned", Name = "cameraLagSpeed", Edit,
                   Category = "Lag", Min = 0, Max = 1000, EnableIf = "enableCameraLag",
                   Help = "How quickly the camera reaches the target position.")
    double cameraLagSpeed_ = DefaultLagSpeed;
    ROCKS_SETTER(AssignCameraLagSpeed, cameraLagSpeed_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "OnArmFieldAssigned", Name = "cameraRotationLagSpeed",
                   Edit, Category = "Lag", Min = 0, Max = 1000,
                   EnableIf = "enableCameraRotationLag",
                   Help = "How quickly the camera reaches the target rotation.")
    double cameraRotationLagSpeed_ = DefaultLagSpeed;
    ROCKS_SETTER(AssignCameraRotationLagSpeed, cameraRotationLagSpeed_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "OnArmFieldAssigned", Name = "cameraLagMaxTimeStep",
                   Edit, Advanced, Category = "Lag", Min = 0.005, Max = 0.5,
                   EnableIf = "useCameraLagSubstepping", Units = "Seconds",
                   Help = "Largest step used for lag substepping.")
    double cameraLagMaxTimeStep_ = DefaultLagMaxTimeStep;
    ROCKS_SETTER(AssignCameraLagMaxTimeStep, cameraLagMaxTimeStep_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "OnArmFieldAssigned", Name = "cameraLagMaxDistance",
                   Edit, Category = "Lag", Min = 0, EnableIf = "enableCameraLag",
                   Units = "Centimeters",
                   Help = "Largest distance the camera may lag behind. Zero means no limit.")
    double cameraLagMaxDistance_ = 0.0;
    ROCKS_SETTER(AssignCameraLagMaxDistance, cameraLagMaxDistance_)
    ROCKS_NATIVE() Vec3d previousDesiredLocation_;
    ROCKS_NATIVE() Vec3d previousArmOrigin_;
    ROCKS_NATIVE() Rotator<double> previousDesiredRotation_;
    ROCKS_NATIVE() Vec3d relativeSocketLocation_;
    ROCKS_NATIVE() Quatd relativeSocketRotation_ = Quatd::Identity();
    ROCKS_NATIVE() bool cameraFixed_ = false;
    ROCKS_NATIVE() Vec3d unfixedCameraPosition_;
};

} // namespace rocks
