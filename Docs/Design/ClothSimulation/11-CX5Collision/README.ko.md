# 천 시뮬레이션 — 11. CX5 세부: 충돌

[목차](../README.ko.md)

## 11. CX5 세부: 충돌

3.8절(CX5)을 원본 식·순서로 적는다(개정 35, CX5b 개정 36, CX5c 개정 37, CX5d 개정 39, CX5d1 개정 40, CX5d2 개정 41, CX5d3 개정 42, CX5e 개정 43, CX5e1 개정 44, CX5e2 개정 45, CX5f 개정 46, CX5f1 개정 47, CX5f2 개정 48, CX5f3 설계 개정 49, CX5f3 개정 50).

- 옮기는 원본은 legacy `FPBDEvolution` 경로다(3.2절).
  - 충돌 자료 꺼내기·형상 목록: `FClothingSimulationCollider::ExtractPhysicsAssetCollision`·`FLODData::Add`·`FLODData::Update`·`Add`·`PreUpdate`·`Update`(`CC/Private/ChaosCloth/ChaosClothingSimulationCollider.cpp:69–420, 428–495, 539–792, 833–978`).
  - 외부 충돌: `FClothCollisionSource::ExtractCollisions`(`SMCP:173–292`), `FEnvironmentalCollisions`(`E/Private/PhysicsEngine/EnvironmentalCollisions.cpp:19–365`).
  - 충돌 입자 상태: `FClothingSimulationSolver`의 충돌 입자 함수(`ChaosClothingSimulationSolver.cpp:338–354` 시간 보간, `:804–916` 범위·켜기·시작 pose, `:1899–1916` 시뮬레이션 전 변환, `:2143` 앞뒤 맞바꾸기).
  - 입자 충돌 규칙: `FPBDEvolution::AdvanceOneTimeStep`(`Chaos/Private/Chaos/PBDEvolution.cpp:545–650`), `FPerParticlePBDCollisionConstraint::ApplyHelper`(`PerParticlePBDCollisionConstraint.cpp`), `FPerParticlePBDCCDCollisionConstraint::ApplyRangeHelper`(`PerParticlePBDCCDCollisionConstraint.h`).
  - 형상 식: Chaos `TSphere`·`FCapsule`·`FTaperedCapsule`·`TBox`(`TAABB`)·`FConvex`·`FImplicitObject::FindClosestIntersection`(각 헤더와 `ImplicitObject.cpp:183–290`).
- 9장 머리 규칙(ISPC 갈래 제외, 수학 함수)과 10장 머리의 UE 수학 도우미 정의를 그대로 쓴다. UE 기본 빌드의 입자 충돌은 ISPC 갈래(`bChaos_PerParticleCollision_ISPC_Enabled`)지만 C++ 갈래를 옮긴다(9장 머리 — 같은 식).

절 목차:

- [11.1 단계 나눔](11.01-Stages.ko.md)
- [11.2 CX5a — 충돌 자료 꺼내기·형상 목록](11.02-CX5aCollisionData.ko.md)
- [11.3 CX5b — 충돌 입자 상태](11.03-CX5bCollisionParticles.ko.md)
- [11.4 CX5c — 입자 충돌 규칙](11.04-CX5cParticleCollision.ko.md)
- [11.5 CX5d — convex](11.05-CX5dConvex.ko.md)
- [11.6 CX5e — CCD 충돌 규칙](11.06-CX5eCcd.ko.md)
- [11.7 CX5f — 외부 충돌](11.07-CX5fExternal.ko.md)
