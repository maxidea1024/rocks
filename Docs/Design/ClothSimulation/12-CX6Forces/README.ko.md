# 천 시뮬레이션 — 12. CX6 세부: 공기역학·자기 충돌

[목차](../README.ko.md)

## 12. CX6 세부: 공기역학·자기 충돌

3.9절(바람·공기역학)과 3.10절(자기 충돌)을 원본 식·순서로 적는다(CX6a 설계 개정 51, 구현 개정 52. CX6b1 설계 개정 53, 구현 개정 54. CX6b2 설계 개정 55, 구현 개정 56. CX6b3 설계 개정 57, 구현 개정 58).

- 옮기는 원본은 legacy `FPBDEvolution` 경로다(3.2절).
  - 속도장(공기역학 쪽): `Softs::FVelocityAndPressureField`(`C/Public/Chaos/VelocityField.h:22–25, 155–163, 228–259`, `C/Private/Chaos/VelocityField.cpp:27–166, 377–413, 427–599`). 압력 쪽과 자료 구조는 9.7절이 이미 옮겼다(CXD23).
  - 바람 입력: `FClothingSimulation::Simulate_AnyThread`(`CC/Private/ChaosCloth/ChaosClothingSimulation.cpp:601`), `FClothingSimulationSolver::SetWindVelocity`(`ChaosClothingSimulationSolver.cpp:1511–1515`), 문맥 바람(`SMCP:3242–3266` `GetWindForCloth_GameThread`).
  - 천 Update의 바람·공기 값(`ChaosClothingSimulationCloth.cpp:1186–1203`)과 설정 변환(`ChaosClothingSimulationConfig.cpp:180–206`).
  - 점 기반 바람: `FClothingSimulationSolver::AddExternalForces` 힘 함수의 `bUseLegacyWind` 갈래(`ChaosClothingSimulationSolver.cpp:1633–1692`).
  - 자기 충돌 구: `Softs::FPBDSelfCollisionSphereConstraints`(`C/Private/Chaos/PBDSelfCollisionSphereConstraints.cpp`), 점 공간 해시 `TSpatialHashGridPoints`(`C/Public/Chaos/HierarchicalSpatialHash.h`), 등록 `FClothConstraints::CreateSelfCollisionConstraints`(`CC/Private/ChaosCloth/ChaosClothConstraints.cpp:505–556`).
- 9장 머리 규칙(ISPC 갈래 제외, 수학 함수)과 10장 머리의 UE 수학 도우미 정의를 그대로 쓴다. 속도장 힘은 UE 기본 빌드에서 map이 없으면 ISPC 갈래(`bChaos_VelocityField_ISPC_Enabled`)지만 C++ 갈래를 옮긴다(9.7.3절과 같다).
- UE 수학 도우미 더하기:
  - `FMath::Max(a, b)` = (b < a) ? a : b, `FMath::Min(a, b)` = (a < b) ? a : b다(`GenericPlatformMath.h:944–971`). float·double을 섞으면 double로 넓혀 같은 식이다(`MIX_FLOATS_2_ARGS`).
  - `FMath::Abs(a)`는 float·double 특수화로 `fabsf`·`fabs`다(`GenericPlatformMath.h:1346–1356`). 부호 bit만 지운다 — −0은 +0, NaN도 부호가 지워진다. Rocks는 `math::Abs`(같은 bit 연산)다(개정 85).
  - `TVector<T>::Normalize(Tolerance = UE_SMALL_NUMBER)`: 제곱합 = (x² + y²) + z²가 Tolerance보다 크면(strict) 성분마다 × `InvSqrt`(제곱합)하고 참, 아니면 그대로 거짓이다(`Core/Public/Math/Vector.h:1765–1775`). `UE_SMALL_NUMBER`는 float 1e-8f라 double에서는 (double)1e-8f다. double `InvSqrt`는 SSE2 sqrt 뒤 1을 나눈다(`UnrealPlatformMathSSE.h:35–44`).

절 목차:

- [12.1 단계 나눔](12.01-Stages.ko.md)
- [12.2 CX6a — 공기역학·바람](12.02-CX6aAerodynamics.ko.md)
- [12.3 CX6b1 — 자기 충돌 구](12.03-CX6b1SelfCollisionSpheres.ko.md)
- [12.4 CX6b2 — collision spring](12.04-CX6b2CollisionSprings.ko.md)
- [12.5 CX6b3 — 엉킴 풀기](12.05-CX6b3SelfIntersections.ko.md)
