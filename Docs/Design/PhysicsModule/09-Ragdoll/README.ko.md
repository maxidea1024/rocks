# 물리 모듈 — 9. physics asset과 래그돌(PH9)

[목차](../README.ko.md)

이 장은 UE `UPhysicsAsset`과 `USkeletalMeshComponent`의 래그돌 물리 상태를 Rocks에 들이는 설계다.

- **PhysicsAsset**: 뼈마다 body 설정, 뼈 사이 constraint 설정, 서로 충돌하지 않는 body 쌍을 담는다.
- **래그돌 물리 상태**: UE `InitArticulated`·`Bodies`·`Constraints`·`PhysicsBlendWeight`에 해당한다.
- 물리 단계표에 후속으로 적어 둔 "ragdoll(CM7)" 자리를 채운다.
- 컴포넌트 세션의 CM14 `PhysicalAnimationComponent`(UE `UPhysicalAnimationComponent`)가 이 장의 에셋과 body 접점을 쓴다.
- 역할(2026-12-09 사용자 지시 "순서대로"): 물리 세션이 에셋·장면·SkeletalMeshComponent 물리 상태를, 컴포넌트 세션이 CM14를 맡는다.

| 절 | 파일 |
|---|---|
| 9.1 UE 동작 | [09.01-UeBehavior.ko.md](09.01-UeBehavior.ko.md) |
| 9.2 데이터 이동(PH9a) | [09.02-DataMove.ko.md](09.02-DataMove.ko.md) |
| 9.3 PhysicsAsset 에셋(PH9b) | [09.03-PhysicsAsset.ko.md](09.03-PhysicsAsset.ko.md) |
| 9.4 장면 확장(PH9c) | [09.04-SceneExtension.ko.md](09.04-SceneExtension.ko.md) |
| 9.5 SkeletalMeshComponent 래그돌 상태(PH9d) | [09.05-RagdollState.ko.md](09.05-RagdollState.ko.md) |
| 9.5 래그돌 상태 — 단계별 구현 | [09.05a-RagdollImplementation.ko.md](09.05a-RagdollImplementation.ko.md) |
| 9.6 CM14 접점 | [09.06-Cm14.ko.md](09.06-Cm14.ko.md) |
| 9.7 단계 | [09.07-Stages.ko.md](09.07-Stages.ko.md) |
| 9.8 UE와 다른 점·미룬 것 | [09.08-UeDifferences.ko.md](09.08-UeDifferences.ko.md) |
| 9.9 미룬 항목 하기(PH9e2–) | [09.09-DeferredItems.ko.md](09.09-DeferredItems.ko.md) |
| 9.9 미룬 항목 하기(9.9.5절부터) | [09.09a-DeferredItemsLater.ko.md](09.09a-DeferredItemsLater.ko.md) |
