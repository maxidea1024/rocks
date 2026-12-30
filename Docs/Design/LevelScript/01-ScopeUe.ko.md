# 레벨 스크립트 — 목적·범위와 UE 조사

[목차](README.ko.md)

## 1. 목적·범위·비범위

### 1.1 목적

질문은 "UE에서는 씬 배치와 플레이 시작 이벤트를 모두 Blueprint(BP)로 처리하니, Rocks도 BP를 먼저 지원하고 Sparks가 자리 잡으면 빼는 게 낫지 않은가"였다. 결론은 다음과 같다.

- **BP 제외는 유지한다.** UE에서 BP가 맡는 흐름은 Rocks의 다른 수단에 하나씩 대응되며(2.1절), 레벨 블루프린트에 해당하는 것만 빠져 있었다. 이 빈 곳을 Sparks 기반 타입 **LevelScript**(레벨마다 숨은 Actor 하나)로 채운다.
- BP는 기능 하나가 아니라 두 번째 실행 체계(그래프 편집기·컴파일러·VM·디버거·핫 리로드·복제·쿡·AOT)다. 콘텐츠가 쌓인 뒤에 빼면 사용자 에셋을 옮겨야 한다. UI 툴킷과 에디터가 먼저 있어야 돌아가므로 Sparks L0보다 늦게 나와 임시 수단 역할도 하지 못한다. UE 자신도 게임플레이 모델을 Verse로 옮기고 BP를 장기적으로 deprecate한다고 밝혔다(EIP S95, SL 16절).

### 1.2 범위

| 항목 | 이 문서가 정하는 것 |
|---|---|
| 연결 수단 정리 | 스크립트를 Actor에 연결하는 다섯 가지 연결점과 편집기 흐름, 기본값·hook 시점, Actor 사이 주고받기(3절) |
| LevelScript 타입 | C++ `LevelScript`(Actor 파생, 배치 불가), `Level.levelScript`, Sparks 기반 타입(4.1절) |
| 저장·로드 | Level 저장 형식과 검증, cooked 로드 검증(4.2절) |
| 수명 | 레벨 편입·Start·언로드 순서, 파괴 규칙(4.3·4.4절) |
| 참조 | `@edit` 참조의 대상·형태, prefab 배치가 펼친 노드 참조(4.5절) |
| 물리 | 다른 Actor의 트리거·충돌을 받는 엔진 Actor 이벤트, LevelScript의 물리 금지(4.6절) |
| 주변 | 스트리밍·네트워크·핫 리로드·편집 World·Tryout(4.7절), 편집기 명령·생성 경로(4.8절), 진단(4.9절) |

### 1.3 비범위

- 노드 기반 시각 편집기 — 보류 선택지로만 기록한다(LD2).
- Level Instance 안의 LevelScript — 1차 금지, Level Instance 도입 때 재검토(LD11, PF D1 (c)).
- 배치 Actor의 네트워크 정체성 규칙 — 네트워크 단계가 정하며 이 문서는 그 규칙을 따른다(6절 선행 조건, LD12).
- World Partition 셀 사이 참조 — 영속 Entity 참조가 생길 때까지 저장 거부라는 일반 규칙(SL 4.3절, PF D12)을 따른다(LD6).
- 편집기 화면 구성(메뉴 위치·아이콘) — 편집기 단계가 정한다. 이 문서는 명령과 결과 규칙만 정한다.

## 2. UE 5.8 조사

### 2.1 UE에서 블루프린트가 하는 일

UE의 BP 클래스는 코드(이벤트 그래프), 컴포넌트 구성(SCS), 기본값 데이터를 에셋 하나에 묶는다. 그래서 배치도 이벤트 처리도 BP를 거친다. Rocks는 이 셋을 나눠서 코드는 C++·Sparks 클래스가, 구성과 데이터는 prefab 에셋이 맡는다.

| UE에서 BP로 하는 일 | Rocks 대응 | 근거 |
|---|---|---|
| BP Actor 클래스를 레벨에 끌어다 배치 | prefab 에셋 배치(`PrefabPlacement`) 또는 C++·Sparks Actor 클래스 배치(클래스 원형 = default subobject) | PF D1·D3 |
| Actor BP의 BeginPlay·Overlap 등 이벤트 그래프 | Sparks `ScriptableComponent` 또는 Actor 파생 클래스의 `on Start()`·`on TriggerEnter(...)` | SL 5절 |
| BP 변수의 Details 편집, 다른 Actor 지정 | `@edit` 필드, `@edit var Target: Door?` | SL 4.3절 |
| GameMode·GameInstance BP의 게임 전체 처리 | `WorldService`(manifest `services`), 엔진 GameDirector·GameState 등 | SL 3.4절, ER 2절 |
| Widget Blueprint 그래프 | WidgetAsset + C++·Sparks `WidgetController` | UT |
| 레벨 블루프린트(레벨마다 하나인 스크립트) | **LevelScript**(이 문서) | — |

### 2.2 레벨 블루프린트의 구조

| 사실 | 근거 |
|---|---|
| Level이 BP 에셋(편집기 전용)과 그 BP로 만든 Actor 하나를 따로 가진다 | `ENG/Classes/Engine/Level.h:470-473` LevelScriptBlueprint(WITH_EDITORONLY_DATA), `:488-490` LevelScriptActor |
| `ALevelScriptActor`는 Actor 파생이며 `notplaceable`이다. 충돌·겹침·클릭 이벤트 재정의를 숨기고(`KismetHideOverrides`) Collision·Rendering·Transformation 범주를 숨긴다 | `ENG/Classes/Engine/LevelScriptActor.h:24-25` |
| 편집기에서 이름표·편집이 막혀 있다(`bActorLabelEditable = false`, `bEditable = false`) | `ENG/Private/LevelScriptActor.cpp:24-25` |
| 복제되며 항상 관련이다(`bReplicates = true`, `bAlwaysRelevant = true`) | `ENG/Private/LevelScriptActor.cpp:32-33` |
| 같은 Outer에 둘째 LSA를 만들면 생성자가 `ensure`로 알린다 | `ENG/Private/LevelScriptActor.cpp:35-46` |
| 로드 뒤 `ULevel::RepairLevelScript`가 둘 이상을 감지해 오류 로그를 남기고, 복구(여분 삭제) 알림은 `WorldType == Editor`일 때만 띄운다. 저장을 거부하지는 않는다 | `ENG/Private/Level.cpp:5052-`(감지·로그 5064-5071, 복구 버튼 5078) |
| 편집기는 레벨 BP 그래프에 Actor를 끌어 놓을 때 같은 레벨의 Actor만 받는다(`DroppedActor->GetLevel() == BlueprintLevel`) | `ED/Kismet/Private/BlueprintEditor.cpp:4081-4092` `FBlueprintEditor::OnGraphEditorDropActor` |
| "액터 이벤트" 노드는 편집기 원본 LSA에서만 다시 묶는다. LSA 패키지가 BP 패키지와 다르면(PIE 복제본) 묶지 않아 복제본이 편집기 객체에 교차 결합하는 것을 막는다 | `ED/UnrealEd/Private/Kismet2/BlueprintEditorUtils.cpp:8491-8545` `FixLevelScriptActorBindings` |
| 다른 레벨 호출 `RemoteEvent(FName)`은 보이는 모든 레벨의 LSA에서 인자 없는 함수를 이름 문자열로 찾아 호출하고 bool만 돌려준다 | `ENG/Private/LevelScriptActor.cpp:64-89` |
| 레벨 BP의 부모 클래스는 엔진 설정 `LevelScriptActorClass`로 고른다 | `ENG/Classes/Engine/Engine.h:875` |
| World Partition으로 변환할 때 메인이 아닌 레벨의 LSA는 지운다 | `ENG/Private/WorldPartition/WorldPartitionConverter.cpp:191-199` |
| Level Instance는 LSA를 가질 수 있고, 레벨 스크립트가 있는 Level Instance는 완전히 풀(break) 수 없다 | `ENG/Private/LevelInstance/LevelInstanceSubsystem.cpp:1704-1706`, 판정 함수 `:1875` |

### 2.3 BeginPlay 순서

UE는 LSA를 순서에서 특별 취급하지 않는다.

- `AWorldSettings::NotifyBeginPlay`가 `FActorIterator`로 Actor를 돌며 BeginPlay를 보낸다(`ENG/Private/WorldSettings.cpp:363-379`). 순회 순서는 편집기 빌드에서 Level `Actors` 배열 순서, 비편집기 빌드에서 `GetObjectsOfClass` 순서다(`ENG/Public/EngineUtils.h:176-260`).
- `ULevel::SortActorList`는 WorldSettings → 비복제 → 복제 순으로만 나눈다(`ENG/Private/Level.cpp:1262-1313`).
- 스트리밍 레벨은 `RouteActorInitialize`가 `Actors` 배열 순서로 BeginPlay를 보낸다(`ENG/Private/Level.cpp:3896-3909`).

그래서 UE에서 LSA의 BeginPlay가 다른 Actor보다 앞인지 뒤인지는 배열 위치에 달려 있다. Rocks의 순서 규칙(LD8)은 UE를 따른 것이 아니라 결정적 순서를 위한 Rocks 고유 규칙이다.

### 2.4 Rocks가 가져갈 구조

| UE 구조 | Rocks 결론 |
|---|---|
| Level이 Actor 하나를 따로 가리킨다(2.2) | `Level.levelScript`가 `actors` 안의 Actor 하나를 가리킨다(LD4) |
| BP 에셋을 Level 안에 편집기 전용으로 둔다 | 스크립트는 일반 `.spark` 파일이다. 파일 경로 = import 경로 규칙을 지킨다(LD4 (다) 기각) |
| `notplaceable`, 편집·이름표 막음 | UT `NotPlaceable` 재사용 + 편집기 규칙으로 Outliner의 "레벨 스크립트" 항목으로만 노출(LD3) |
| 둘 이상은 감지·로그·편집기 복구 | 저장 거부와 cooked 로드 거부(LD5 — UE보다 엄격) |
| 같은 레벨 Actor만 묶음, 복제본 교차 결합 방지 | 같은 Level 대상만 저장(LD6). 연결은 실행 중 session이 만들므로 복제본 교차 결합이 구조적으로 없다(4.7절) |
| `RemoteEvent` 이름 문자열 호출 | 두지 않는다. World 이벤트(LD10) |
| `KismetHideOverrides`·Collision 숨김 | 물리 hook·PrimitiveComponent 금지(LD18) |
| `bAlwaysRelevant`·복제 | 모든 process에 존재, 항상 관련(LD12) |
| `LevelScriptActorClass` 설정 | 프로젝트 설정 `DefaultLevelScriptClass`(LD20) |
| WP 변환 때 메인 레벨에만 남김, Level Instance는 허용하되 break만 막음 | WP 셀·Level Instance·prefab에 두지 않는다(LD11 — Level Instance는 UE보다 엄격) |
