#pragma once

#include <Core/Math/Vector3.h>
#include <Mesh/SkeletalMesh/Clothing/ClothFictitiousForces.h>
#include <Mesh/SkeletalMesh/Clothing/ClothMassMode.h>
#include <Mesh/SkeletalMesh/Clothing/ClothSimulationSpace.h>
#include <Mesh/SkeletalMesh/Clothing/ClothWeightedValue.h>
#include <Meta/Annotations.h>

// 천 하나의 시뮬레이션 설정이다(Docs/Design/ClothSimulation 2.4절, UE UChaosClothConfig —
// CC/Public/ChaosCloth/ChaosClothConfig.h:56–505). 기본값은 UE와 같다. 단위는 cm·kg·s다.
namespace rocks {

// UE 기본 중력 가속도(cm/s²)다(UE UChaosClothConfig::Gravity).
inline constexpr float ClothDefaultGravityZ = -980.665f;

// 설정 무리는 UE와 같다(질량·탄성·tether·충돌·감쇠·공기·중력·압력·anim drive·관성). UE skeletal
// 경로가 solver에 넘기지 않는 칸(volumeStiffness·shapeTargetStiffness·useTetrahedralConstraints·
// useThinShellVolumeConstraints)은 가져오기 왕복을 위해 두지만 구속을 만들지 않는다 —
// FindUnsupportedClothSettings(ClothUnsupportedSettings.h)가 기본값이 아닌 칸을 알려 준다(1.3절).
// 그 칸은 UE처럼 편집 칸이 아니다(15.2절).
//
// 편집 메타데이터(범주 이름·강제 범위 Min·Max·끌기 범위 SliderMin·SliderMax·켜짐 조건 EnableIf·
// InlineToggle)는 UE UPROPERTY meta와 같다(15.2절 CX9a). 범위는 편집기 쓰기만 자른다 — 로드·실행
// 중 쓰기는 자르지 않는다.
//
// 사용 예:
//   ClothConfig config;
//   config.massMode = ClothMassMode::TotalMass;
//   config.totalMass = 1.0f;
//
// 스레드: 값 타입이다(동기화 없음).
ROCKS_STRUCT()
struct ClothConfig {
    ROCKS_GENERATED_BODY()

    // ---- 질량 ----
    ROCKS_PROPERTY(Edit, Category = "Mass Properties")
    ClothMassMode massMode = ClothMassMode::Density;
    // kg.
    ROCKS_PROPERTY(Edit, Category = "Mass Properties", Min = 0, SliderMin = 0.000001,
                   SliderMax = 0.001, EnableIf = "massMode == ClothMassMode::UniformMass")
    float uniformMass = 0.00015f;
    // kg.
    ROCKS_PROPERTY(Edit, Category = "Mass Properties", Min = 0, SliderMin = 0.001, SliderMax = 10,
                   EnableIf = "massMode == ClothMassMode::TotalMass")
    float totalMass = 0.5f;
    // kg/m².
    ROCKS_PROPERTY(Edit, Category = "Mass Properties", Min = 0, SliderMin = 0.001, SliderMax = 1,
                   EnableIf = "massMode == ClothMassMode::Density")
    float density = 0.35f;
    // 편집 칸이 아니다(UE UPROPERTY() — ChaosClothConfig.h:123).
    ROCKS_PROPERTY() float minPerParticleMass = 0.0001f;

    // ---- 탄성 ----
    ROCKS_PROPERTY(Edit, Category = "Material Properties", DisplayName = "Edge Stiffness", Min = 0,
                   Max = 1, SliderMin = 0, SliderMax = 1)
    ClothWeightedValue edgeStiffnessWeighted{1.0f, 1.0f};
    ROCKS_PROPERTY(Edit, Category = "Material Properties", DisplayName = "Bending Stiffness",
                   Min = 0, Max = 1, SliderMin = 0, SliderMax = 1)
    ClothWeightedValue bendingStiffnessWeighted{1.0f, 1.0f};
    ROCKS_PROPERTY(Edit, Category = "Material Properties") bool useBendingElements = false;
    ROCKS_PROPERTY(Edit, Category = "Material Properties", DisplayName = "Buckling Ratio", Min = 0,
                   Max = 1, SliderMin = 0, SliderMax = 1, EnableIf = "useBendingElements")
    float bucklingRatio = 0.0f;
    ROCKS_PROPERTY(Edit, Category = "Material Properties", DisplayName = "Buckling Stiffness",
                   Min = 0, Max = 1, SliderMin = 0, SliderMax = 1, EnableIf = "useBendingElements")
    ClothWeightedValue bucklingStiffnessWeighted{1.0f, 1.0f};
    ROCKS_PROPERTY(Edit, Category = "Material Properties", Min = 0, Max = 1, SliderMin = 0,
                   SliderMax = 1, EnableIf = "useBendingElements")
    ClothWeightedValue flatnessRatio{0.0f, 1.0f};
    ROCKS_PROPERTY(Edit, Category = "Material Properties", DisplayName = "Area Stiffness", Min = 0,
                   Max = 1, SliderMin = 0, SliderMax = 1)
    ClothWeightedValue areaStiffnessWeighted{1.0f, 1.0f};
    // UE skeletal 경로 미사용(1.3절). 편집 칸이 아니다(UE UPROPERTY() — ChaosClothConfig.h:186).
    ROCKS_PROPERTY() float volumeStiffness = 0.0f;

    // ---- 장거리 부착 ----
    ROCKS_PROPERTY(Edit, Category = "Long Range Attachment", Min = 0, Max = 1, SliderMin = 0,
                   SliderMax = 1)
    ClothWeightedValue tetherStiffness{1.0f, 1.0f};
    ROCKS_PROPERTY(Edit, Category = "Long Range Attachment", Min = 0.01, Max = 10, SliderMin = 1,
                   SliderMax = 1.1)
    ClothWeightedValue tetherScale{1.0f, 1.0f};
    ROCKS_PROPERTY(Edit, Category = "Long Range Attachment") bool useGeodesicDistance = true;

    // ---- 모양 ----
    // UE skeletal 경로 미사용(1.3절). 편집 칸이 아니다(UE UPROPERTY() — ChaosClothConfig.h:222).
    ROCKS_PROPERTY() float shapeTargetStiffness = 0.0f;

    // ---- 충돌 ----
    // cm.
    ROCKS_PROPERTY(Edit, Category = "Collision Properties", Min = 0, Max = 1000, SliderMin = 0,
                   SliderMax = 100)
    float collisionThickness = 1.0f;
    ROCKS_PROPERTY(Edit, Category = "Collision Properties", Min = 0, Max = 10, SliderMin = 0,
                   SliderMax = 1)
    float frictionCoefficient = 0.8f;
    ROCKS_PROPERTY(Edit, Category = "Collision Properties", DisplayName = "Use CCD")
    bool useCcd = false;
    ROCKS_PROPERTY(Edit, Category = "Collision Properties") bool useSelfCollisions = false;
    ROCKS_PROPERTY(Edit, Category = "Collision Properties", Min = 0, Max = 1000, SliderMin = 0,
                   SliderMax = 100, EnableIf = "useSelfCollisions")
    float selfCollisionThickness = 2.0f;
    ROCKS_PROPERTY(Edit, Category = "Collision Properties", Min = 0, Max = 10, SliderMin = 0,
                   SliderMax = 1, EnableIf = "useSelfCollisions")
    float selfCollisionFriction = 0.0f;
    ROCKS_PROPERTY(Edit, Category = "Collision Properties", EnableIf = "useSelfCollisions")
    bool useSelfIntersections = false;
    ROCKS_PROPERTY(Edit, Category = "Collision Properties", EnableIf = "!useSelfCollisions")
    bool useSelfCollisionSpheres = false;
    ROCKS_PROPERTY(Edit, Category = "Collision Properties", Min = 0, Max = 1000, SliderMin = 0,
                   SliderMax = 100, EnableIf = "!useSelfCollisions && useSelfCollisionSpheres")
    float selfCollisionSphereRadius = 0.5f;
    ROCKS_PROPERTY(Edit, Category = "Collision Properties", Min = 0, Max = 1000, SliderMin = 0,
                   SliderMax = 100, EnableIf = "!useSelfCollisions && useSelfCollisionSpheres")
    float selfCollisionSphereStiffness = 1.0f;
    ROCKS_PROPERTY(Edit, Category = "Collision Properties", Min = 1,
                   EnableIf = "!useSelfCollisions && useSelfCollisionSpheres")
    float selfCollisionSphereRadiusCullMultiplier = 1.0f;
    ROCKS_PROPERTY(Edit, Category = "Collision Properties") bool useLegacyBackstop = false;

    // ---- 감쇠 ----
    ROCKS_PROPERTY(Edit, Category = "Environmental Properties", Min = 0, Max = 1, SliderMin = 0,
                   SliderMax = 1)
    float dampingCoefficient = 0.01f;
    ROCKS_PROPERTY(Edit, Category = "Environmental Properties", Min = 0, Max = 1, SliderMin = 0,
                   SliderMax = 1)
    float localDampingCoefficient = 0.0f;

    // ---- 공기 ----
    ROCKS_PROPERTY(Edit, Category = "Environmental Properties") bool usePointBasedWindModel = false;
    ROCKS_PROPERTY(Edit, Category = "Environmental Properties", Min = 0, Max = 10, SliderMin = 0,
                   SliderMax = 1, EnableIf = "!usePointBasedWindModel")
    ClothWeightedValue drag{0.035f, 1.0f};
    ROCKS_PROPERTY(Edit, Category = "Environmental Properties", InlineToggle)
    bool enableOuterDrag = false;
    ROCKS_PROPERTY(Edit, Category = "Environmental Properties", Min = 0, Max = 10, SliderMin = 0,
                   SliderMax = 1, EnableIf = "enableOuterDrag")
    ClothWeightedValue outerDrag{0.035f, 1.0f};
    ROCKS_PROPERTY(Edit, Category = "Environmental Properties", Min = 0, Max = 10, SliderMin = 0,
                   SliderMax = 1, EnableIf = "!usePointBasedWindModel")
    ClothWeightedValue lift{0.035f, 1.0f};
    ROCKS_PROPERTY(Edit, Category = "Environmental Properties", InlineToggle)
    bool enableOuterLift = false;
    ROCKS_PROPERTY(Edit, Category = "Environmental Properties", Min = 0, Max = 10, SliderMin = 0,
                   SliderMax = 1, EnableIf = "enableOuterLift")
    ClothWeightedValue outerLift{0.035f, 1.0f};

    // ---- 중력 ----
    ROCKS_PROPERTY(Edit, Category = "Environmental Properties", InlineToggle)
    bool useGravityOverride = false;
    ROCKS_PROPERTY(Edit, Category = "Environmental Properties") float gravityScale = 1.0f;
    // cm/s²(useGravityOverride일 때).
    ROCKS_PROPERTY(Edit, Category = "Environmental Properties", EnableIf = "useGravityOverride")
    Vec3 gravity{0.0f, 0.0f, ClothDefaultGravityZ};

    // ---- 압력 ----
    ROCKS_PROPERTY(Edit, Category = "Environmental Properties", Min = -100, Max = 100,
                   SliderMin = -10, SliderMax = 10)
    ClothWeightedValue pressure{0.0f, 1.0f};

    // ---- anim drive ----
    ROCKS_PROPERTY(Edit, Category = "Animation Properties", Min = 0, Max = 1, SliderMin = 0,
                   SliderMax = 1)
    ClothWeightedValue animDriveStiffness{0.0f, 1.0f};
    ROCKS_PROPERTY(Edit, Category = "Animation Properties", Min = 0, Max = 1, SliderMin = 0,
                   SliderMax = 1)
    ClothWeightedValue animDriveDamping{0.0f, 1.0f};

    // ---- 관성 ----
    ROCKS_PROPERTY(Edit, Category = "Animation Properties")
    ClothSimulationSpace velocityScaleSpace = ClothSimulationSpace::ReferenceBoneSpace;
    ROCKS_PROPERTY(Edit, Category = "Animation Properties", Min = 0, Max = 1, SliderMin = 0,
                   SliderMax = 1)
    Vec3 linearVelocityScale{0.75f, 0.75f, 0.75f};
    ROCKS_PROPERTY(Edit, Category = "Animation Properties", InlineToggle)
    bool enableLinearVelocityClamping = false;
    // cm/s.
    ROCKS_PROPERTY(Edit, Category = "Animation Properties", Min = 0,
                   EnableIf = "enableLinearVelocityClamping")
    Vec3 maxLinearVelocity{1000.0f, 1000.0f, 1000.0f};
    ROCKS_PROPERTY(Edit, Category = "Animation Properties", InlineToggle)
    bool enableLinearAccelerationClamping = false;
    // cm/s².
    ROCKS_PROPERTY(Edit, Category = "Animation Properties", Min = 0,
                   EnableIf = "enableLinearAccelerationClamping")
    Vec3 maxLinearAcceleration{60000.0f, 60000.0f, 60000.0f};
    ROCKS_PROPERTY(Edit, Category = "Animation Properties", Min = 0, Max = 1, SliderMin = 0,
                   SliderMax = 1)
    float angularVelocityScale = 0.75f;
    ROCKS_PROPERTY(Edit, Category = "Animation Properties", InlineToggle)
    bool enableAngularVelocityClamping = false;
    ROCKS_PROPERTY(Edit, Category = "Animation Properties", Min = 0,
                   EnableIf = "enableAngularVelocityClamping")
    float maxAngularVelocity = 200.0f;
    ROCKS_PROPERTY(Edit, Category = "Animation Properties", InlineToggle)
    bool enableAngularAccelerationClamping = false;
    ROCKS_PROPERTY(Edit, Category = "Animation Properties", Min = 0,
                   EnableIf = "enableAngularAccelerationClamping")
    float maxAngularAcceleration = 12000.0f;
    ROCKS_PROPERTY(Edit, Category = "Animation Properties")
    ClothFictitiousForces fictitiousForcesModel = ClothFictitiousForces::FullScale;
    ROCKS_PROPERTY(Edit, Category = "Animation Properties", Min = 0, Max = 2, SliderMin = 0,
                   SliderMax = 1, EnableIf = "fictitiousForcesModel != ClothFictitiousForces::None")
    float fictitiousAngularScale = 1.0f;

    // ---- UE skeletal 경로 미사용(1.3절) — 편집 칸이 아니다(UE UPROPERTY() — :495–500) ----
    ROCKS_PROPERTY() bool useTetrahedralConstraints = false;
    ROCKS_PROPERTY() bool useThinShellVolumeConstraints = false;
};

} // namespace rocks
