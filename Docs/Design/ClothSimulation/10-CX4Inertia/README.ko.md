# 천 시뮬레이션 — 10. CX4 세부: solver 공간 이동·관성·teleport·LOD 전환

[목차](../README.ko.md)

## 10. CX4 세부: solver 공간 이동·관성·teleport·LOD 전환

3.5–3.7절(CX4)을 원본 식·순서로 적는다(개정 30).

- 옮기는 원본은 legacy `FPBDEvolution` 경로다(3.2절).
  - `FClothingSimulation::Simulate_AnyThread`(`CC/Private/ChaosCloth/ChaosClothingSimulation.cpp:567–640`).
  - `FClothingSimulationSolver::Update`·`SetReferenceVelocityScale`·`AddExternalForces`·`ApplyPreSimulationTransforms`(`ChaosClothingSimulationSolver.cpp:1129–1356, 1633–1892, 2116–2291`).
  - `FClothingSimulationCloth::Update`(`ChaosClothingSimulationCloth.cpp:987–1278`).
  - `FClothingSimulationMesh::Update`·`WrapDeformLOD`(`ChaosClothingSimulationMesh.cpp:33–243`).
- 9장 머리 규칙(ISPC 갈래 제외, 수학 함수)을 따른다. double 값은 UE `FReal`(double) 연산 순서 그대로 double로 하고, float로 좁히는 자리도 UE와 같다.
- UE 수학 도우미(`Core/Public/Math/Quat.h`·`GenericPlatformMath.h`)는 다음과 같다.
  - `FMath::Acos(v)` = acos(clamp(v, −1, 1))다.
  - `FQuat::GetAngle()` = 2 × `Acos`(w)다.
  - `FQuat::GetRotationAxis()`(SIMD 갈래 `VectorNormalizeSafe`)는 (x, y, z)의 제곱합이 1e-8 이상이면 (x, y, z) × (1 / √제곱합), 아니면 (1, 0, 0)이다.
  - `FQuat(axis, angle)` = (axis × sin(angle / 2), cos(angle / 2))다. double은 근사 없는 sin·cos다(`UnrealMathUtility.h:801–806`).
  - `FQuat::Inverse()` = (−x, −y, −z, w)다.
  - `FQuat` 곱 A × B는 B 다음 A로 도는 회전이다(Core `Quaternion` 곱과 같은 식).
  - `IsNearlyZero()` = 모든 성분 |c| ≤ 1e-4다.
  - Chaos `FVec3`(double) ÷ 스칼라는 성분마다 나눈다(`ChaosCore/Public/Chaos/Vector.h:678–681`).

절 목차:

- [10.1 단계 나눔](10.01-Stages.ko.md)
- [10.2 CX4a — 문맥 값·reset·teleport·solver 원점 이동·그룹 변환](10.02-CX4aSpaceTeleport.ko.md)
- [10.3 CX4b — 기준 공간 속도·가속도 자르기](10.03-CX4bClamps.ko.md)
- [10.4 CX4c — 가상 힘(원심력)](10.04-CX4cFictitious.ko.md)
- [10.5 CX4d — LOD 전환 얹기(`WrapDeformLOD`)](10.05-CX4dLodWrap.ko.md)
