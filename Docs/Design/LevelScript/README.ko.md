# 레벨 스크립트(LevelScript) 설계

기준일: 2026-12-29, 개정 19(self-test에서 찾음 — 지운 Actor를 가리키던 약한 참조는 빈 값으로 읽음, 11.10절). 이전: 개정 18(LS4e — 컴파일한 Sparks 프로젝트를 싣는 창 self-test, 11.10절). 이전: 개정 17(LS4d5 — VS Code 확장이 요청을 맞는 창으로 넘김, 4.8절. LS4d6 리뷰 반영 — 없어진 컴포넌트를 가리키는 값, 고칠 수 없는 필드도 비움, 읽지 못한 값이 있어도 묻고 지움, 11.10절). 이전: 개정 16(LS4d4 리뷰 반영 — C++ 기반 클래스의 참조 필드, 대소문자만 다른 이름, 수명 hook 이름, 실패 알림을 오래 보임, 11.10절). 이전: 개정 15(LS4d6 — 레벨 스크립트가 가리키는 Actor를 지울 때 묻기, 저장되는 참조를 함께 비움, 11.10절). 이전: 개정 14(LS4d4 — 참조와 이벤트를 넣는 두 명령, Outliner의 Actor Options 항목, 필드마다 하나씩 기다리기와 `EntityRef`로 기억한 Actor, 필드 이름 창, 11.10절). 이전: 개정 13(LS4c 리뷰 반영 — 지정이 막힌 동안 다른 레벨을 열어도 기다림, 컴파일 알림이 없는 까닭은 `SparksProject::CompileState`, 새 패키지의 기반을 먼저 검사; LS4d2·LS4d3 — 참조와 이벤트 조회, `nameTaken`, 편집 보내기, 11.10절). 이전: 개정 12(LS4d를 LS4d2–LS4d6으로 나눔 — 11.10절, VS Code 요청을 맞는 창으로 넘기는 `folder` 키 — 4.8절). 이전: 개정 11(LS4c — 레벨 스크립트 열기 명령, 이름 창, 기다리기, 패키지와 schema 폴더를 따로 답함, 11.10절). 이전: 개정 10(LS4b — Outliner의 레벨 스크립트 항목, `WorldCommands::SetLevelScript`, 명령 거부, 11.10절). 이전: 개정 9(LS4c1·LS4c2·LS4d1 — 새 레벨 스크립트 파일의 내용, 기반 클래스 설정과 검사, 요청 URI, 11.10절. 언어 서버 명령은 VS Code 확장을 거침, 컴파일을 기다리는 방법 — 4.8절). 이전: 2026-12-27, 개정 8(LS4b1 — 레벨 스크립트 바꾸기의 되돌리기: `World::DestroyLevelScript`·`RestoreLevelScript`·`CheckSetLevelScript`, `SetLevelScriptRecorded`). 이전: 개정 7(LS4를 LS4a–LS4e로 나눔 — 11.10절, 이름 규칙에 필드 접두와 Windows 예약 이름 — 4.8절). 이전: 2026-12-23, 개정 6(Tick 안에서 편입한 레벨의 LevelScript 깨우기 — 11.5절). 이전: 2026-12-18, 개정 5(LS3 구현 — 11장 상태·11.9절), 2026-12-18, 개정 4(LS2 구현 — 11.8절 세부·상태), 2026-12-18, 개정 3(LS1 구현 — 11장 상태), 2026-12-18, 개정 2(11장 구현 단계 LS1–LS4 — 엔진 쪽 착수, 4.1·4.4·4.6절 정정), 2026-11-20, 개정 1(결정 LD1–LD20 확정 — 5절, 리뷰 정정 반영 — 10절). 초안 0.1(2026-11-19, 결정 대기)을 리뷰어 1명이 문서 원문·UE 소스와 대조한 정정과 사용자 결정(모든 항목 권장안)을 반영한 첫 정본이다. 구현하지 않는다. 착수는 고정 구현 순서(리플렉션 B9 → Curve → A0-G → A1–A6 → 화면 마일스톤)와 Sparks 도입 단계(L2 이후, [Sparks](../SparksLanguage/18-Phases.ko.md) 18절)를 따르며 이 문서는 그 순서를 바꾸지 않는다.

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
- 개정 6(2026-12-23): `FinishLevelScript`가 Tick 안 LevelStreaming 단계에서 `Busy`라, 게임 도중 올라온 레벨의 LevelScript가 `Constructed`에 머물던 결함을 고쳤다(11.5절 — 편입과 같은 자리 규칙 `CanAdoptLevelNow`).
- 개정 5(2026-12-18): LS3을 구현했다(Sparks — 11장 상태 줄·11.9절 상태). 설계·세부는 ScriptRuntime 42장 34절이다. SL 5장 LevelScript 순서 단락에 위치별 보고의 모양을 적었다.
- 개정 4(2026-12-18): LS2를 구현했다(11.8절 세부). 저장 검증 `CheckLevelScriptRules`가 LD5(세 지점)·LD18(새 진단 `LevelScriptCollider` — 세 지점)·레벨 스크립트와 그 Component의 `SoftEntityId`(편집기 저장·쿠킹 — 이 Level Actor의 entity가 아니면 `CrossLevelReference`, 결정 LS2-D1: 지운 같은 Level Actor 값도 위반)를 본다. 쿠킹 본문 로드 위반은 `CorruptData`, prefab 본문은 LevelScript 파생 노드를 `PrefabUnsaveableNode`로 거부한다. 시험: World 둘·LevelAssets·Prefab·쿠킹 키·Tryout 복사(11.8절 목록). 필드가 Level 밖을 가리키면 LD6 Object 참조 검사도 `CrossLevelReference`를 함께 낸다(편집기 저장·쿠킹). AS 4.6절 이름표 시험의 마지막 값(`InvalidWidgetAsset` 추가 때 고치지 않은 것)을 바로잡았다. 리뷰어 1명 검토(Must 0·Should 3·Nit 8) 반영:
  - 결정 LS2-D2: 펼친 prefab Actor를 `SoftEntityId`로 가리키면 위반이고, 레벨 스크립트는 그런 Actor를 weak 참조(LD17 행)로만 가리킨다.
  - `SoftEntityId` 검사 노드를 레벨 스크립트 Outer 아래로 넓히고 지점 구성으로 골랐다(쿠킹이면 EditorOnly 클래스 제외).
  - LD5를 WorldSettings와 같은 `actors` 한 번 훑기로 합쳤다. entity 집합은 값 쪽으로 만든다.
  - 진단 경로에 원소 index를 적고, 같은 경로는 하나로 묶는다.
  - LS4·WP 후속을 적었고, 문서의 CookedLoad 오류 이름(`CorruptData`)을 맞췄다.
