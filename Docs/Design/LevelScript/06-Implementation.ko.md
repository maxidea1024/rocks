# 레벨 스크립트 — 구현 단계

[목차](README.ko.md)

## 11. 구현 단계(개정 2)

설계일 2026-12-18. 6절 선행 조건 가운데 네트워크(LD12 배치 Actor 정체성)만 남았고 나머지(Sparks 동적 schema·레벨 패키지·PF4·PF5·`SoftEntityId`·Actor 물리 이벤트·`NotPlaceable`)는 끝났다. 그래서 엔진 쪽을 지금 구현한다. 네트워크 규칙은 네트워크 단계가 정하며 LevelScript만의 일은 없다(LD12 — 모든 process에 있다).

| 단계 | 내용 | 맡는 곳 |
|---|---|---|
| LS1a | `LevelScript` 타입, `Level.levelScript`, `World::SetLevelScript`·`GetLevelScript`, spawn·파괴·PrimitiveComponent 거부(11.1–11.4절) | 엔진 런타임 |
| LS1b | 편입 순서(배치 펼치기 뒤 마지막 `FinishSpawning`), 언로드·종료 순서, 우회 파괴 복구, 재생성 자리(11.5–11.7절) | 엔진 런타임 |
| LS2 | 저장·쿠킹·cooked 로드 검증(LD5·LD6 `SoftEntityId`·LD18), prefab 본문 거부, 로더·쿠킹 키·Tryout 시험(11.8절) | 엔진 런타임 |
| LS3 | Sparks `class X : LevelScript` 끝단 시험, `RequestDestroy` 거부의 위치별 보고, R3 재생성 묶음의 LevelScript 순서(11.9절) | Sparks |
| LS4 | 편집기: Outliner "레벨 스크립트" 항목, 열기·참조 추가·이벤트 추가·제거 명령, undo, `DefaultLevelScriptClass`, LSP 명령(4.8절, 11.10절) | Strata·Sparks |

상태(개정 5, 2026-12-18): LS1a·LS1b 구현 끝(`World/Private/WorldLevelScripts.cpp` 외, 시험 11.11절), LS2 구현 끝(`World/Private/LevelSaveChecks.cpp` `CheckLevelScriptRules` 외, 시험 11.8절), LS3 구현 끝(11.9절 — ScriptRuntime 42장 34절 LS3a·LS3b·LS3c). LS4(Strata·Sparks 편집기 몫)만 남았다.

### 11.1 타입(LS1a)

- 파일: `WD/LevelScript.h`·`World/Private/LevelScript.cpp`. `ROCKS_CLASS(WorldOnly, ScriptExtensible, NotPlaceable, HideCategories = "Collision;Rendering")`, `class ROCKS_WORLD_API LevelScript : public Actor`. UE `ALevelScriptActor`(`LevelScriptActor.h:24` — `HideCategories=(Collision,Rendering,Transformation)`)를 따른다. Rocks Actor에는 Transformation 범주가 없다(Transform은 root Component 값이다).
- Actor에 가상 함수 `virtual bool IsLevelScript() const noexcept { return false; }`를 더하고 `LevelScript`가 `final`로 참을 돌려준다. World가 Actor마다 타입 lease 없이 판정한다(1M Actor 편입 — `With<Actor>` 하나로 본다). Sparks 파생도 C++ `LevelScript` 객체이므로 같다.
- 물리 hook(LD18): C++ Actor의 `OnHit`·`OnBeginOverlap`·`OnEndOverlap`을 `LevelScript`에서 `final`(빈 본문)로 막는다. 파생의 재정의는 C++ 컴파일 오류다. 4.6절의 "C++ 물리 hook 가상 함수"가 이 셋이다(Sparks hook 이름 `TriggerEnter` 등은 ScriptWorld 물리 batch가 부른다 — C++ 가상 함수가 아니다).
- 편집 잠금(4.1절 Outliner·Details): `CanEdit`가 사용자·도구 편집의 label만 거짓이다(WorldSettings 2.2절과 같은 본체 — UE `bActorLabelEditable = false`). Outliner 숨김·명령 거부는 LS4 편집기 규칙이다.
- 생성자는 아무 Component도 만들지 않는다(root 없음 — 4.1절).

### 11.2 Level 필드와 조회(LS1a)

- `Level`에 `ROCKS_PROPERTY(ReadOnly, Name = "levelScript") ObjectRef<LevelScript> levelScript_;`(강한 간선 — LD4) 와 `ObjectHandle LevelScriptActor() const noexcept`(Borrow 범위)를 더한다. stable ID를 등록한다(`ids add --field rocks::Level::levelScript_`).
- `World::LevelRecord::levelScript`가 같은 handle을 들고 있다(WorldSettings와 같이 레코드가 빠른 판정을 맡는다). 둘은 같은 자리에서만 바뀐다: 편입, `SetLevelScript`, 간선 끊기(11.4절), 재생성 채우기(11.7절).
- `ObjectHandle World::GetLevelScript(ObjectHandle level) const noexcept` — 편입한 Level의 LevelScript다. 없거나 파괴 대기면 null이다.
- 레벨 그래프 형식: Level 스키마에 필드가 하나 는다. 옛 본문은 필드가 없으니 null로 읽힌다(필드 ID 기반 graph v2). 쿠킹 본문의 Level 클래스 레코드가 바뀌므로 Sandbox TestContent를 다시 쿠킹한다(본문 형식 번호는 그대로다).

### 11.3 `World::SetLevelScript`(LS1a)

```cpp
// 편집 World 전용. scriptClass가 비면 지금 LevelScript를 지우기만 하고 null을 돌려준다.
Result<ObjectHandle> World::SetLevelScript(ObjectHandle level,
                                           const ClassRef<LevelScript>& scriptClass) noexcept;
```

1. 상태: Created면 `InvalidArgument`, 종료 중이면 `ShuttingDown`, 게임·Tryout World면 `Unsupported`(LevelScript는 레벨 데이터다 — 4.1절), hook·스크립트 진입 안이면 `Busy`, Level 레코드가 없으면 `StaleHandle`, 파괴 대기 Level이면 `Destroyed`.
2. 클래스: 등록됐고 `LevelScript` 파생이며 Abstract가 아니고 만들 수 있어야 한다. 아니면 Error 한 줄 뒤 `InvalidArgument`이고 아무것도 바뀌지 않는다.
3. 새 것을 만든다: `SpawnActorPlaced`(영속 목록 끝 — UE `RegenerateLevelScriptActor`도 새로 spawn한다, `Level.cpp:5095-5141`) → PrimitiveComponent 검사(11.4절) → label `LevelScript` → `FinishSpawning`(편집 World라 게임 hook은 없다). 어느 단계든 실패하면 새 것을 지우고 그 오류다. 옛 것은 그대로다.
4. 바꿔 단다: `levelScript_`를 새 handle로 대입하고(대입이 옛 간선을 끊는다) 레코드를 고친 뒤, 옛 것을 파괴 요청한다(`DestroyActorFor` — 간선은 이미 끊겼다). 파괴는 다음 정리 단계(Tick·`Settle`)가 한다.
5. 같은 클래스를 다시 줘도 바꾼다(UE와 같다 — 값을 처음으로 돌린다). 이 API는 기록을 남기지 않는다. 되돌릴 수 있는 바꾸기는 `SetLevelScriptRecorded`다(11.10절).

### 11.4 거부와 간선 끊기(LS1a)

| 경로 | 규칙 | 진단(World 로그) |
|---|---|---|
| `SpawnActor`·`SpawnActorDeferred` | `LevelScript` 파생 클래스면 `InvalidArgument`(타입 `IsA` 한 번 — 만들기 전) | Error `LevelScriptSpawnRejected` |
| `AdoptActors`(prefab spawn·붙여넣기·복제) | 묶음에 LevelScript Actor가 있으면 `InvalidArgument`(바꾸지 않는다) | Error `LevelScriptSpawnRejected` |
| `RestoreActor`(구조 되살리기) | 되살린 Actor가 LevelScript면 `InvalidArgument`(레벨 스크립트는 `RestoreLevelScript`가 되살린다 — 11.10절) | Error `LevelScriptSpawnRejected` |
| `DestroyActor`(두 overload)·`RequestDestroy`·수명 만료·KillZ | 보호된 LevelScript(Level 레코드의 것, 생성 중 아님, Level이 파괴 대기 아님)면 `InvalidArgument`. 스크립트 진입 안이어도 요청 때 거부한다(지연 큐에 넣지 않는다) | Warning `LevelScriptDestroyRejected` — LevelScript instance마다 한 번 |
| `AddComponent`(재생성 포함) | 대상이 LevelScript이고 타입이 `PrimitiveComponent` 파생이면 `InvalidArgument` | Error `LevelScriptCollider` |
| `SetLevelScript`·편입·재생성 | 선언 subobject·저장 Component에 PrimitiveComponent가 있으면 그 경로의 실패(11.3·11.5·11.7절) | Error `LevelScriptCollider` |

- 4.6절 "PrimitiveComponent subobject 선언은 타입 등록이 거부"를 고친다: 타입 등록은 World를 모른다. 위 테이블의 만들기 경로 셋(`SetLevelScript`·편입·재생성)과 `AddComponent`가 모든 길을 덮는다. Sparks는 컴파일이 S0802로 먼저 막는다.
- 4.4절 "Sparks `RequestDestroy`는 단계 끝 적용에서 거부"를 고친다: World가 요청 때 거부한다(지연 큐에 넣으면 적용 때 아무도 결과를 받지 못한다). 위치별 1회 보고는 Sparks가 native 결과로 한다(LS3).
- **간선 끊기**: `DestroyActorFor`가 대상이 Level 레코드의 LevelScript면 파괴 대기에 넣기 전에 `levelScript_`를 null로 쓰고 레코드를 비운다(4.4절 — 강한 간선이 회수를 막지 않게). 허용된 파괴(Level 파괴 대기·생성 중 되돌리기·전체 정리·우회 복구·재생성 끝내기·`SetLevelScript`)가 모두 이 한 곳을 지난다. 보호 판정과 허용 마커는 WorldSettings와 같은 마커(`worldSettingsTeardown_` → 이름을 `levelActorTeardown_`으로 바꾼다)를 쓴다. Level 객체가 World API 밖에서 파괴돼 빌릴 수 없으면(`Destroyed`) 레코드만 비운다(Level째 회수된다).

### 11.5 편입 순서(LS1b)

- `AdoptLevel` 검증(바꾸지 않는다): `actors`의 LevelScript Actor(`IsLevelScript`)가 많아야 하나이고, `levelScript_`가 null이 아니면 그 하나와 같아야 한다. 어기면 Error 한 줄(`DuplicateLevelScript`·`LevelScriptNotInLevel`) 뒤 `InvalidArgument`다(편집 열기도 수리하지 않는다 — 저장이 막으므로 정상 파일에는 없다, UE `RepairLevelScript`보다 엄격 — LD5). `levelScript_`가 null인데 LevelScript Actor가 하나 있어도 `DuplicateLevelScript`다(4.9절 테이블). LevelScript의 PrimitiveComponent는 `LevelScriptCollider`로 같다.
- 수명: WorldSettings → 나머지 Actor(배열 순서) → LevelScript다. 레코드는 편입 장부 단계에서 채운다.
- 배치 펼치기와 펼친 노드 참조(LP 3.3절 5단계 — `SpawnLevelPlacements`·`ApplyLevelExpandedReferences`)는 `AdoptLevel` 뒤다. LD8은 펼친 Actor도 LevelScript보다 먼저다. 그래서 `LevelAdoptOptions::deferLevelScript`(기본 거짓)를 둔다. 참이면 `AdoptLevel`이 LevelScript를 Constructed로 두고, 호출자가 펼치기·참조 되살리기 뒤 `World::FinishLevelScript(level)`을 부른다. `AdoptPreparedLevel`(레벨 본문 편입)은 늘 참으로 부르고, 참조 되살리기 다음·내비게이션 편입 창 닫기 전에 끝낸다. 그래서 LevelScript의 Awake·Enable은 펼친 Actor와 되살린 `@edit` 참조를 본다.
- `Result<void> World::FinishLevelScript(ObjectHandle level) noexcept`: 편입할 수 없는 자리(`World::CanAdoptLevelNow()`가 거짓)면 `Busy`(그래서 Tick 안 `EngineStage::LevelStreaming`에서 편입한 레벨도 같은 자리에서 깨운다 — 엔진 런타임 ERD169), Level이 없으면 `StaleHandle`, 파괴 대기면 `Destroyed`, LevelScript가 없거나 이미 진행했으면(Constructed가 아님) 성공, 그 밖은 `FinishSpawning`의 결과다. 실패하면 LevelScript는 Spawn 실패처럼 정리되고(간선을 먼저 끊는다 — 4.4절 `OnAwake` 실패) Level은 이번 실행 동안 LevelScript 없이 돈다. `AdoptPreparedLevel`은 그 실패를 `failedActors`에 센다.
- Start(4.3절): `FinishSpawning`이 시작 큐에 넣는 순서가 그대로 시작 순서다. LevelScript가 그 Level에서 마지막으로 큐에 들어가므로 따로 하는 일이 없다.

### 11.6 언로드·종료 순서(LS1b)

- `DestroyLevel`: 소속 Actor를 파괴 대기에 넣기 전에 LevelScript를 먼저 넣는다(간선은 `DestroyActorFor`가 끊는다). 정리 round는 큐 순서라 LevelScript의 Disable·Destroy가 그 Level의 다른 Actor보다 먼저 돈다. 다른 Actor는 이미 파괴 대기지만 아직 살아 있어 읽을 수 있다(4.3절 테이블).
- `DestroyAllActors`(EndPlay·Shutdown·초기화 실패): Level마다 LevelScript를 먼저 큐에 넣고, 그다음 다른 Actor, 끝으로 WorldSettings(지금 순서)다. 같은 flush 안이라 LevelScript가 먼저 정리된다.
- 우회 파괴 복구(`DestroyBypassedActor`): LevelScript면 Error(`LevelScriptDestroyRejected` — 계약 위반) 뒤 간선을 끊고 정리한다(4.4절).

### 11.7 재생성(LS1b)

- `RegenerationSlot::levelScript`: 옛 Actor가 그 Level의 LevelScript였다. 끝내기는 허용 마커로 간선을 끊는다.
- 채우기(`SpawnActorForRegeneration`): LevelScript 자리는 LevelScript 파생만, 아닌 자리는 LevelScript 파생이 아닌 클래스만 채운다(R3이 일반 Actor의 기반을 LevelScript로 바꾸면 Level에 둘째가 생긴다). 어기면 Error 뒤 `InvalidArgument`다(그 Actor는 잃는다 — 다른 기반 변경 실패와 같다). 채우면 간선과 레코드를 새 Actor로 잇는다(4.4절 R3).
- 재생성 묶음의 깨우기 순서(LD8 — 묶음 안 LevelScript를 마지막에)는 Sparks 재생성 묶음이 정한다(LS3).

### 11.8 저장·쿠킹·로드(LS2)

- `ValidateLevelForSave`(LevelPackage 6.4절 테이블의 LD5·LD6 `SoftEntityId` 행): 세 지점 모두 LD5(`LevelScriptNotInLevel`·`DuplicateLevelScript`)와 LD18(`LevelScriptCollider` — 새 `LevelDiagnosticCode`·`AssetDiagnosticCode`)을 본다. EditorSave·Cook은 LevelScript와 그 Component의 `SoftEntityId`가 다른 Level을 가리키면 `CrossLevelReference`다. CookedLoad 위반은 로더가 `CorruptData`로 바꾼다(지금 길 그대로).
- prefab 본문: 원형 Actor·세션 추가 Actor가 LevelScript면 `PrefabUnsaveableNode`(4.7절 테이블).
- 시험: 넘겨받은 CookedLoad 로더 위반 시험(LevelPackage 03 3.7절), LevelScript 파생 클래스 cookKey 시험, Tryout 복제가 간선을 복제본 안으로 잇는 시험(`LevelScript_TryoutCopyRebindsInsideCopy`).

세부(개정 4, LS1 push 뒤):

- **검사 자리**: `World/Private/LevelSaveChecks.cpp`다. LD5 중복은 WorldSettings 규칙과 같은 `actors` 한 번 훑기(`CheckLevelActors` — 출시 빌드 로드마다 도는 검사라 순회를 늘리지 않는다)가 보고, 나머지는 `CheckLevelScriptRules`가 CookedLoad가 일찍 끝나기 전에 본다. 그래서 LD5·LD18은 세 지점 모두 보고, `SoftEntityId` 규칙은 EditorSave·Cook만 본다. 편입 전 Level(쿠커 임시 Registry)에도 쓰므로 World 장부가 아니라 Level 그래프를 읽는다. 레벨 스크립트는 `actors`(null 원소 제외) 가운데 `LevelScript` 형(파생 포함 — 타입 lease `IsA`)인 Actor다.
- **LD5 진단**(편입 거부 `CheckAdoptedLevelScript`와 같은 위반 — 진단은 Actor마다·필드마다라 둘이 함께 나올 수 있다. 편입은 첫 위반 하나만 로그로 남긴다):
  - `levelScript` 필드가 가리키지 않는 레벨 스크립트마다 `DuplicateLevelScript`다(object = 그 Actor, fieldPath `actors[i]` — WorldSettings 진단과 같은 꼴). 필드가 null인데 하나 있어도 이 진단이다(어느 것이 Level의 것인지 정할 수 없다 — 4.9절 테이블).
  - 필드가 null이 아닌데 `actors`에 없으면 `LevelScriptNotInLevel`이다(object = Level, target = 필드 값, fieldPath `levelScript`). 이때 그 레벨 스크립트는 이 Level의 것이 아니므로 LD18·`SoftEntityId` 검사는 하지 않는다. 편집기 저장·쿠킹은 필드가 다른 Level 객체를 가리키는 LD6 Object 참조 위반(`CrossLevelReference`)도 함께 낸다.
- **LD18 진단**(새 코드 `LevelScriptCollider` — World `LevelDiagnosticCode`와 `AssetDiagnosticCode` 끝에 더한다): 필드가 가리키는 레벨 스크립트의 `components` 가운데 `PrimitiveComponent` 형마다 하나다(object = 레벨 스크립트, target = 그 Component, fieldPath `components[i]`). EditorOnly Component도 센다(실행 중 `AddComponent` 거부와 같다).
- **LD6 `SoftEntityId`**(EditorSave·Cook): 노드는 LD6 소속과 같은 정의인 레벨 스크립트와 그 Outer 아래 객체(Component·instanced 하위 객체)다. 이를 지점의 구성으로 고른다: 저장 불가 클래스·Runtime 출처는 빼고, Cook이면 EditorOnly 클래스 부분 트리와 EditorOnly 필드도 뺀다 — 쿠킹 결과에 없는 값으로 쿠킹이 실패하지 않는다. 노드마다 따로 graph 저장을 한 번 돌린다(Admit — 집합 밖 참조는 null, 저장 hook에는 객체 순번이 없다). 이때 `referencesOnly`는 끈다(`SoftEntityId`는 참조를 담지 않아 참조만 저장 모드가 건너뛴다). 인코더 hook `SubstituteStruct`로 `SoftEntityId` 값과 프레임 사슬의 경로를 모은다(PropertyBag·InstancedStruct·Map 값·Optional 안도 잡힌다). 값이 없으면 끝난다. 값이 있으면 값 쪽 Guid 집합을 만들고 `actors`를 한 번 훑어 이 Level Actor의 `entityGuid`를 지운다(큰 레벨에서도 Actor 수만큼 집합을 만들지 않는다). 남은 값마다 `CrossLevelReference`다(object = 그 노드, fieldPath = 값의 경로 — 배열 원소는 `list[1]`, Map·Set 항목·PropertyBag처럼 텍스트로 쓸 수 없는 경로는 맨 위 필드 뒤 `[...]`). 같은 노드·같은 경로는 하나만 담는다. `subPath`는 보지 않는다.
- **결정 LS2-D1(권장안)**: "다른 Level을 가리킴"은 "이 Level Actor의 entity가 아님"으로 판정한다. 그래서 지운 같은 Level Actor를 가리키는 값도 위반이다. 저장 값은 Level 정보를 담지 않아 둘을 가를 수 없다(WE-D19 — 같은 Level이면 원래 `entityGuid`, 다른 Level이면 Entity ID, 레벨 인스턴스가 아닌 Level에서는 둘이 같다). 조용히 받아 로드 뒤 풀리지 않게 두지 않는다. 대안 "로드 때 풀리지 않는 값은 Warning만"은 다른 Level 값이 상주하는 그 Level Actor로 풀려 LD6을 우회하므로 택하지 않는다.
- **결정 LS2-D2(권장안, 리뷰 뒤)**: 같은 Level의 prefab 배치가 펼친 Actor(Transient `spawnedActors` — PF D15)를 가리키는 `SoftEntityId`도 위반이다. 레벨 스크립트는 펼친 노드를 weak 참조로만 가리킨다(펼친 노드 참조 행 — LD17, 3장 4.6절 "prefab 배치가 펼친 Actor"). 펼친 Actor의 entity는 prefab 원형 경로에서 파생되는데(`DerivePrefabAddressEntity`), World 검사는 원형을 모르고 쿠커 임시 Registry는 배치를 펼치지 않아 검증할 수 없기 때문이다. 대안 "이 Level 배치의 파생 entity를 집합에 넣는다"는 검사가 원형 적재에 의존하게 되므로 택하지 않는다.
- **후속(LS4·WP)**: (1) LS4 편집기는 같은 Level Actor를 지울 때 레벨 스크립트의 `SoftEntityId` 값이 그 Actor를 가리키면 경고하고 비울 수 있게 한다(LS2-D1이라 그대로 두면 저장·Tryout이 막힌다). 진단에서 필드로 이동하는 기능과, 펼친 노드에는 weak 참조만 제안하는 "참조 추가"(LS2-D2)도 함께 넣는다. (2) World Partition 셀 Actor를 `SoftEntityId`로 가리키는 일(3장 4.6절 "World Partition 셀")은 WP 단계에서 이 판정을 셀 소속으로 넓힌다 — 지금은 셀이 없다.
- **CookedLoad**: `LevelBodyAdoptChecks::cookedLoad`(로더가 켠다)가 위반마다 Error 로그를 남기고 `CorruptData`를 돌려준다. 만든 객체는 root를 놓아 GC가 회수한다(지금 길 그대로).
- **prefab 본문**: `Prefab/Private/PrefabBody.cpp` `CheckSaveable`이 `Level` 파생과 같이 `LevelScript` 파생 노드를 `PrefabUnsaveableNode`(`Unsupported`)로 거부한다. 원형 Actor와 세션 추가 Actor가 같은 길을 지난다.
- **문서**: LevelPackage 06-World 6.4절(코드 목록·테이블의 LD18 행·`SoftEntityId` 문단), AS 04 4.6절 테이블(`LevelScriptCollider` 등록), Prefab 08-Pf2 "LS에서 더한다" 문장.
- **시험**:
  - World(`LevelScriptTests.cpp`) `LevelScript_SaveChecksStructure`: 세 지점에서 LD5(필드 null인데 하나·둘·필드가 actors 밖·필드가 actors 밖인데 actors에 레벨 스크립트 하나 — 중복과 소속 밖 둘)와 LD18을 본다(편입 전 그래프 — 편집 경로가 만들지 못한다). `LevelScript_SaveChecksSoftEntities`(편집 World): 같은 Level `SoftEntityId`는 통과하고, 다른 entity는 레벨 스크립트 필드와 Component(배열 원소 `list[i]`·Map 값 둘이 `byKey[...]` 하나로·Optional·PropertyBag) 모두 EditorSave·Cook에서 `CrossLevelReference`, CookedLoad에서는 위반이 아니다. EditorOnly 필드 값과 EditorOnly 클래스 Component의 값은 Cook에서 보지 않는다. 지운 같은 Level Actor 값은 위반이다(LS2-D1). 일반 Actor의 다른 entity 값은 위반이 아니다. 진단의 object·target·fieldPath도 확인한다.
  - LevelAssets(`LevelPreparedTests.cpp`) `LevelPackage_LevelScriptCookedLoadRejects`: 필드를 비운 본문을 `cookedLoad` 검사로 준비하면 `CorruptData`이고, World에 Level이 남지 않으며, GC가 회수한다(살아 있는 객체 수가 준비 전과 같다). 필드를 비우는 데 `World/Private/LevelGraphTestAccess.h`를 쓰므로 EngineTests `TestGroupInternals`에 `LevelAssets → World`를 더한다.
  - Prefab(`PrefabBodyTests.cpp`) `PrefabAsset_RejectsUnsaveableNodes`에 LevelScript 노드 경우를 더한다.
  - LevelAssetsEditor(`LevelScriptHookTests.cpp`) `LevelScriptHooks_LevelScriptClassEntersCookKey`: 레벨 스크립트가 든 레벨이면 키 공급이 그 클래스로 불리고, 참이면 키가 바뀐다.
  - LevelAssetsEditor(`TryoutLevelCopyTests.cpp`) `LevelScript_TryoutCopyRebindsInsideCopy`: Tryout 사본의 `GetLevelScript`가 사본 Level 안의 Actor(같은 entity Guid)이고 깨어 있으며, 같은 Level을 가리키는 `SoftEntityId` 값은 그대로 옮기고, 편집 World의 것은 그대로다. 레벨 스크립트 값이 다른 entity를 가리키면 Tryout 복사가 EditorSave 검사로 `InvalidArgument`다(편집 World는 필드를 비울 공개 길이 없어 `SoftEntityId` 위반으로 본다).

### 11.9 Sparks(LS3 — Sparks 세션)

- `class Stage1 : LevelScript` 끝단: 저장·쿠킹·로드·수명 순서 시험(8절 수명 행), S0413·S0801·S0802는 이미 있다.
- `RequestDestroy`의 거부(World `InvalidArgument`)를 위치별 1회 보고(fault 아님 — 4.4절).
- R3 재생성 묶음이 LevelScript를 그 Level의 묶음에서 마지막에 깨운다(LD8).
- 설계: ScriptRuntime 42장 34절(개정 401 — 무시한 요청의 위치별 기록 `VmHostCall::Ignore`·`RefusedRequestCapture`, 재생성 끝내기 두 번 돌기, 끝단 시험 `ScriptLevelHooks/Tests`).
- 상태: 끝. LS3a 위치별 보고(VM `VmSession::IgnoredSites`·ObjectRuntime `RefusedRequestCapture`·`ScriptHost` Warning — 위치마다 한 줄, 그 뒤는 세기만), LS3b 재생성 끝내기 두 번(`ScriptRegenerationHandler::FinishesLast` — World 판정은 `IsLevelScript`), LS3c 끝단 시험(`ScriptLevelHooks/Tests/ScriptLevelScriptTests.cpp` — 저장·쿠킹·로드, 내림 순서, cookKey, 위치별 보고, 재생성 순서).
- 남은 빈틈(LS3 밖): Sparks `Log.*`가 엔진 로그로 가지 않는다(ScriptRuntime 12-EI3b2). 그래서 끝단 시험은 내림 순서를 로그가 아니라 WorldService(`Trail`) 값으로 본다.

### 11.10 편집기(LS4 — Game Play 세션)

모듈은 LevelEditor다. 파일은 `LevelEditor/Private/LevelScript`에 둔다.

| 단계 | 내용 | 기다리는 것 |
|---|---|---|
| LS4a | 이름 계산(`LevelScriptNames` — 4.8절 "생성 경로"의 구간 바꾸기, 예약 이름, 충돌 번호, 필드 이름). 화면과 파일을 모르는 순수 계산이다 | 끝(2026-12-27) |
| LS4b | Outliner "레벨 스크립트" 항목과 Details 편집, 명령 거부(4.1절), 레벨 스크립트 제거(아래) | 구현 끝(2026-12-28), 엔진 빌드와 화면 확인은 묶음 끝에 |
| LS4b1 | 되돌리기 기반: `World::DestroyLevelScript`·`RestoreLevelScript`, `SetLevelScriptRecorded`(아래). 화면을 모른다. LS4b보다 먼저 한다 | 끝(2026-12-27) |
| LS4c1 | 새 파일의 내용(`LevelScriptSource` — 4.8절 "템플릿")과 기반 클래스 검사. 화면과 파일을 모르는 순수 계산이다 | 끝(2026-12-28) |
| LS4c2 | 프로젝트 설정 `defaultLevelScriptClass`와 읽기(`ReadDefaultLevelScriptClass`). 없는 이름이나 레벨 스크립트가 아닌 클래스면 까닭을 보이고 멈춘다. 기본값으로 대신하지 않는다 | 끝(2026-12-28) |
| LS4c3 | 작업 공간 조회(SparksTools `LevelScriptWorkspace`): 패키지 목록, 클래스의 파일, 경로의 상태, 새 파일을 임시로 컴파일한 검사. 화면을 모른다 | 끝(2026-12-28) |
| LS4c4 | 자리와 내용 정하기(`LevelScriptFilePlan`)와 파일 쓰기. 패키지 폴더 찾기(EditorBackend `FindSparksPackageFolders`). 화면을 모른다 | 끝(2026-12-28) |
| LS4c5 | 셸 접점(EditorFramework `SparksProject`): 패키지·schema 폴더, 프로그램 변화 알림, 저장 컴파일 상태 | 끝(2026-12-28, 병합 전 — Sparks EI13b push 뒤) |
| LS4c | 레벨 스크립트 열기 명령과 화면: Outliner 두 번 누르기와 메뉴, 이름·패키지 창, 기다리기, 외부 편집기로 열기 | 끝(2026-12-28, 병합 전 — Sparks EI13b push 뒤) |
| LS4d1 | 요청 URI 짓기(`LevelScriptRequests` — 4.8절의 JSON과 percent 인코딩). 화면과 파일을 모르는 순수 계산이다 | 끝(2026-12-28) |
| LS4d2 | 작업 공간 조회에 참조와 이벤트를 더한다(`LevelScriptWorkspace`): 클래스 체인에서 Sparks가 아는 가장 가까운 타입, 그 타입의 이벤트 목록, 필드 이름을 넣어 컴파일한 검사. 화면을 모른다 | 끝(2026-12-28, 병합 전) |
| LS4d3 | 편집 보내기: VS Code면 URI 하나(`SourceCodeAccess`), 다른 편집기면 `EditLevelScript`로 얻은 원문을 파일에 쓴다(`SendLevelScriptEdit`) | 끝(2026-12-28, 병합 전 — 설정을 읽는 시험은 엔진 빌드 때 돌린다) |
| LS4d4 | 명령과 화면: 필드 이름 정하기, 이름 창, 컴파일된 필드 기다리기와 값 지정, Outliner 메뉴 | 끝(2026-12-28, 병합 전 — 레벨을 여는 시험과 화면은 엔진 빌드 때 돌린다) |
| LS4d5 | VS Code 확장이 요청을 맞는 창으로 넘기기(`folder` 키 — 4.8절 "창 고르기"). **구현함(2026-12-28)**: `Tools/VSCode/sparks`의 `levelScriptTarget.ts`·`levelScriptInbox.ts`, 시험은 `npm test`. 실제 VS Code에서 본 것은 [Sparks 쪽 문서](../SparksLevelScriptCommands.ko.md) 5절. Sparks 세션의 리뷰가 남았다 | Sparks EI13b push |
| LS4d6 | 레벨 스크립트가 가리키는 Actor를 지울 때의 경고(11.8절 후속 (1)) | 끝(2026-12-28, 병합 전 — 시험은 엔진 빌드 때 돌린다. 실제 Sparks 필드로 뜬 창의 확인은 LS4e) |
| LS4e | 창 self-test(11.10절 "창 검사")와 스냅숏 확인, 실제 VS Code 확인(별도 사용자 폴더와 별도 데스크톱) | LS4d2–LS4d6. self-test 코드는 씀(2026-12-28), 실행은 RocksStrata를 빌드한 뒤다. VS Code에서는 네트워크 서버를 묻는 창, 신뢰를 준 뒤의 진행, 저장하지 않은 변경이 있는 파일만 아직 보지 않았다 |

- **되돌리기(LS4b1)**: 바꾸기 하나는 구조 기록 둘이다 — 옛것을 없앤 기록과 새것을 만든 기록. 액터의 기록(`SubtreeRecord` — [RocksStrata 17장](../RocksStrata/17-StructuralChanges.ko.md))을 그대로 쓰고 루트 종류 `LevelScript`만 더한다. 그래서 undo·redo가 같은 handle, 이름, Level 안의 자리, 값, 다른 객체가 가리키던 weak 참조를 되살린다.
  - `World::DestroyLevelScript(actor, hold)`: `DestroyActor(actor, hold)`와 같고 레벨 스크립트만 받는다. `levelScript` 간선을 끊고 파괴 대기에 넣는다. Level의 레벨 스크립트가 아닌 액터는 `InvalidArgument`다. 편집 World 전용이다. 실패하면 간선도 그대로다.
  - `World::RestoreLevelScript(level, …)`: `RestoreActor`와 같고, 되살린 뒤 `levelScript`를 잇는다. Level에 이미 하나가 있으면 `AlreadyExists`, 되살린 것이 LevelScript가 아니면 `TypeMismatch`, PrimitiveComponent가 있으면 `InvalidArgument`(`LevelScriptCollider`)다. 실패하면 되살린 것을 지우고 Level에는 레벨 스크립트가 없다.
  - `SetLevelScriptRecorded(history, world, level, scriptClass)`(EditorBackend): 옛것이 있으면 없애고 기록한 뒤 새것을 만들고 기록한다. `levelScript`는 `actors`와 같은 장부 간선이라 강한 참조 끊기에 넣지 않는다. 클래스는 아무것도 바꾸기 전에 검사한다(`World::CheckSetLevelScript`). 새것을 만들다가 실패하면 옛것을 없앤 기록이 Transaction에 남으므로, 다른 기록 진입점처럼 호출자가 Transaction을 취소해 되돌린다.
  - 기록 밖에서 다른 레벨 스크립트가 생긴 뒤의 undo·redo는 되살리기를 Warning과 함께 건너뛴다. Level에는 하나뿐이다. 오류로 두면 실행 취소가 그 자리에서 늘 멈춘다. 편집기는 늘 `SetLevelScriptRecorded`를 Transaction 안에서 부른다(LS4c의 컴파일 완료 뒤 만들기도 같다).
  - 옛것을 가리키던 강한 참조는 끊어 기록한다(액터 삭제와 같다). 새것으로 옮기지 않는다. 클래스가 다르면 맞는 참조인지 알 수 없다.
- **Outliner 항목(LS4b)**: Level에 레벨 스크립트가 있을 때만 World 줄 바로 아래 첫 줄에 "Level Script" 항목 하나를 둔다. 정렬 열과 방향에 관계없이 폴더와 Actor보다 먼저다. Type 열은 클래스 이름이고 아이콘은 `ClassIcons/LevelScript`다. 검색은 보이는 이름으로 거른다. 바닥 줄의 Actor 수와 고른 수에는 넣지 않는다.
  - 고르면 문서 선택에 레벨 스크립트 Actor가 들어가 Details가 그 값을 편집한다. Ctrl로 다른 Actor와 함께 고를 수 있다. 뷰포트 기즈모의 대상에서는 뺀다. Component를 더하면 root가 생길 수 있어 root가 없다는 것만으로는 막히지 않는다. 그 root에 붙은 Actor는 레벨 스크립트와 함께 골라도 옮길 수 있다.
  - 눈 칸, 이름 바꾸기, 끌기, 폴더로 옮기기, 붙이기, 붙일 부모 후보, 전체 선택·뒤집기, 참조 에셋 메뉴에서 빠진다. 다른 것을 이 줄에 놓으면 까닭을 보이고 거부한다. 고른 것에 레벨 스크립트가 들어 있으면 Delete는 꺼진다. 섞인 선택에서 나머지만 지우면 무엇이 지워졌는지 알기 어렵다. 판정은 문서의 선택으로 한다. 그 줄이 검색에 빠져 있어도 같고, 폴더를 함께 골랐어도 폴더만 지우지 않는다. 레벨 스크립트의 Component를 골랐으면 뷰포트의 Delete처럼 그 Component를 지운다. 트리에서 Ctrl+A를 누르면 레벨 스크립트는 빼고 고른다. 두 번 누르기는 LS4c의 "열기"가 맡고, 그때까지 아무 일도 하지 않는다(뷰포트를 맞추지 않는다).
  - 문맥 메뉴의 "Remove Level Script"가 제거다. 한 번의 undo로 되돌아온다. Tryout World처럼 바꿀 수 없는 곳에서는 꺼진다.
  - Details의 객체 참조 후보에서 레벨 스크립트와 그 Component를 뺀다. "Use Selected"도 이들을 건너뛴다. UE의 액터 선택기도 편집할 수 없는 Actor를 보이지 않는다. Component 더하기 목록에서는 PrimitiveComponent를 뺀다(LD18 — World가 거부한다).
- **명령(LS4b)**: `WorldCommands::SetLevelScript(header, level, scriptClass, select)`가 `SetLevelScriptRecorded`를 Transaction 하나로 부른다. 범위 이름은 "Set Level Script", 클래스가 비면 "Remove Level Script"다.
  - 옛것과 그 Component를 선택에서 먼저 뺀다. 옛것을 고르고 있었거나 `select`가 참이면 새것을 고른다.
  - 실패하면 `DestroyObjects`와 같은 규칙으로 되돌린다: 바깥 Transaction이 없으면 취소하고, 있으면 선택만 되돌리고 바깥이 취소한다.
  - 레벨 스크립트가 없는데 지우라고 하면 기록 없이 성공이다.
  - `SpawnActor`와 `DestroyObjects`는 WorldSettings처럼 레벨 스크립트를 Warning과 함께 거부한다. 하나라도 들어 있으면 `DestroyObjects`는 아무것도 지우지 않는다. `ActorFolders`의 만들기·옮기기도 대상에 레벨 스크립트가 있으면 `InvalidTarget`이다.
- 같은 패키지의 최상위 선언, 그리고 Sparks가 이미 쓰는 타입 이름(`World`, `Actor` 등)은 클래스 이름 충돌로 본다. LS4c가 `PickLevelScriptName`의 질문을 새 파일 검사(아래 LS4c3)로 답한다. 기반이 Sparks 클래스면 그 모듈의 최상위 선언도 충돌이다. import가 그 이름을 모두 도입해 겹치면 컴파일되지 않는다(SL 3.4절). 기반에서 물려받는 멤버 이름도 같다(`Enabled`, `Components`, 기반의 `fn Intro` 등). 클래스 이름이 물려받은 멤버와 같으면 S0310이다.
- **새 파일의 내용(LS4c1)**: 기반이 C++ 클래스면 import 줄이 없다. Sparks 클래스면 `import <경로>;` 줄과 빈 줄을 앞에 두고, 다른 패키지면 경로 앞에 패키지 이름을 붙인다. 쓸 수 없는 기반은 파일을 만들기 전에 까닭을 보이고 멈춘다: Sparks에서 상속할 수 없는 C++ 클래스(노출되지 않음, `NotScriptExtensible`, 구현하지 않은 추상 함수가 있음), 대상 패키지가 core(4.8절), `open class`가 아님, 기반의 패키지가 대상 manifest의 `dependencies`에 없음. manifest를 대신 고치지 않는다.

- **작업 공간 조회(LS4c3)**: `LevelScriptWorkspace`는 패키지 폴더와 schema 폴더를 읽어 한 번 컴파일하고 세 가지를 답한다. 디스크의 저장된 내용을 본다. 열 때마다 새로 만들고 쥐고 있지 않는다.
  - 패키지: 이름, 폴더, profile, `dependencies`. manifest에 오류가 있는 패키지는 목록에 있지만 새 파일을 만들 수 없다.
  - 클래스의 파일: 도구 이름(`Levels.Stage01.Stage01` — 모듈 경로와 클래스 이름)으로 찾는다. 프로그램 하나에 같은 모듈 경로가 둘 있을 수 없으므로 패키지 이름이 없어도 하나로 정해진다. 구문 오류가 있는 파일도 찾는다. 사용자가 고치려고 여는 파일이기 때문이다.
  - 경로의 상태: 비었음, LevelScript 파생 클래스가 있음(그 파일을 쓴다 — LD19), 다른 것이 있음. 대소문자를 무시하고, 파일 `X.spark`와 폴더 `X/`의 공존도 겹침으로 본다. 앞 마디가 모듈 파일이면 막힌 경로다. 마지막 이름에 번호를 붙여도 풀리지 않으므로 까닭을 보이고 멈춘다.
  - 새 파일 검사: 디스크에 쓰지 않고 그 내용을 넣어 컴파일한다. 새 파일에 이름 진단(S0307·S0309–S0313)만 나면 "이름이 쓰임", 다른 진단이 나면 그 진단이 까닭이다. 이름 규칙을 편집기에 다시 만들지 않으므로 컴파일러와 어긋나지 않는다. 다른 파일에 원래 있던 오류는 막지 않는다.
- **패키지 고르기(LS4c4)**: 후보는 레벨과 소유자가 같은 패키지다. 소유자는 플러그인 폴더(그 콘텐츠의 레벨)나 프로젝트다. 레벨 파일이 든 폴더나 그 조상이 패키지면 가장 가까운 그것이 답이다. 아니면 후보가 하나일 때 그것을 쓰고, 둘 이상이면 이름 창에서 고른다. 창은 폴더 경로 순의 첫 후보를 초안으로 둔다. 몰래 고르지 않는다.
  - 프로젝트에 패키지가 하나도 없으면 이름 창이 새 패키지 `Scripts/`를 함께 만든다고 알리고, 확인하면 `SparksPackage.json5`(이름은 프로젝트 이름을 4.8절 규칙으로 바꾼 것, profile core)를 쓴다. 플러그인에 패키지가 없으면 프로젝트의 패키지를 후보로 삼지 않고 까닭을 보인다. 플러그인의 콘텐츠가 프로젝트를 참조하게 되기 때문이다.
  - 폴더 찾기는 빌드 도구(`SparksCompileRunner.PackageRoots`)와 같은 규칙이다. 빼는 폴더는 `IsSparksExcludedPath`가 정하고, 패키지 안으로는 내려가지 않으며, 링크를 만나면 오류다. 빌드 도구가 거부할 프로젝트에 파일을 만들지 않는다.
- **파일 쓰기(LS4c4)**: `CreateNew`로 만든다. 검사한 뒤에 다른 프로그램이 같은 파일을 만들었으면 덮어쓰지 않고 까닭을 보인다. 만든 폴더와 파일은 되돌리기에 넣지 않는다. undo는 Level의 레벨 스크립트만 되돌린다(4.8절 "파일은 지우지 않는다"와 같은 뜻이다).
- **셸 접점(LS4c5)**: `SparksProject`는 셸이 구현하고 `PanelContext`와 `LevelEditorMenuContext`로 준다. 편집기 명령은 셸의 저장 컴파일과 session 소유자를 직접 알지 않는다.
  - 폴더: 패키지 폴더(`FindPackageFolders`)와 schema 폴더(`FindSchemaFolders`)를 따로 답한다. 패키지 폴더는 저장 컴파일이 꺼져 있어도 답한다. 있는 레벨 스크립트의 파일을 여는 데는 컴파일이 필요 없다.
  - schema 폴더는 저장 컴파일이 도구에 넘기는 것과 같다(`FindSparksSchemaFolders` — SDK의 엔진 schema, 게임 출력의 schema, 있으면 리터럴 사전). 폴더가 없으면 찾지 못한 까닭을 답한다. 그 프로젝트는 저장 컴파일도 실패하므로 파일을 만들지 않는다.
  - 알림: `ShellSparksEditScripts`의 알림은 받는 쪽이 하나다. `SparksProject`가 그 하나가 되어 여러 명령에 나눈다. 더한 명령은 셸이 끝나기 전에 뗀다(`ShellFrameExtension::detach`).
  - 상태: 저장 컴파일이 꺼진 까닭은 "Compile Sparks Scripts" 항목의 툴팁과 같은 글이다.
- **열기 명령(LS4c)**: `LevelScriptOpener`가 흐름을, `LevelScriptWait`가 기다리기를 맡는다. 한 번에 하나만 기다린다.
  1. Level에 레벨 스크립트가 있으면 그 클래스의 파일을 연다. C++ 클래스면 열 수 있는 Sparks 파일이 없다고 알린다.
  2. 없으면 계획을 세우고, 필요하면 이름 창을 거쳐 파일을 만든 뒤 바로 외부 편집기로 연다. 컴파일을 기다리는 동안에도 사용자가 코드를 쓸 수 있다.
  3. 클래스가 이미 등록되어 있으면 그 자리에서 지정한다. 아니면 진행 알림 "Waiting for the level script to compile"을 띄우고 `SparksProject`의 알림마다 클래스를 다시 찾는다. 찾으면 `WorldCommands::SetLevelScript`(select 참)를 부르고 알림을 닫는다.
  4. 컴파일 실패, 적용 거부, 막힘이면 알림의 둘째 줄을 그 까닭으로 바꾸고 계속 기다린다. 까닭이 없을 때의 둘째 줄은 파일 경로다. 알림의 Cancel은 기다리기만 끝내고 파일은 둔다.
  5. 레벨을 닫거나 다른 레벨을 열어도 끝난다. "막힘"일 때만 남는다. 그 레벨을 다시 열어야 풀리는데, 같은 레벨을 바로 다시 여는 명령이 없어 다른 레벨을 거치기 때문이다. 돌아오면 다시 지정해 본다. 기다리는 사이 다른 레벨 스크립트가 생겼으면 그 자리에서 끝낸다.
  6. Tryout 중이거나 Transaction이 열려 있으면 지정을 미뤘다가 끝난 뒤 프레임에서 다시 한다. 끌기 도중의 Transaction에 섞이지 않는다.
  - 알림이 오지 않는 까닭은 `SparksProject::CompileState`를 프레임마다 보고 적는다: 저장 컴파일이 꺼짐(프로젝트 폴더가 지워짐 등), 사용자가 취소함, 이미 실패해 있음. 등록된 클래스를 지정하지 못한 까닭이 있으면 그것이 먼저다.
  - 기다리는 동안 다시 열면 새로 만들지 않고 그 파일을 연다.
  - 저장 컴파일이 꺼져 있으면(SDK 밖에서 빌드한 Strata, 프로젝트 없음) 파일을 만들기 전에 까닭을 보이고 멈춘다. 만들어도 클래스가 생기지 않아 끝없이 기다리게 된다.
  - 저장한 적 없는 레벨은 처음 저장할 경로로 이름을 짓는다.
  - Tryout 중에는 꺼진다. 파일 열기만은 Tryout 중에도 된다(1번).
  - 열지 못하면 실패 알림 "Could not open the level script"를 띄우고 둘째 줄에 까닭을 적는다.
- **이름 창(LS4c)**: `LevelScriptNameDialog`다. 계획이 이름이나 패키지를 정하지 못할 때만 뜬다. 패키지 칸은 고를 것이 둘 이상일 때만 있다. 이름이 이름 규칙(4.8절)을 통과해야 Create가 켜진다. 창이 닫힌 뒤 작업 공간을 다시 읽는다. 창이 떠 있는 동안 디스크가 바뀌었을 수 있다. 프로젝트에 패키지가 하나도 없으면 Create가 `Scripts` 패키지부터 만든다. 새 패키지에서 쓸 수 없는 기반은 이름을 묻기 전에 거부한다. 패키지를 만든 뒤 다른 까닭으로 멈추면 패키지는 남기고, 남았다고 까닭에 적는다.
- **자리(LS4c)**: 명령은 레벨 편집기 메뉴의 "Open Level Script"(UE 툴바 Blueprints 메뉴의 "Open Level Blueprint"와 같은 자리 — Sparks 메뉴의 첫 항목), Outliner의 레벨 스크립트 줄 두 번 누르기와 그 줄 문맥 메뉴의 "Edit Level Script"다. 레벨 스크립트가 없는 레벨에서도 첫째 자리로 만든다. 첫째 자리의 섹션 이름은 `LevelEditorLevelScriptSection`(제목 "Level Scripts")이다.
- **편집 보내기(LS4d3)**: `EditLevelScript`를 디스크의 원문에 먼저 계산한다. 이름이 겹치는지(`LevelScriptEdit::nameTaken`)와 편집할 수 없는 까닭을 편집기 화면에서 바로 알리기 위해서다. 그 뒤 VS Code면 URI만 열고 원문은 쓰지 않는다. 저장하지 않은 내용까지 아는 언어 서버가 다시 계산한다. 다른 편집기면 계산한 원문을 원자 교체로 쓰고 커서의 줄을 연다.
- **참조와 이벤트 추가(LS4d2–LS4d4)**: 자리는 Outliner 문맥 메뉴의 Actor Options 묶음이다. 레벨 Actor 하나를 골랐을 때 "Add Reference to Level Script"와 하위 메뉴 "Add Level Script Event"가 보인다. 뷰포트에는 아직 문맥 메뉴가 없다(RocksStrata 44장 "명령"의 Visibility 하위 메뉴와 같은 사정). 생기면 이 묶음을 함께 쓴다.
  - 켜지는 조건: 같은 Level에 Sparks로 쓴 레벨 스크립트가 있고, 레벨이 읽기 전용이 아니고, Tryout 중이 아니다. 꺼지면 툴팁이 까닭이다. 레벨 스크립트가 없으면 먼저 "Open Level Script"로 만들라고 알린다. 저장 컴파일이 꺼져 있으면 원문을 검사할 schema를 찾을 수 없고 필드도 생기지 않으므로, 고른 뒤 까닭을 알림으로 보이고 멈춘다.
  - 하위 메뉴는 열 때 작업 공간을 읽어, Actor의 타입이 가진 이벤트를 가까운 클래스부터 클래스 이름으로 묶어 보인다. 읽지 못했거나 이벤트가 없으면 꺼진 항목 하나가 까닭을 보인다.
  - 타입: Actor의 클래스에서 기반으로 올라가며 Sparks가 아는 첫 클래스다. Sparks 클래스면 그 모듈을 함께 넘긴다. 레벨 스크립트의 패키지가 그 모듈을 import할 수 없으면(다른 패키지이고 `dependencies`에 없음) 그 클래스를 건너뛰고 기반으로 올라간다. manifest를 대신 고치지 않는다.
  - 이미 있는 필드: 레벨 스크립트의 편집 가능한 참조 필드 가운데 그 Actor를 가리키는 것이 있으면 그 필드를 쓴다. 참조 추가는 커서만 옮기고, 이벤트 추가는 그 필드에 handler를 넣는다. 이벤트를 넣을 때는 필드의 타입이 그 이벤트를 가진 것만 센다. `Actor?` 필드에 `Door`의 이벤트를 넣을 수 없으면 새 필드를 만든다. C++ 기반 클래스의 필드도 Sparks에 노출된 것이면 쓴다. 노출되지 않은 필드는 원문에서 부를 수 없으므로 건너뛴다.
  - 기다리는 필드: 그 Actor의 필드가 컴파일을 기다리고 있으면 새로 만들지 않고 그 필드를 쓴다. 요청에 참조를 함께 넣으므로 VS Code가 앞 요청을 아직 저장하지 않았어도 된다.
  - 이름: Actor의 표시 이름을 4.8절 규칙으로 바꾸고, 겹치면 번호를 붙인다. 겹치는지는 LS4c3처럼 필드를 넣은 원문을 컴파일해 답한다(`nameTaken`). 원문에 이름과 타입이 같은 필드가 이미 있어도 겹친 것으로 본다. 같은 클래스에 넣고 기다리는 필드의 이름과, 컴파일러가 모르는 C++ 기반 클래스의 필드 이름도 뺀다. 두 경우 모두 대소문자를 무시한다. 표시 이름이 없는 Actor는 클래스의 짧은 이름을 쓴다. 버린 글자가 있거나 비었으면 이름 창을 띄운다. 창은 새 레벨 스크립트의 이름 창과 같은 것이고 패키지 칸이 없다.
  - 기다리기: 새 필드를 넣을 때만 기다린다. LS4c의 기다리기(`LevelScriptWait`)를 함께 쓰고, 다른 것은 할 일(`LevelScriptWaitTask`)뿐이다. 여러 Actor를 잇달아 넣을 수 있도록 필드마다 하나씩 기다린다. 레벨 스크립트의 클래스에서 그 이름의 필드를 찾으면 고른 Actor를 지정한다. 값 지정은 실행 취소 하나다.
  - Actor는 `EntityRef`로 기억한다. "막힘"이 풀려 레벨을 다시 열어도 같은 Actor를 찾는다. Actor가 그사이 지워졌거나, 지정이 거부되거나, 컴파일된 필드가 편집할 수 있는 참조가 아니거나, 값을 읽지 못하면 까닭을 보인 뒤 끝낸다. 이 알림은 8초 보이고 로그에도 남는다. 외부 편집기를 보는 동안 끝나기 쉽기 때문이다. 필드에 이미 다른 값이 있거나 레벨 스크립트의 클래스가 바뀌었으면 사용자가 고른 것이므로 조용히 끝낸다.
- **지우기 경고(LS4d6)**: 레벨 스크립트가 가리키는 Actor를 지우려 하면 먼저 묻는다(UE `SDeleteReferencedActorDialog`의 "Delete Referenced Actor"). 레벨 viewport, Modes 패널, Outliner의 Delete가 모두 `LevelDeletion`을 거친다. UE는 Actor마다 묻지만 여기서는 한 번만 묻는다. 여럿을 지울 때 같은 창이 되풀이되지 않는다. 묻는 동안 Tryout이 끝나는 등 Outliner나 뷰포트가 보이는 World가 바뀌면 그 창을 닫고 지우지 않는다.
  - 찾는 곳(`FindLevelScriptUses`): 편집 중인 레벨의 레벨 스크립트와 그 아래 객체(Component 등)의 저장되는 값이다. 객체 참조(강한·weak)와 `SoftEntityId`를 배열, Map, struct 안까지 본다. Actor의 Component를 가리켜도 그 Actor의 참조로 센다. 원문의 코드가 이름으로 찾는 Actor는 알 수 없다.
  - 창은 참조마다 한 줄 "Gate (Gate)"(Actor 이름과 필드 이름)를 보인다. 같은 필드의 여러 원소는 한 줄이고, 10줄이 넘으면 나머지는 수만 적는다. 단추는 Delete와 Cancel이다.
  - 가리키지 않는 Actor와 Component를 지울 때는 묻지 않는다. 창을 띄우지 못하면 지우지 않고 Warning을 남긴다. 묻는 사이 문서나 선택이 바뀌어도 지우지 않는다.
  - 읽지 못한 값이 있으면 가리키는 자리를 찾지 못했어도 묻고, 창에 그 사실을 적는다. 값 하나가 망가졌다고 레벨의 모든 Actor를 지우지 못하게 하지 않는다. 까닭은 Warning으로 남긴다.
  - `SoftEntityId`는 Actor만 본다. 가리키던 Component가 없어졌어도 레벨을 저장할 때는 Actor를 견주므로(LS2-D1), 이 값을 두고 Actor를 지우면 저장이 막힌다. 저장되지 않는 객체(Transient 클래스, Runtime 출처, 파괴 대기)와 그 아래는 보지 않는다.
  - 객체 참조는 Actor를 지우면 빈 값으로 읽히고, 되돌리면 다시 이어진다. 약한 참조(Sparks 필드가 모두 이것이다)는 필드에 옛 handle이 남지만 Inspector는 "None"을 보이고(RocksStrata 29장 ST6b3d 세부 4), "Add Reference to Level Script"도 빈 필드로 본다. `SoftEntityId`는 값이 남아 레벨의 저장을 막으므로(LS2-D1) 지우기와 같은 실행 취소로 비운다. 비우기는 사용자가 필드를 고치는 것이 아니므로 화면에 내놓지 않은 필드, `EnableIf`로 꺼진 필드, `InstancedStruct`에 담긴 값도 비운다(`ClearEntityReference`, RocksStrata 18.6절). setter가 없는 ReadOnly 필드만 비우지 못한다. 그때는 Warning을 남기고 지운 것은 그대로 두며, 레벨을 저장할 때 그 필드를 다시 알린다.
  - prefab 배치를 지우면 펼친 Actor도 사라지지만, 펼친 Actor를 가리키는 참조는 묻지 않는다. 배치 자체를 가리키는 참조만 본다.
- **창 검사(LS4e)**: 셸 self-test가 만든 프로젝트에는 Sparks 프로그램이 없다. 그래서 `--self-test-scripts=<.rocksproject 경로>`로 이미 컴파일한 Sparks 프로젝트를 함께 싣는다.
  - 그 프로젝트의 Editor 타깃 출력(`Sparks/Program.sparkprogram.json`)을 편집 World와 Tryout이 읽는다. 그 프로젝트의 파일은 바꾸지 않는다. 콘텐츠를 바꾸는 검사는 그대로 self-test 프로젝트에서 돈다.
  - 프로젝트 인자나 `--home-test`와 함께 주거나 `--self-test` 없이 주면 `InvalidArguments`로 끝낸다. 인자를 주지 않으면 이 검사를 하지 않는다. 주었는데 Actor를 받는 필드를 가진 Sparks 레벨 스크립트 클래스가 없으면 실패다.
  - 보는 것: 고른 Actor를 넣는 두 항목이 켜짐, 이벤트 하위 메뉴가 열림, 가리키는 Actor를 지울 때 묻는 창, Cancel 뒤 그대로임, Delete 뒤 Actor와 참조가 함께 없어짐, 한 번의 undo로 둘 다 돌아옴.
  - 캡처는 `OutlinerSparksLevelScriptMenu.ppm`과 `OutlinerDeleteReferencedActor.ppm`이다.
  - self-test에서는 저장 컴파일이 꺼져 있어 이벤트 목록 자리에 까닭이 보인다. 이벤트 목록과 편집기로 보내기는 설치 SDK의 Strata에서 직접 본다.

### 11.11 시험(LS1)

`World/Tests/LevelScriptTests.cpp`(`LevelScript_` 접두). 8절 목록 가운데 World 몫과 이 장의 규칙이다.

- 타입: `IsLevelScript`(LevelScript·C++ 파생 참, Actor 거짓), label 잠금, root 없음.
- `SetLevelScript`: 게임 World `Unsupported`, 없는·파괴 대기 Level, 추상·비파생·미등록 클래스(아무것도 바뀌지 않음), 새로 만들기(배열 끝·간선·`GetLevelScript`), 바꾸기(옛 것 파괴 대기·회수 — 간선이 붙잡지 않음), 비우기(null), PrimitiveComponent 선언 subobject 클래스 거부.
- 거부: `SpawnActor`·`SpawnActorDeferred`, `AdoptActors`, `DestroyActor`(두 overload·스크립트 진입 안), 수명 만료, `AddComponent` PrimitiveComponent(Scene Component는 허용), 경고는 instance마다 한 번.
- 편입: 순서(WorldSettings → 배치 Actor → LevelScript, `deferLevelScript`면 `FinishLevelScript`까지 Constructed), LevelScript `OnEnable`이 같은 Level 배치 Actor를 활성으로 봄(저장 때 꺼진 Actor는 Awake만), Start 순서, 중복·소속 밖·`levelScript_` null인데 하나·Collider 거부(아무것도 바뀌지 않음), OnAwake 실패면 간선 끊김·나머지 편입 유지.
- 언로드·종료: `DestroyLevel`·`EndPlay`·`Shutdown`에서 LevelScript Disable·Destroy가 먼저, `DestroyLevel` 뒤 회수(간선 없음), 우회 파괴 복구 Error·간선 끊김.
- 재생성: LevelScript 자리 채우기(간선 이음), 자리·클래스 어긋남 거부.
- LevelAssets: `AdoptPreparedLevel`이 배치 펼치기·참조 되살리기 뒤 LevelScript를 깨움(펼친 Actor가 먼저 활성).

구현한 시험(개정 3): `LevelScript_TypeAndEditLock`, `LevelScript_SetLevelScript`, `LevelScript_SetLevelScriptGuards`, `LevelScript_EditRejects`, `LevelScript_LifeSpanDoesNotDestroy`, `LevelScript_AdoptActorsRejects`, `LevelScript_AdoptionOrder`, `LevelScript_AdoptionDisabledActorAwakeOnly`, `LevelScript_AdoptionRejects`, `LevelScript_AwakeFailureCutsEdge`, `LevelScript_DeferredWindowProtected`, `LevelScript_UnloadAndTeardownOrder`, `LevelScript_ShutdownOrder`, `LevelScript_BypassedDestroyCutsEdge`, `LevelScript_RegenerationSlot`(World), `LevelPackage_LevelScriptWakesAfterPlacements`(LevelAssets — 배치 hook 때 LevelScript가 Constructed). 8절 목록의 이름은 설계 때 이름이며, LS1 몫은 위 시험이 맡는다.

### 11.12 고칠 문서

- 이 문서 3장(4.1·4.4·4.6절 — 위 11.1·11.4절의 정정), 5장 6절 상태 테이블.
- 엔진 런타임 29.2절 6(LevelScript 마지막 — 지금 "필드가 생길 때"), 07장 `DestroyLevel`, 17장 종료 순서(LevelScript 먼저 — 지금 "구현 때"), World.cpp `EndPlay` 주석.
- LevelPackage 06-World 6.4절 테이블·LD6 `SoftEntityId` 문단(LS2), 03 3.7절 넘겨받은 시험 상태(LS2).
- Prefab 08-Pf2 "LevelScript 파생 거부는 LS에서"(LS2).
- ScriptRuntime 15-EI3f 테이블 "LevelScript 막힘"(LS1 push 뒤 Sparks에 알림 — EI3f 통로에 Level 순서를 더하는 일은 LS3).
