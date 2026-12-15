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
    ROCKS_PROPERTY(Edit, Category = "Mass") ClothMassMode massMode = ClothMassMode::Density;
    // kg.
    ROCKS_PROPERTY(Edit, Category = "Mass") float uniformMass = 0.00015f;
    // kg.
    ROCKS_PROPERTY(Edit, Category = "Mass") float totalMass = 0.5f;
    // kg/m².
    ROCKS_PROPERTY(Edit, Category = "Mass") float density = 0.35f;
    ROCKS_PROPERTY(Edit, Category = "Mass") float minPerParticleMass = 0.0001f;

    // ---- 탄성 ----
    ROCKS_PROPERTY(Edit, Category = "Material")
    ClothWeightedValue edgeStiffnessWeighted {
        1.0f,
        1.0f
    };
    ROCKS_PROPERTY(Edit, Category = "Material")
    ClothWeightedValue bendingStiffnessWeighted{1.0f, 1.0f};
    ROCKS_PROPERTY(Edit, Category = "Material") bool useBendingElements = false;
    ROCKS_PROPERTY(Edit, Category = "Material") float bucklingRatio = 0.0f;
    ROCKS_PROPERTY(Edit, Category = "Material")
    ClothWeightedValue bucklingStiffnessWeighted{1.0f, 1.0f};
    ROCKS_PROPERTY(Edit, Category = "Material") ClothWeightedValue flatnessRatio { 0.0f, 1.0f };
    ROCKS_PROPERTY(Edit, Category = "Material")
    ClothWeightedValue areaStiffnessWeighted {
        1.0f,
        1.0f
    };
    // UE skeletal 경로 미사용(1.3절).
    ROCKS_PROPERTY(Edit, Category = "Material") float volumeStiffness = 0.0f;

    // ---- 장거리 부착 ----
    ROCKS_PROPERTY(Edit, Category = "Long Range Attachment")
    ClothWeightedValue tetherStiffness{1.0f, 1.0f};
    ROCKS_PROPERTY(Edit, Category = "Long Range Attachment")
    ClothWeightedValue tetherScale{1.0f, 1.0f};
    ROCKS_PROPERTY(Edit, Category = "Long Range Attachment") bool useGeodesicDistance = true;

    // ---- 모양 ----
    // UE skeletal 경로 미사용(1.3절).
    ROCKS_PROPERTY(Edit, Category = "Shape Target") float shapeTargetStiffness = 0.0f;

    // ---- 충돌 ----
    // cm.
    ROCKS_PROPERTY(Edit, Category = "Collision") float collisionThickness = 1.0f;
    ROCKS_PROPERTY(Edit, Category = "Collision") float frictionCoefficient = 0.8f;
    ROCKS_PROPERTY(Edit, Category = "Collision", DisplayName = "Use CCD") bool useCcd = false;
    ROCKS_PROPERTY(Edit, Category = "Collision") bool useSelfCollisions = false;
    ROCKS_PROPERTY(Edit, Category = "Collision") float selfCollisionThickness = 2.0f;
    ROCKS_PROPERTY(Edit, Category = "Collision") float selfCollisionFriction = 0.0f;
    ROCKS_PROPERTY(Edit, Category = "Collision") bool useSelfIntersections = false;
    ROCKS_PROPERTY(Edit, Category = "Collision") bool useSelfCollisionSpheres = false;
    ROCKS_PROPERTY(Edit, Category = "Collision") float selfCollisionSphereRadius = 0.5f;
    ROCKS_PROPERTY(Edit, Category = "Collision") float selfCollisionSphereStiffness = 1.0f;
    ROCKS_PROPERTY(Edit, Category = "Collision")
    float selfCollisionSphereRadiusCullMultiplier = 1.0f;
    ROCKS_PROPERTY(Edit, Category = "Collision") bool useLegacyBackstop = false;

    // ---- 감쇠 ----
    ROCKS_PROPERTY(Edit, Category = "Damping") float dampingCoefficient = 0.01f;
    ROCKS_PROPERTY(Edit, Category = "Damping") float localDampingCoefficient = 0.0f;

    // ---- 공기 ----
    ROCKS_PROPERTY(Edit, Category = "Aerodynamics") bool usePointBasedWindModel = false;
    ROCKS_PROPERTY(Edit, Category = "Aerodynamics") ClothWeightedValue drag { 0.035f, 1.0f };
    ROCKS_PROPERTY(Edit, Category = "Aerodynamics") bool enableOuterDrag = false;
    ROCKS_PROPERTY(Edit, Category = "Aerodynamics") ClothWeightedValue outerDrag { 0.035f, 1.0f };
    ROCKS_PROPERTY(Edit, Category = "Aerodynamics") ClothWeightedValue lift { 0.035f, 1.0f };
    ROCKS_PROPERTY(Edit, Category = "Aerodynamics") bool enableOuterLift = false;
    ROCKS_PROPERTY(Edit, Category = "Aerodynamics") ClothWeightedValue outerLift { 0.035f, 1.0f };

    // ---- 중력 ----
    ROCKS_PROPERTY(Edit, Category = "Gravity") bool useGravityOverride = false;
    ROCKS_PROPERTY(Edit, Category = "Gravity") float gravityScale = 1.0f;
    // cm/s²(useGravityOverride일 때).
    ROCKS_PROPERTY(Edit, Category = "Gravity") Vec3 gravity { 0.0f, 0.0f, ClothDefaultGravityZ };

    // ---- 압력 ----
    ROCKS_PROPERTY(Edit, Category = "Pressure") ClothWeightedValue pressure { 0.0f, 1.0f };

    // ---- anim drive ----
    ROCKS_PROPERTY(Edit, Category = "Animation Properties")
    ClothWeightedValue animDriveStiffness{0.0f, 1.0f};
    ROCKS_PROPERTY(Edit, Category = "Animation Properties")
    ClothWeightedValue animDriveDamping{0.0f, 1.0f};

    // ---- 관성 ----
    ROCKS_PROPERTY(Edit, Category = "Animation Properties")
    ClothSimulationSpace velocityScaleSpace = ClothSimulationSpace::ReferenceBoneSpace;
    ROCKS_PROPERTY(Edit, Category = "Animation Properties")
    Vec3 linearVelocityScale{0.75f, 0.75f, 0.75f};
    ROCKS_PROPERTY(Edit, Category = "Animation Properties")
    bool enableLinearVelocityClamping = false;
    // cm/s.
    ROCKS_PROPERTY(Edit, Category = "Animation Properties")
    Vec3 maxLinearVelocity{1000.0f, 1000.0f, 1000.0f};
    ROCKS_PROPERTY(Edit, Category = "Animation Properties")
    bool enableLinearAccelerationClamping = false;
    // cm/s².
    ROCKS_PROPERTY(Edit, Category = "Animation Properties")
    Vec3 maxLinearAcceleration{60000.0f, 60000.0f, 60000.0f};
    ROCKS_PROPERTY(Edit, Category = "Animation Properties") float angularVelocityScale = 0.75f;
    ROCKS_PROPERTY(Edit, Category = "Animation Properties")
    bool enableAngularVelocityClamping = false;
    ROCKS_PROPERTY(Edit, Category = "Animation Properties") float maxAngularVelocity = 200.0f;
    ROCKS_PROPERTY(Edit, Category = "Animation Properties")
    bool enableAngularAccelerationClamping = false;
    ROCKS_PROPERTY(Edit, Category = "Animation Properties") float maxAngularAcceleration = 12000.0f;
    ROCKS_PROPERTY(Edit, Category = "Animation Properties")
    ClothFictitiousForces fictitiousForcesModel = ClothFictitiousForces::FullScale;
    ROCKS_PROPERTY(Edit, Category = "Animation Properties") float fictitiousAngularScale = 1.0f;

    // ---- UE skeletal 경로 미사용(1.3절) ----
    ROCKS_PROPERTY(Edit, Category = "Unsupported") bool useTetrahedralConstraints = false;
    ROCKS_PROPERTY(Edit, Category = "Unsupported") bool useThinShellVolumeConstraints = false;
};

} // namespace rocks
