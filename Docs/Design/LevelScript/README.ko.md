# 레벨 스크립트(LevelScript) 설계

기준일: 2026-12-18, 개정 3(LS1 구현 — 11장 상태). 이전: 2026-12-18, 개정 2(11장 구현 단계 LS1–LS4 — 엔진 쪽 착수, 4.1·4.4·4.6절 정정), 2026-11-20, 개정 1(결정 LD1–LD20 확정 — 5절, 리뷰 정정 반영 — 10절). 초안 0.1(2026-11-19, 결정 대기)을 리뷰어 1명이 문서 원문·UE 소스와 대조한 정정과 사용자 결정(모든 항목 권장안)을 반영한 첫 정본이다. 구현하지 않는다. 착수는 고정 구현 순서(리플렉션 B9 → Curve → A0-G → A1–A6 → 화면 마일스톤)와 Sparks 도입 단계(L2 이후, [Sparks](../SparksLanguage/18-Phases.ko.md) 18절)를 따르며 이 문서는 그 순서를 바꾸지 않는다.

근거: [Sparks 언어](../SparksLanguage/README.ko.md)(이하 SL) 초안 1.4, [엔진 구현 계획](../EngineImplementationPlan.ko.md)(이하 EIP) 20·22·23절, [엔진 런타임](../EngineRuntime/README.ko.md)(이하 ER) 4.6·7절, [Prefab](../Prefab/README.ko.md)(이하 PF) 개정 5, [UI 툴킷](../UiToolkit/README.ko.md)(이하 UT) 7.3절 (e), [에셋 시스템](../AssetSystem/README.ko.md)(이하 AS) 4.6절, [리플렉션 B9](../ReflectionExtensions.ko.md)(이하 RX) 5.2절(클래스 참조). UE 대조는 UE 5.8(5.8.4) 원본을 파일:행으로 확인했다(2절).

사용 흐름: 컴포넌트·액터·레벨 스크립트에 동작을 넣는 작업 순서를 Sparks와 C++로 나눠 [게임플레이 작업 안내](../../Guides/GameplayWorkflowGuide.ko.md)에 둔다.

원칙: Blueprint 제외 결정(EIP 20.4·23.1절)을 유지한다. 실행 체계는 C++와 Sparks 하나뿐이다. 구조는 UE 5.8 레벨 블루프린트를 따르고 이름은 Rocks식으로 짓는다. UE 이름은 9절 대응표와 근거 인용에만 둔다. UE보다 엄격하게 정한 곳은 그 자리에 적는다.

약어:

- UE: `ENG/` = Engine/Source/Runtime/Engine/, `ED/` = Engine/Source/Editor/.
- Rocks: `WD` = Engine/Source/Runtime/World/Public/World.

## 목차

| 장 | 절 |
|---|---|
| [목적·범위와 UE 조사](01-ScopeUe.ko.md) | 1–2 |
| [스크립트를 Actor에 연결하는 방법](02-Connections.ko.md) | 3 |
| [LevelScript 설계](03-Design.ko.md) | 4 |
| [결정 항목](04-Decisions.ko.md) | 5 |
| [선행 조건·문서 개정·시험·UE 대응표](05-PrerequisitesTests.ko.md) | 6–9 |
| [구현 단계](06-Implementation.ko.md) | 11 |

## 10. 개정 기록

- 초안 0.1(2026-11-19): 설계 제안(결정 LD1–LD15 대기). 대상 문서는 Sparks·EIP 20·23절·ER 4.6절·Prefab.
- 개정 1(2026-11-20): 리뷰어 1명의 원문·UE 소스 대조와 사용자 결정(모든 항목 권장안)을 반영해 정본으로 만들었다.
  - 사실 정정: Prefab 기준 판은 개정 4(이번에 5). 진단 등록처는 AS 4.6절(이름 코드)과 SL 8.1절 S 대역이며 CompilerDiagnostics는 고치지 않는다. 배치 불가 표지는 RCM이 아니라 UT 7.3절 (e) `NotPlaceable` 재사용. 2.1절 표의 "엔진 MatchRules" → GameDirector(ER 2절). 레벨 로드 순서는 spawn 묶음 규칙이 아니라 Actor마다 `FinishSpawning`(ER 7.3절·4.6절 편입 6항)으로 3.4·4.3절을 고쳤다. 같은 Actor component 찾기는 `Find<T>()`(Actor 파생에는 `Owner`가 없다).
  - UE 인용 정정(2.2·2.3절): 같은 레벨 제한의 근거는 `OnGraphEditorDropActor`(BlueprintEditor.cpp:4081-4092), `FixLevelScriptActorBindings`는 8491-8545행이며 "편집기 원본 LSA에서만 다시 묶는다", Level.cpp:5064-5071은 `RepairLevelScript`의 감지·오류 로그이고 복구는 5078행·편집기 World에서만, 생성자 감지(LevelScriptActor.cpp:35-46), UE는 저장을 거부하지 않는다, `RemoteEvent`는 64-89행, Level Instance는 LSA를 허용하고 break만 막는다, `bAlwaysRelevant`(:33), `LevelScriptActorClass`(Engine.h:875). UE BeginPlay 순서는 LSA를 특별 취급하지 않는다(2.3절).
  - Sparks 이름 확인: `Class<T>`(full)·C++ `ClassRef<Base>`, `HasAuthority`·`Owner.HasAuthority`·`@authorityOnly`, 물리 hook 인자, ScriptableComponent도 물리 hook을 받는다, hook 이름은 멤버 이름 금지라 이벤트는 과거형.
  - 새 결정: LD16(파괴와 간선), LD17(펼친 노드 참조 — PF D22), LD18(물리 금지), LD19(클래스 공유), LD20(공통 기반·설정). LD8은 `FinishSpawning`·시작 큐 기준으로 다시 썼다.
  - 이 문서가 정한 세부: World API 이름 `World::SetLevelScript`(ER 4.6절 `Set…` 꼴, UE `RegenerateLevelScriptActor`처럼 클래스를 받아 World가 만든다), LevelScript 파생 클래스의 spawn 거부, 생성 경로의 이름 변환·충돌 규칙(4.8절), 언어 서버 명령 이름, S 코드 S0413·S0801·S0802, 진단 이름 `LevelScriptCollider`·`LevelScriptSpawnRejected`·`LevelScriptDestroyRejected`·`PrefabPlacementReferenceOrphaned`, 프로젝트 설정 이름 `DefaultLevelScriptClass`.
- 개정 2(2026-12-18): 11장 구현 단계(LS1a 타입·API·거부, LS1b 편입·언로드·재생성 순서, LS2 저장·쿠킹·로드, LS3 Sparks, LS4 편집기). 정정: C++ 물리 hook은 Actor `OnHit`·`OnBeginOverlap`·`OnEndOverlap`의 `final`(4.1·4.6절), PrimitiveComponent subobject는 타입 등록이 아니라 만들기 경로가 거부(4.6절), `RequestDestroy`는 요청 때 거부(4.4절). 문서를 장별 폴더로 나눴다(내용 변경 없음 — 40c892801).
- 개정 3(2026-12-18): LS1(LS1a·LS1b)을 구현했다(11장 상태 줄). 구현 중 고친 것: WorldSettings·LevelScript label 잠금이 label FieldId를 C++ 이름(`label_`)으로 찾아 실제로는 걸리지 않던 것을 실효 도구 이름(`Name = "label"`)으로 찾게 했다(`World/Private/ActorLabelEdit.h` — WorldSettings 시험에도 잠금 확인을 더함). 11.11절 시험에 저장 때 꺼진 배치 Actor 경우와 `AdoptPreparedLevel` 순서 시험 이름을 적었다. 리뷰어 1명 검토(Must 0) 반영: 보호는 상태가 아니라 "Level 레코드가 가리키고 `FinishSpawning` 중이 아님"으로 정해 미룬 창(`deferLevelScript` 편입·재생성 채우기 뒤)의 Constructed 것도 보호한다(11.4절 "생성 중"은 `FinishSpawning` 중이다). `AdoptPreparedLevel`은 깨울 것이 있었으면 실패를 까닭과 상관없이 센다. `Actor::RequestDestroy`는 World가 이미 알린 레벨 스크립트 거부를 다시 알리지 않는다(instance마다 한 번). LS4 undo 때 볼 것: `RestoreComponent`는 `AddComponentAt`을 거치지 않아 충돌체 검사를 지나지 않는다(지금은 같은 owner undo뿐이라 생기지 않는다).
