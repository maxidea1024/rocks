#pragma once

#include <Base/Compiler.h>
#include <Base/NumericLimits.h>
#include <Core/Math/Vector3.h>
#include <Mesh/SkeletalMesh/Clothing/ClothConfig.h>
#include <Mesh/SkeletalMesh/Clothing/ClothWeightedValue.h>

// 천 하나의 실행 중 설정이다(Docs/Design/ClothSimulation 13.6.1절 — UE FClothingSimulationConfig
// 속성 중 interactor가 쓰는 값). solver가 AddCloth 때 데이터 설정에서 만들고, interactor가
// ClothSolver::SetRuntimeSettings로 바꾼다. 구속·힘의 있음·없음은 늘 데이터 설정이 정하고, 여기
// 값은 그 구속·힘이 읽는 값이다.
//
// 사용 예:
//   auto current = solver.RuntimeSettings(cloth);
//   if (!current) { ... }
//   ClothRuntimeSettings settings = current.Value();
//   settings.gravityScale = 0.5f;
//   if (auto set = solver.SetRuntimeSettings(cloth, settings); !set) { ... }  // 다음 Step부터
namespace rocks {

// UE legacy 설정 변환의 공기 밀도(kg/m³ — ChaosClothingSimulationConfig.cpp:204)다.
inline constexpr float ClothDefaultFluidDensity = 1.225f;

struct ClothRuntimeSettings {
    // 가장자리·굽힘·면적 강성이다(UE EdgeSpringStiffness·BendingSpringStiffness 또는
    // BendingElementStiffness·AreaSpringStiffness). 굽힘은 데이터 설정 useBendingElements에 따라
    // spring 또는 요소 강성이다.
    ClothWeightedValue edgeStiffness{1.0f, 1.0f};
    ClothWeightedValue bendingStiffness{1.0f, 1.0f};
    ClothWeightedValue areaStiffness{1.0f, 1.0f};
    // buckling 비율·강성이다(굽힘 요소만 — UE BucklingRatio·BucklingStiffness).
    float bucklingRatio = 0.0f;
    ClothWeightedValue bucklingStiffness{1.0f, 1.0f};
    // tether 강성·배율이다(UE TetherStiffness·TetherScale).
    ClothWeightedValue tetherStiffness{1.0f, 1.0f};
    ClothWeightedValue tetherScale{1.0f, 1.0f};
    // anim drive 강성·감쇠다(UE AnimDriveStiffness·AnimDriveDamping).
    ClothWeightedValue animDriveStiffness{0.0f, 1.0f};
    ClothWeightedValue animDriveDamping{0.0f, 1.0f};
    // 충돌 두께(cm)·마찰·CCD다(UE CollisionThickness·FrictionCoefficient·UseCCD).
    float collisionThickness = 1.0f;
    float frictionCoefficient = 0.8f;
    bool useCcd = false;
    // 자기 충돌 두께(cm)다(UE SelfCollisionThickness — Animatable이 아니라 천을 다시 더할 때만
    // 읽는다).
    float selfCollisionThickness = 2.0f;
    // backstop을 거는가다(UE BackstopRadius의 Enabled — backstop map이 있는 천만 뜻이 있다).
    bool backstopEnabled = true;
    // 감쇠·지역 감쇠다(UE DampingCoefficient·LocalDampingCoefficient).
    float dampingCoefficient = 0.01f;
    float localDampingCoefficient = 0.0f;
    // 공기역학 계수다(UE Drag·Lift·OuterDrag·OuterLift). 바깥 값은 데이터 설정 enableOuterDrag·
    // enableOuterLift가 참일 때만 읽는다(아니면 안쪽 값).
    ClothWeightedValue drag{0.035f, 1.0f};
    ClothWeightedValue lift{0.035f, 1.0f};
    ClothWeightedValue outerDrag{0.035f, 1.0f};
    ClothWeightedValue outerLift{0.035f, 1.0f};
    // 공기 밀도(kg/m³)와 천 바람(m/s, 월드 축 — solver 공간은 회전하지 않는다)이다(UE
    // FluidDensity·WindVelocity).
    float fluidDensity = ClothDefaultFluidDensity;
    Vec3 windVelocity{0.0f, 0.0f, 0.0f};
    // 압력이다(UE Pressure).
    ClothWeightedValue pressure{0.0f, 1.0f};
    // 중력 배율·천 중력 override 켜기·값(cm/s²)이다(UE GravityScale·UseGravityOverride·
    // GravityOverride).
    float gravityScale = 1.0f;
    bool useGravityOverride = false;
    Vec3 gravity{0.0f, 0.0f, ClothDefaultGravityZ};
    // 관성 배율이다(UE LinearVelocityScale·AngularVelocityScale·FictitiousAngularScale).
    Vec3 linearVelocityScale{0.75f, 0.75f, 0.75f};
    float angularVelocityScale = 0.75f;
    float fictitiousAngularScale = 1.0f;
    // 기준 공간 속도·가속도 제한이다(UE MaxLinearVelocity 등 — 끄면 float 최댓값).
    Vec3 maxLinearVelocity{NumericLimits<float>::Max(), NumericLimits<float>::Max(),
                           NumericLimits<float>::Max()};
    Vec3 maxLinearAcceleration{NumericLimits<float>::Max(), NumericLimits<float>::Max(),
                               NumericLimits<float>::Max()};
    float maxAngularVelocity = NumericLimits<float>::Max();
    float maxAngularAcceleration = NumericLimits<float>::Max();
};

// 데이터 설정의 실행 중 설정이다(UE FClothingSimulationConfig::Initialize). 꺼진 제한은 float
// 최댓값, 공기 밀도는 1.225, 천 바람은 0, backstop은 켬이다.
ROCKS_CLOTH_API ClothRuntimeSettings MakeClothRuntimeSettings(const ClothConfig& config) noexcept;

// UE 옛 선형 강성을 지수 강성으로 바꾼다(UE interactor *Linear 함수 — clamp(ln x × (1 / ln 1000) +
// 1, 0, 1), float). clamp는 UE FMath::Clamp라 NaN은 1이다: 0은 0, 1은 1, 음수는 1이다. log는
// Cloth deterministic 값이라 UE CRT logf와 마지막 비트가 다를 수 있다.
ROCKS_CLOTH_API float ClothStiffnessFromLinear(float linear) noexcept;

} // namespace rocks
