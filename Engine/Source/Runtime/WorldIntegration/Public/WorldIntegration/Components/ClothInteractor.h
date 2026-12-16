#pragma once

#include <Cloth/ClothRuntimeSettings.h>
#include <Core/Math/Vector2.h>
#include <Core/Math/Vector3.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>

namespace rocks {

class ClothSolver;
class SkeletalMeshClothInstance;
struct ClothConfig;

// 천 하나의 실행 중 설정을 바꾸는 interactor다(Docs/Design/ClothSimulation 13.6.5절 — UE
// UChaosClothingInteractor). 함수는 값을 쌓기만 하고, 컴포넌트가 다음 천 진행 전 동기화 때 solver에
// 넣는다(13.6.7절). 같은 칸을 여러 번 쓰면 마지막 값이다. 천 데이터 설정에 없는 UE 속성(예:
// tether가 없는 천의 tether 값)은 동기화 때 무시한다.
//
// 사용 예(망토를 잠시 뻣뻣하게 하고 바람을 넣기 — capeName은 천 데이터 이름 Name이다):
//   if (ClothSimulationInteractor* simulation = mesh.GetClothingSimulationInteractor()) {
//       if (ClothInteractor* cape = simulation->GetClothingInteractor(capeName)) {
//           if (!cape->SetMaterial(Vec2d(1.0, 1.0), Vec2d(0.5, 0.5)) ||
//               !cape->SetWind(Vec2d(0.07, 0.5), Vec2d(0.07, 0.5), 1.225e-6f,
//                              Vec3d(500.0, 0.0, 0.0))) {
//               ...  // 유한하지 않은 값
//           }
//       }
//   }
//
// 오류: 값 인자가 유한하지 않으면 InvalidArgument이고 아무것도 쌓지 않는다(UE는 그대로 쌓는다 —
// 6.3절 차이). 유한한 값은 자르지 않고 쌓는다(solver가 쓸 때 자른다).
// 수명: 컴포넌트 천 인스턴스가 가진다. 받은 포인터는 인스턴스를 지울 때(RecreateClothingActors·
// ReleaseAllClothingResources·메시 교체)까지만 유효하다. 기본 생성한 값은 어느 천에도 묶이지 않아
// 쌓은 값이 쓰이지 않는다.
// 스레드: 게임 스레드만.
class ROCKS_WORLDINTEGRATION_API ClothInteractor {
public:
    ClothInteractor() noexcept = default;

    // 묶인 천 데이터 이름이다(ClothingData::name).
    Name ClothingDataName() const noexcept {
        return name_;
    }

    // 늘이기·굽힘·면적 강성을 옛 선형 값으로 준다(UE SetMaterialLinear). 각 값은
    // ClothStiffnessFromLinear로 바꿔 (값, 1)로 쓴다. 굽힘은 spring 굽힘 천에만 쓴다.
    Result<void> SetMaterialLinear(float edgeStiffness = 1.0f, float bendingStiffness = 1.0f,
                                   float areaStiffness = 1.0f) noexcept;
    // 늘이기·굽힘·면적 강성 가중 값이다(UE SetMaterial). 굽힘은 spring 굽힘 천에만 쓴다(UE
    // BendingSpringStiffness — element 천에는 효과가 없다).
    Result<void> SetMaterial(const Vec2d& edgeStiffness = Vec2d(1.0, 1.0),
                             const Vec2d& bendingStiffness = Vec2d(1.0, 1.0),
                             const Vec2d& areaStiffness = Vec2d(1.0, 1.0)) noexcept;
    // buckling 비율(x만 쓴다 — UE와 같다)과 buckling 강성이다(UE SetMaterialBuckling). element 굽힘
    // 천에만 쓴다.
    Result<void> SetMaterialBuckling(const Vec2d& bucklingRatio = Vec2d(0.0, 0.0),
                                     const Vec2d& bucklingStiffness = Vec2d(1.0, 1.0)) noexcept;
    // tether 강성(옛 선형 값 → (L, 1))과 배율 (scale, scale)이다(UE SetLongRangeAttachmentLinear).
    Result<void> SetLongRangeAttachmentLinear(float tetherStiffness = 1.0f,
                                              float tetherScale = 1.0f) noexcept;
    // tether 강성·배율 가중 값이다(UE SetLongRangeAttachment).
    Result<void> SetLongRangeAttachment(const Vec2d& tetherStiffness = Vec2d(1.0, 1.0),
                                        const Vec2d& tetherScale = Vec2d(1.0, 1.0)) noexcept;
    // 충돌 두께(cm)·마찰·CCD·자기 충돌 두께(cm)다(UE SetCollision). 자기 충돌 두께는 구속을 만들 때
    // 읽으므로 RebuildCloths(PhysicsAssetUpdated) 뒤에 효과가 난다(UE와 같다).
    Result<void> SetCollision(float collisionThickness = 1.0f, float frictionCoefficient = 0.8f,
                              bool useCcd = false, float selfCollisionThickness = 2.0f) noexcept;
    // backstop을 켜거나 끈다(UE SetBackstop). backstop map이 없는 천에는 효과가 없다.
    void SetBackstop(bool enabled = true) noexcept;
    // 감쇠·국소 감쇠 계수다(UE SetDamping).
    Result<void> SetDamping(float dampingCoefficient = 0.01f,
                            float localDampingCoefficient = 0.0f) noexcept;
    // 항력·양력 (값, 값), 공기 밀도 1.225 kg/m³, 바람(cm/s → m/s)이다(UE SetAerodynamics).
    Result<void> SetAerodynamics(float dragCoefficient = 0.07f, float liftCoefficient = 0.035f,
                                 const Vec3d& windVelocity = Vec3d(0.0, 0.0, 0.0)) noexcept;
    // 항력·양력·바깥 항력·바깥 양력 가중 값, 공기 밀도(kg/cm³ → × 100³ kg/m³), 바람(cm/s → m/s)이다
    // (UE SetWind). 바깥 값은 데이터 설정에서 켠 천에만 쓴다.
    Result<void> SetWind(const Vec2d& drag = Vec2d(0.07, 0.5), const Vec2d& lift = Vec2d(0.07, 0.5),
                         float airDensity = 1.225e-6f,
                         const Vec3d& windVelocity = Vec3d(0.0, 0.0, 0.0),
                         const Vec2d& outerDrag = Vec2d(0.07, 0.5),
                         const Vec2d& outerLift = Vec2d(0.07, 0.5)) noexcept;
    // 압력 가중 값이다(UE SetPressure).
    Result<void> SetPressure(const Vec2d& pressure = Vec2d(0.0, 1.0)) noexcept;
    // 중력 배율과 천 중력 override(cm/s²)다(UE SetGravity). 컴포넌트 중력 override가 켜져 있으면 천
    // override는 쓰이지 않는다(13.6.6절).
    Result<void> SetGravity(float gravityScale = 1.0f, bool overridden = false,
                            const Vec3d& gravity = Vec3d(0.0, 0.0, -981.0)) noexcept;
    // anim drive 강성을 옛 선형 값으로 준다(UE SetAnimDriveLinear): 강성 (0, L), 감쇠 (0, 1).
    Result<void> SetAnimDriveLinear(float animDriveStiffness = 0.0f) noexcept;
    // anim drive 강성·감쇠 가중 값이다(UE SetAnimDrive).
    Result<void> SetAnimDrive(const Vec2d& animDriveStiffness = Vec2d(0.0, 1.0),
                              const Vec2d& animDriveDamping = Vec2d(0.0, 1.0)) noexcept;
    // 선 속도·각속도·가상 각 힘 배율이다(UE SetVelocityScale).
    Result<void> SetVelocityScale(const Vec3d& linearVelocityScale = Vec3d(0.75, 0.75, 0.75),
                                  float angularVelocityScale = 0.75f,
                                  float fictitiousAngularScale = 1.0f) noexcept;
    // 속도·가속도 제한이다(UE SetVelocityClamps). 끈 제한은 float 최댓값(제한 없음)으로 쓴다.
    Result<void>
    SetVelocityClamps(bool linearVelocityClamping = false,
                      const Vec3d& maxLinearVelocity = Vec3d(1000.0, 1000.0, 1000.0),
                      bool linearAccelerationClamping = false,
                      const Vec3d& maxLinearAcceleration = Vec3d(60000.0, 60000.0, 60000.0),
                      bool angularVelocityClamping = false, float maxAngularVelocity = 200.0f,
                      bool angularAccelerationClamping = false,
                      float maxAngularAcceleration = 12000.0f) noexcept;
    // 다음 동기화에서 천을 reset(입자를 skin pose로)·teleport한다(UE ResetAndTeleport). 설정 값보다
    // 먼저 한다.
    void ResetAndTeleport(bool reset = false, bool teleport = false) noexcept;

private:
    friend class SkeletalMeshClothInstance;

    // 쌓은 명령을 solver 천 cloth_에 넣고 비운다(13.6.7절 4). dataConfig는 그 천의 데이터 설정이다
    // (속성 있음 판정 — 13.6.1절 표).
    Result<void> Apply(ClothSolver& solver, const ClothConfig& dataConfig) noexcept;

    Name name_;
    // solver 천 번호다.
    uint32 cloth_ = 0;
    // 쌓은 값이다. pendingFields_ 표지가 선 칸만 뜻이 있다.
    ClothRuntimeSettings pending_;
    uint64 pendingFields_ = 0;
    bool resetPending_ = false;
    bool teleportPending_ = false;
};

} // namespace rocks
