# 천 시뮬레이션 — 13. CX7 세부: SkeletalMeshComponent 연결

[목차](../README.ko.md)

## 13. CX7 세부: SkeletalMeshComponent 연결

4장(컴포넌트·tick)을 원본 순서로 적는다(CX7 단계 나눔·CX7a 설계 개정 59).

- 옮기는 원본은 UE SkeletalMeshComponent의 천 경로다.
  - tick 항목: 생성자(`SMC:452–465`), 등록(`SMC:735–835` — `RegisterComponentTickFunctions`·`SetComponentTickEnabled`·`RegisterClothTick`·`RegisterClothEndTick`), 진행 조건(`SMC:848–898`), `TickComponent`의 천 갈래(`SMC:2047–2075`).
  - 실행: `FSkeletalMeshComponentClothTickFunction::ExecuteTick`·`FSkeletalMeshComponentClothEndTickFunction::ExecuteTick`(`SMCP:79–113`), `TickClothing`·`UpdateClothStateAndSimulate`(`SMCP:3757–3847`), 기다림 판정(`SMCP:3705–3723`).
  - 만들기·지우기: `RecreateClothingActors`·`ReleaseAllClothingResources`(`SMCP:3132–3240`).
  - 충돌 원천: `AddClothCollisionSource`·`Remove…`·`Reset…`(`SMCP:3320–3417`), `UpdateClothTransformImp`·`UpdateClothTransform`(`SMCP:3461–3505`).
  - 결과: `GetCurrentClothingData_GameThread`·`_AnyThread`(`SMCP:3725–3755`), `GetUpdateClothSimulationData_AnyThread`(`SMCP:3849–3875`), bounds `AddClothingBounds`(`SMCP:3123–3130`).
- 경로 약어는 1.5절이다(`SMC` = `E/Private/Components/SkeletalMeshComponent.cpp`, `SMCP` = `E/Private/SkeletalMeshComponentPhysics.cpp`).

절 목차:

- [13.1 단계 나눔](13.01-Stages.ko.md)
- [13.2 CX7a — 보조 Tick 항목 기반](13.02-CX7aTickFunctions.ko.md)
- [13.3 CX7b — 천 인스턴스·tick·작업](13.03-CX7bInstance.ko.md)
- [13.4 CX7c — 충돌 원천·다시 모으기·환경](13.04-CX7cCollisionSources.ko.md)
- [13.5 CX7d — leader pose·렌더 값](13.05-CX7dLeaderRender.ko.md)
- [13.6 CX7e — interactor](13.06-CX7eInteractor.ko.md)
