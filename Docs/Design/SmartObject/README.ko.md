# Rocks Smart Object 상세 설계

기준일: 2026-12-26, 개정 14(SMO9 구현과 리뷰 반영. 개정 13 SMO9 설계 — 8장. 개정 12 편집기와 디버거가 읽는 함수, 개정 11 다시 저장된 정의를 쓰는 때). 상태: SMO0–SMO9 구현(SMO9는 빌드·시험 전).

이 문서 묶음은 [컴포넌트 도입](../ComponentCatalog/09-Plugins.ko.md) 9절 선행 CR47(Smart Object)의 상세 설계다. CR47은 묶음 CM26(StateTree·Smart Object 컴포넌트)의 선행이다. 예: 벤치에 "앉기" 자리 셋을 두면, AI가 빈자리를 찾아 예약하고, 자리로 걸어가 앉는 StateTree를 돌리고, 끝나면 자리를 비운다.

근거 문서:

- [전체 구현 계획](../EngineImplementationPlan.ko.md) 24.3절("SmartObject는 interaction definition·slot·예약 token·접근 경로·중단 사유를 정의한다. slot owner가 unload되면 예약·AI task를 취소한다").
- [StateTree](../StateTree/README.ko.md) 12장(World 접근·스키마·AI task), [AI 런타임](../AiRuntime/README.ko.md) 7장(AI task)·11–13장(EQS).
- [태그 사전](../TagDictionary.ko.md) 8절(태그 질의), [공간 색인](../SpatialIndex.ko.md).
- UE 5.8 원본(로컬 클론). 경로 약어: `WC/` = `Engine/Plugins/Runtime/WorldConditions/Source/WorldConditions/`, `SOM/` = `Engine/Plugins/Runtime/SmartObjects/Source/SmartObjectsModule/`, `GI/` = `Engine/Plugins/Runtime/GameplayInteractions/Source/GameplayInteractionsModule/`, `GBS/` = `Engine/Plugins/Runtime/GameplayBehaviorSmartObjects/Source/GameplayBehaviorSmartObjectsModule/`.

| 장 | 내용 |
|---|---|
| [1. 범위·모듈·단계·결정](01-ScopeModulesStages.ko.md) | 범위, 모듈 셋, 이름 대응, 단계 SMO0–SMO9, 결정 SMOD1–, 개정 이력 |
| [2. World condition](02-WorldConditions.ko.md) | SMO1 — 조건 식의 저장·만들기·평가, 문맥 data, 결과 캐시와 무효화, 활성화 실패, 시험 |
| [3. 정의 에셋](03-Definition.ko.md) | SMO2 — `SmartObjectDefinition`, 슬롯, 태그 정책, 행동 정의, 실행 사본, 검사, 시험 |
| [4. 실행 상태와 subsystem](04-RuntimeSubsystem.ko.md) | SMO3·SMO4 — handle, 슬롯 상태, 등록·예약·점유·해제, 켜고 끄기, 태그, event, 찾기, 컴포넌트, 선택 조건, 시험 |
| [5. 입구와 자리 검증](05-Entrances.ko.md) | SMO5 — annotation, 검증 filter, 입구 찾기 순서, 시험 |
| [6. 상호작용 실행](06-Interaction.ko.md) | SMO6 — StateTree 행동 정의와 스키마, 노드, AI task, behavior tree task, 중단, 시험 |
| [7. EQS·스크립트·매개변수·모음](07-EqsScriptCollection.ko.md) | SMO7·SMO8 — EQS 생성기, Sparks 함수, 정의 매개변수, 언로드돼도 남는 객체 |
| [8. 그리기와 시험](08-DrawingTesting.ko.md) | SMO9 — 자리 표시, 편집 World에서 돌리기, 콘솔 명령, 시험용 Actor |
