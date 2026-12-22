# Rocks StateTree 상세 설계

기준일: 2026-12-22, 개정 46(SR5a 표준 노드 설계 — 11장. 개정 45 SR4e 스키마의 선택 규칙 설계 — 10.12절. 개정 44 SR4d2 연결 에셋 바꾸기 설계 — 10.11절. 개정 43 SR4d1b LinkedAsset 상태 구현 — 10.10절. 개정 42 SR4c2 리뷰 반영 — 8.7절. 개정 41 SR4d LinkedAsset 상태 설계 — 10.10절 SRD86–SRD90. 개정 40 SR4c2b 세부 확정 — 8.7절. 개정 39 SR4c2b 매개변수에 든 property ref 설계 — 8.7절 SRD85. 개정 38 SR4c2a 연결 상태 매개변수 — 10.9절. 개정 37 SR4c1 여러 frame·Subtree·Linked 상태 구현 — 10.9절, 3–7·9장 반영. 개정 36 SR4c 연결 상태 설계 — 10.9절 SRD81–SRD84. 개정 35 SR4b2 실행 runtime data — 10.8절. 개정 34 SR4b1 property function — 10.7절 SRD77–SRD80, 3·5·7장 반영. 개정 33 SR4a utility·무작위 선택 — 10장 SRD74–SRD76, 3·4·7장 반영. 개정 32 SR3d 약한 실행 문맥·일정 tick 설계 — 9.13절 SRD71–SRD73. 개정 31 SR3c delegate 설계 — 9.12절 SRD68–SRD70. 개정 30 SR3b 전환 지연·실행 난수 구현 — 9.11절, 3·4·5장 반영. 개정 29 SR3b 설계 — 9.11절 SRD65–SRD67. 개정 28 SR3a event 구현 — 9장, 3·4·6·7·8장 반영. 개정 27 SR3 나눔과 SR3a event 설계 — 9장 SRD61–SRD64. 개정 26 SR2c3 property ref 구현 — 8.7절 SRD60, 3장 표. 개정 25 SR2c2 전역·상태 매개변수 구현 — 8.3–8.6절, 3·4·5·7장 반영. 개정 24 SR2c1 묶음 멤버의 값 자리 구현·리뷰 반영 — 8.2절, 2·7장 참조. 개정 23 SR2c 매개변수·property ref 설계 — 8장 SRD56–SRD59. 개정 22 SR2b3 리뷰 반영 — 7.8–7.10절. 개정 21 SR2b3 binding 실행 복사 — 7.8·7.9절 정정, 4장 4.17절. 개정 20 SR2b2 binding 컴파일 구현 — 7.4–7.7절, 1·3장 반영. 개정 19 SR2b1 Core 값 자리·용도 플래그 구현 결정 — 7.2·7.3절. 개정 18 SR2b property binding 설계 — 7장 SRD47–SRD55. 개정 17 SR2a 구현 결정 — 6장. 개정 16 SR2a 스키마·문맥 data·외부 data 설계 — 6장 SRD41–SRD46. 개정 15 SR1c 구현 리뷰 반영 — 5장 SRD40. 개정 14 SR1c 구현 정정 — 5장. 개정 13 SR1c 시작 인자·나눠 부르는 Tick·요청 API 설계 — 5장 SRD35–SRD39. 개정 12 SR1b 리뷰 반영 — 4장 SRD34, 평가 범위 버퍼 겹침·빈 활성·처리기 넘침 Fatal, fixture·시험 목록 정정. 개정 11 SR1b 구현 정정 — 4장 SRD32·SRD33. 개정 10 SR1b 실행기 핵심 설계 — 4장. 개정 9 SR1a 구현 결정 — 3.12절. 개정 8 SR1a 에셋·노드·컴파일·instance data 배치 설계 — 3장. 개정 7 SR0a2 컨테이너 설계 — 2.13절. 개정 6 SR0a1 리뷰 반영. 개정 5 2장 재확인 반영. 개정 4 2장 리뷰 반영. 개정 3 1장 리뷰 반영. 개정 2 SR0 매개변수 묶음 설계 — 2장. 개정 1 CR46 착수 — 범위·모듈·단계·결정, 1장).

이 문서 묶음은 [컴포넌트 도입](../ComponentCatalog/09-Plugins.ko.md) 9절 선행 CR46(StateTree 런타임)의 상세 설계다. CR46은 묶음 CM26(StateTree·Smart Object 컴포넌트)의 선행이고, [전체 구현 계획](../EngineImplementationPlan.ko.md) 24.1절 테이블 "StateTree / EQS / Smart Objects — P2 · M6–M7"에 해당한다. 구조와 기본값은 UE 5.8 `StateTree` 플러그인(`StateTreeModule`)과 `GameplayStateTree` 플러그인(`GameplayStateTreeModule`)을 따른다.

근거 문서:

- [전체 구현 계획](../EngineImplementationPlan.ko.md) 19절("State Tree·EQS·utility AI를 확장한다"), 24.1절 테이블.
- [컴포넌트 도입](../ComponentCatalog/09-Plugins.ko.md) 9절(CR46·CM26).
- [AI 런타임](../AiRuntime/README.ko.md)(`BrainComponent`·gameplay task·EQS·behavior tree — StateTree 컴포넌트와 AI task가 그 위에 선다).
- [엔진 런타임](../EngineRuntime/README.ko.md) 33장(컴포넌트 에셋 로드·공유 값), 39장(AI 컨트롤러).
- [외부 필드 저장소](../ExternalFieldStorage.ko.md) 21절(XF10 런타임 struct — 매개변수 묶음의 바탕).
- UE 5.8 원본(로컬 클론). 경로 약어: `ST/` = `Engine/Plugins/Runtime/StateTree/Source/StateTreeModule/`, `STE/` = `Engine/Plugins/Runtime/StateTree/Source/StateTreeEditorModule/`, `GST/` = `Engine/Plugins/Runtime/GameplayStateTree/Source/GameplayStateTreeModule/`, `PBU/` = `Engine/Plugins/Runtime/PropertyBindingUtils/Source/PropertyBindingUtils/`.

| 장 | 내용 |
|---|---|
| [1. 범위·모듈·단계·결정](01-ScopeModulesStages.ko.md) | 범위, 모듈 배치와 의존, 에셋과 World의 경계, 실행 모양 요약, 이름 대응, 단계 SR0–SR8, 결정 SRD1–, 개정 이력 |
| [2. 매개변수 묶음 `PropertyBag`](02-PropertyBag.ko.md) | SR0 — UE 대응, Rocks 모양, 서술과 값 종류·담기 규칙, 이름·id 규칙, 배치 테이블과 수명, 저장(wire 19), 경로·텍스트, UE와 다른 점, 나눔(SR0a·SR0b), 결정 SRD11–SRD15, 시험, SR0a1 구현 결정, SR0a2 컨테이너 설계 |
| [3. 에셋·노드·컴파일·instance data 배치](03-AssetCompile.ko.md) | SR1a — SR1 나눔(SR1a·SR1b·SR1c), 모듈 골격, enum·handle, 에셋·상태·전환, 에셋 노드와 실행 노드, 컴파일 순서와 진단, 완료 mask, template·instance 기본값·자리 종류, 패키지, 시험, 결정 SRD16–SRD21, SR1a 구현 결정 |
| [4. 실행기 핵심](04-Executor.ko.md) | SR1b — 범위, 실행 문맥 API·노드 함수 모양, 실행 상태와 자리, 완료 칸, Start·Stop(미룬 Stop)·Tick, 상태 선택(규칙·fallback·TryFollowTransitions·새 뿌리), 들어가기·나가기·상태 완료, 전역 노드와 task tick, 전환 판정, condition 평가, 실행 마커, 시험, 결정 SRD22–SRD34 |
| [5. 시작 인자·나눠 부르는 Tick·요청 API](05-StartRequests.ko.md) | SR1c — 범위, 태그 시작 상태와 태그 사전, TickUpdateTasks·TickTriggerTransitions, RequestTransition(바로 처리·대기열·소비), FinishTask, 지금 상태 마커, 시험, 앞 장 변경, 결정 SRD35–SRD39 |
| [6. 스키마·문맥 data·외부 data](06-SchemaContextData.ko.md) | SR2a — SR2 나눔(SR2a·SR2b·SR2c), 스키마(노드 형식·상태 종류·선택 방식 제한·완료 방식·연결), 문맥 data 서술과 번호, 외부 data와 linker, data view와 실행 문맥 API·수집기, 수집과 검사 시점, 시험, 결정 SRD41–SRD46 |
| [7. property binding](07-PropertyBinding.ko.md) | SR2b — SR2b 나눔(SR2b1·SR2b2·SR2b3)과 범위, Core 값 자리(멤버 주소 thunk·`ValueLocation`), binding 용도 필드 플래그, 편집 데이터, 소스·대상 struct와 접근 규칙, 경로 풀기·호환·용도 검사, 복사 종류와 승격·묶음, 실행 복사 시점, 소스 view와 실패, 시험, 결정 SRD47–SRD55 |
| [8. 매개변수·property ref](08-ParametersPropertyRef.ko.md) | SR2c — SR2c 나눔(SR2c1·SR2c2·SR2c3)과 범위, 묶음 멤버의 값 자리와 칸 접근 표, 전역·상태 매개변수의 에셋 칸과 컴파일, 매개변수 binding의 접근 규칙, 실행(Start 인자·선택 때 임시 자리·Tick 복사), property ref(선언·컴파일·실행), 시험, 결정 SRD56–SRD60 |
| [9. event·지연·delegate](09-Events.ko.md) | SR3 — SR3 나눔(SR3a·SR3b·SR3c·SR3d)과 범위, event 값과 서술 판정, 필요 event·OnEvent 전환의 에셋 칸과 컴파일, event binding 소스, 대기열과 보내기, 전환 판정·상태 선택의 소비, OnlyOnEvents task Tick, 시험, 결정 SRD61–SRD64, SR3b 전환 지연과 실행 난수(SRD65–SRD67), SR3c delegate(SRD68–SRD70), SR3d 약한 실행 문맥과 일정 tick(SRD71–SRD73) |
| [10. utility·무작위 선택, property function, 연결 상태](10-UtilityLinked.ko.md) | SR4 — SR4 나눔(SR4a–SR4e), consideration과 점수 식, 상태 weight, 무작위·가장 높은 utility·utility 비례 선택, 컴파일과 binding, 시험, 결정 SRD74–SRD76, SR4b1 property function(SRD77–SRD80), SR4b2 실행 runtime data, SR4c 여러 frame·Subtree·Linked 상태(SRD81–SRD84) |
| [11. 표준 노드](11-StandardNodes.ko.md) | SR5 — SR5 나눔(SR5a·SR5b·SR5c), 비교·난수 condition, Constant·FloatInput consideration, 논리·정수·실수·구간·Transform property function, 결정 SRD96–SRD99, 시험 |
