# Rocks AI 런타임(AiRuntime) 상세 설계

기준일: 2026-12-15, 개정 52(AI8b2 구현 반영 — 12.13절. 개정 51 AI8b1 리뷰 반영 — 12.12절. 개정 50 AI8b1 구현 반영 — 12.11절. 개정 49 AI8b 설계 리뷰 반영 — 12장. 개정 48 AI8b 상세 설계 — 12장. 개정 47 AI8a2 리뷰 반영. 개정 46 AI8a2 구현 반영. 개정 45 AI8a1 리뷰 반영. 개정 44 AI8a1 구현 반영. 개정 43 AI8 설계 리뷰 반영. 개정 42 AI7은 FR3 대기, AI8 EQS 설계. 개정 41 AI6b 리뷰 반영. 개정 40 AI6b 구현 반영. 개정 39 AI6a 리뷰 반영. 개정 38 AI6a 구현 반영. 개정 37 Navigation 개정 80에 맞춘 해제 규칙. 개정 36 Navigation 개정 79에 맞춘 `INavLinkCustom` 함수 둘. 개정 35 AI6 설계 리뷰 반영 — 경로 추종 찾기 World virtual, crowd link 끝, link id 정하기, 주인 없는 link, CMC 회피 순서. 개정 34 AI6 설계 — smart link·RVO 회피, 10장. 개정 33 AI5 리뷰 반영 — sight·LineOfSightTo complex trace, aging이 죽은 정보 지움, 통지 사이 표 변경 대비, 시험 보강 9.20절. 개정 32 AI4 리뷰 반영 — DoesPathExist navmesh 기본 filter, ConeCheck 풀리지 않은 방향 거짓, 태그 상한 만들기 실패, MakeNoise 음수 전달 등 8.26절. 개정 31 AI2·AI3 리뷰 반영 — AiController 동기 기본 판단 UE식, decorator 연산 검사, 주인 파괴 대기 중 실행 요청 거절, 활성 중 연속 추적 거절 등 2.12·3.10·4.15·7.13절. 개정 30 AI1 리뷰 반영 — 동기 전파 값 사본 등 2.12절. 개정 29 AI5c 구현 — 구현에서 정한 세부를 9.19절에 반영, AI5 끝. 개정 28 AI5b 구현 — 구현에서 정한 세부를 9.18절에 반영. 개정 27 AI5a 구현 — 구현에서 정한 세부를 9.17절에 반영. 개정 26 AI5 설계 — perception, team, 시야 검사. 개정 25 AI4c2 구현 — 구현에서 정한 세부를 8.25절에 반영, AI4 끝. 개정 24 AI4c2 설계 바로잡음 — PlaySound 사운드 hard 참조·만들 때 스냅숏. 개정 23 AI4c1 구현 — 구현에서 정한 세부를 8.24절에 반영. 개정 22 AI4c 설계 — 태그·소음·애니메이션·소리 노드. 개정 21 AI4b2 구현 — 구현에서 정한 세부를 8.17절에 반영. 개정 20 AI4b1 구현 — 구현에서 정한 세부를 8.16절에 반영. 개정 19 AI4b 설계 — task owner·AI 설정·이동·공간 노드. 개정 18 AI4a 구현 — 구현에서 정한 세부를 8.8절에 반영. 개정 17 AI4 설계 — 표준 노드와 값 또는 key. 개정 16 AI3b 구현 — 구현에서 정한 세부를 7장에 반영. 개정 15 AI3a 구현 — 구현에서 정한 세부를 7장에 반영. 개정 14 AI3 설계 — gameplay task와 AI task. 개정 13 AI2d2 구현 — 구현에서 정한 세부를 6장에 반영. 개정 12 AI2d1 구현 — 구현에서 정한 세부를 6장에 반영. 개정 11 AI2d 설계 — 하위 트리·일시 정지·자원 잠금·AiController. 개정 10 AI2c 구현 — 구현에서 정한 세부를 5장에 반영. 개정 9 AI2c 설계 — decorator 관찰자 중단과 병렬 task. 개정 8 AI2b 구현 — 구현에서 정한 세부를 4장에 반영. 개정 7 AI2b 설계 — behavior tree 실행기 핵심과 AI 메시지. 개정 6 AI2a 구현 — 구현에서 정한 세부를 3장에 반영. 개정 5 AI2 나눔과 AI2a 설계 — behavior tree 에셋·노드·template. 개정 4 AI1b 설계 — Struct key, 기본 blackboard 에셋 로드, 패키지 왕복. 개정 3 AI1a blackboard 구현 — 구현에서 정한 세부를 2장에 반영. 개정 2 AI1 구현 전 재설계 — 실행 사본 `BlackboardLayout`, key 종류 닫힌 집합. 개정 1 CR31 착수 — 개정 이력은 1.7절).

이 문서 묶음은 [컴포넌트 도입](../ComponentCatalog/08-OutsideFolder.ko.md) 8.5절 선행 CR31(AI 런타임)의 상세 설계다. CR31은 AI·내비 컴포넌트 묶음 CM16의 마지막 선행이다(앞 선행은 내비게이션 CR30, AI 컨트롤러 CR39). 구조와 기본값은 UE 5.8 `AIModule`(behavior tree·blackboard·perception·AI task)과 `GameplayTasks` 모듈을 따른다([전체 구현 계획](../EngineImplementationPlan.ko.md) 19절 "초기에는 Behavior Tree와 Blackboard, 시각·청각 perception, async path following").

근거 문서:

- [전체 구현 계획](../EngineImplementationPlan.ko.md) 19절(perception → blackboard → behavior → movement·ability 명령, 초기 범위와 확장).
- [컴포넌트 도입](../ComponentCatalog/08-OutsideFolder.ko.md) 8.4–8.6절(CM16 범위와 선행).
- [엔진 런타임](../EngineRuntime/README.ko.md) 39장(AI 컨트롤러 — `AiController`·`BrainComponent`·`PathFollowingComponent`, CR31로 넘긴 몫), 33장(컴포넌트 에셋 로드), 16장(subsystem).
- [내비게이션](../Navigation/README.ko.md)(경로·투영·smart link 자리 `userID`).
- UE 5.8 원본(로컬 클론). 경로 약어: `AI/` = `Engine/Source/Runtime/AIModule/`, `GT/` = `Engine/Source/Runtime/GameplayTasks/`, `E/` = `Engine/Source/Runtime/Engine/`.

| 장 | 내용 |
|---|---|
| [1. 범위·모듈·단계·결정](01-ScopeModulesStages.ko.md) | 범위, 모듈 배치와 의존, 에셋과 World의 경계, 이름 대응, 단계 AI1–AI9, 결정 AID1–, 개정 이력 |
| [2. blackboard](02-Blackboard.ko.md) | AI1 — key 종류, `BlackboardData`, `BlackboardLayout`, `BlackboardComponent`, key 선택자, 동기 key(`AiSystem`), UE와 다른 점, 시험 |
| [3. behavior tree 에셋·노드·template](03-BehaviorTree.ko.md) | AI2 나눔, AI2a — 노드 형태(에셋 노드·실행 노드), `BehaviorTree`, 노드 클래스, template 묶음과 만들기, 패키지, 시험 |
| [4. behavior tree 실행기 핵심](04-BehaviorTreeExecution.ko.md) | AI2b — 형식, `BehaviorTreeComponent`, 시작·정지, 실행 요청과 탐색, task 실행·중단, node memory, 보조 노드·Tick 일정, branch action 미루기, AI 메시지, UE와 다른 점, 시험 |
| [5. decorator 관찰자 중단·병렬 task](05-ObserverAbortsParallel.ko.md) | AI2c — decorator 중단 요청, `ConditionalFlowAbort`, 대기열의 decorator action, 병렬 task, `BtSimpleParallel`, UE와 다른 점, 시험 |
| [6. 하위 트리·일시 정지·자원 잠금·AiController](06-SubtreesPauseController.ko.md) | AI2d — 하위 트리 push·pop, 동적 하위 트리, 일시 정지, 자원 잠금, 기본 트리 에셋, AiController 함수, UE와 다른 점, 시험 |
| [7. gameplay task와 AI task](07-GameplayTasks.ko.md) | AI3 — `GameplayTasks` 모듈(형식·자원·owner interface·task·component), Gameplay 연결(AiController·경로 추종 자원 잠금), `AiTask`·`AiTaskMoveTo`, UE와 다른 점, 시험 |
| [8. 표준 노드와 값 또는 key](08-StandardNodes.ko.md) | AI4 — 나눔(AI4a–AI4c), 값 또는 key, blackboard 기반 노드·관찰 decorator·중단 모드 허용, AI4a decorator·task, UE와 다른 점, 시험, AI4a 구현 세부, AI4b(task owner·AI 설정·이동·공간 노드), AI4c(태그 cooldown·태그 노드·소음·애니메이션·소리) |
| [9. perception](09-Perception.ko.md) | AI5 — 나눔(AI5a–AI5c), team, Actor 시점, `LineOfSightTo`, World Actor 관찰자, AiController 연결, 설정, 형식, 감각 기반, `AiPerceptionSystem`, `AiPerceptionComponent`, 자극 원천 component, 사건 감각 5종, sight, UE와 다른 점, 시험 |
| [10. smart link와 RVO 회피](10-SmartLinkAvoidance.ko.md) | AI6 — 나눔(AI6a·AI6b), World 접점, Navigation custom link 표·area 바꾸기, `NavLinkCustomComponent`, `NavLinkProxy` smart link, 경로 추종·crowd 연동, `AvoidanceManager`, 회피 대상 interface, CMC 연동, 결정, UE와 다른 점, 시험 |
| [11. EQS(환경 질의)](11-Eqs.ko.md) | AI8 — 나눔(AI8a–AI8c), 형식, data provider, item 형식, context, 에셋·노드, template, 질의 실행, `EnvQueryManager`, 생성기, 시험, IsAtLocation 매개변수 반경, AI8b·AI8c 개요, 결정, UE와 다른 점, 시험 |
| [12. EQS 내비·물리](12-EqsNavigationPhysics.ko.md) | AI8b — 나눔(AI8b1·AI8b2), trace·overlap 자료, navigation 고르기·NavigationData context, trace 도우미, ProjectedPoints 투영·OnCircle trace·PathingGrid·PerceivedActors, Project·Pathfinding·PathfindingBatch·Trace·Overlap·Volume 시험, World Volume 점 판정, 결정, UE와 다른 점, 시험 |
