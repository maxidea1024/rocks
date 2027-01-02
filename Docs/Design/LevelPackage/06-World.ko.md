# 레벨 패키지 — 6. World 몫

[목차](README.ko.md)

World 세션(rocks-e8)이 정한다. 에셋 몫(1–5장)이 이 장에 기대는 항목마다 결정과 API를 둔다. 결정 ID는 LP-W1–LP-W14이고 모두 권장안이다(6.12절). 설계 교차 검증 1회 반영(6.14절).

| 항목 | 절 | 단계 |
|---|---|---|
| Actor·Level의 Outer와 이름, 표시 이름 `label` | 6.1 | LP2w |
| 본문 노드 집합·순서, Level 소속, 쿠킹 제외(Strip), EditorOnly 판정 | 6.2 | LP2w |
| 저장 안전 지점 | 6.3 | LP3w |
| 레벨 저장 검증 함수와 레벨 진단 | 6.4 | LP3w |
| 부착 관계 | 6.5 | 이미 있음 |
| 편입 계약(옵션·레벨 AssetId·편집 World 모드·레벨 Transform) | 6.6 | LP3w |
| 생성 허가·Actor 묶음 편입과 내부 경로 | 6.7 | LP1w·PF3·WE1b |
| `LevelAsset` lease의 자리 | 6.8 | LP3w |
| 편입한 Level의 GC 클러스터 | 6.9 | LP3w |
| 복제 도메인·Entity 다시 매기기 함수 | 6.10 | LP2w·LP7w |
| 프리팹 배치 참조 행, Sparks 클래스 Actor, 편집 dirty | 6.11 | PF5·LP8·ST9a |

## 6.1 Outer·이름·`label`

- **Actor는 Outer·객체 이름이 없다**(LP-W1 — Prefab D14 (가) 유지). Level도 Outer·객체 이름이 없다. Level의 영속 식별은 레벨 패키지 AssetId다(WE-D12). Component의 Outer는 소유 Actor이고, 이름은 `AddComponent`면 `<타입 도구 이름>_<n>`, 선언 subobject면 필드 도구 이름이다(지금 그대로 — Prefab 10.7절, `Actor.h:108-110`).
  - 본문 NodeTable은 이대로 맞는다: 노드 1(Level)의 Outer가 없으므로 기준 Outer는 "Outer 없음"이고, Actor 노드도 Outer가 없어 혼합이 아니다. Component 노드의 Outer는 앞선 Actor 노드다(graph Include가 Outer 조상을 먼저 더한다 — 6.2절). `ObjectGraph.h:165-168`의 NodeTable 규칙을 그대로 지킨다.
  - WorldEditing 4장의 옛 요구 "Level 아래 Outer와 `<타입>_<n>` 이름"은 export 수집(막힌 이유 (b))을 위한 것이었다. LP-D1로 Level 객체가 export가 아니게 되어 필요가 없어졌다. 이름을 두면 1M Actor에 이름 색인 비용이 들고, 레벨 사이 이동·붙여넣기마다 다시 이름을 지어야 한다.
  - Actor의 영속 식별은 `entityGuid`(WE-D1), Actor 아래 객체는 (Entity ID, 객체 경로)다(WE-D6). 경로의 첫 조각은 Component 이름이라 Actor 이름이 필요 없다.
  - Actor를 다른 Level로 옮기는 일은 같은 `entityGuid`로 대상 Level에 다시 만드는 구조 명령이다(Strata ST4c — Outer를 바꾸지 않는다).
- **`label`**(LP-W2): Actor의 표시 이름 필드 `String label`. UE `ActorLabel`(`GameFramework/Actor.h:1234` — `WITH_EDITORONLY_DATA`)처럼 **EditorOnly 필드**다(`#if ROCKS_WITH_EDITOR_DATA` 바로 안, `ids add --field`). 쿠킹 본문에는 없다.
  - `ROCKS_PROPERTY(EditorOnly, Name = "label")` — 부수 효과가 없어 편집 경로가 바로 쓴다(EditorOnly 필드는 Notify를 달 수 없다 — RMC2901. 편집기는 Transaction 통지로 다시 그린다). 실행 중 API는 `Actor::SetLabel`(상한·파괴 요청 검사). 편집 경로·로드는 상한을 걸지 않으므로 6.4절 저장 검증이 길이(`MaxLabelBytes`)를 본다(LP3w). 정체성이 아니고 유일하지 않아도 된다. 길이 상한은 이름 있는 상수 `Actor::MaxLabelBytes`(256).
  - 비어 있으면 Outliner는 타입 도구 이름을 보인다. 편집기에서 Actor를 만들 때 Level 안에서 겹치지 않는 label(`<타입 도구 이름>`, `<타입 도구 이름>2` … — UE `FActorLabelUtilities::SetActorLabelUnique`)을 주는 일은 Strata 생성 명령 몫이다(ST9a). World Spawn은 label을 비워 둔다.
  - 진단 로그는 label이 있으면 label, 없으면 `<타입>#<Entity ID 앞 8자리>`로 Actor를 적는다.
- Level의 `name` 필드(진단용, WE3b setter)는 그대로 본문에 저장된다. 레벨 패키지의 에셋 이름과 같을 필요는 없다.

## 6.2 본문 노드·Level 소속·쿠킹 제외

- **노드 집합과 순서**(LP-W3): 본문 노드는 graph Include 발견이 정한다 — `EncodeLevelBody`가 노드 1 = Level 하나를 `GraphExternalPolicy::Include`(NodeTable 있음)로 인코딩한다. 발견은 너비 우선·필드 metadata 순(배열은 원소 순, Map은 삽입 순 `OrderedMap`)이고, 더할 대상의 Outer 조상을 먼저 더한다(`ObjectGraph.h:94-99`). 인코딩하지 않는 필드(Transient — `spawnedActors` 등 프리팹이 펼친 Actor, Prefab D15. Cooked면 EditorOnly 필드)는 따라가지 않는다. 순서는 객체 값에서만 나오므로 같은 값이면 같은 byte이고, 다른 프로세스·다른 타입 등록 순서에서도 같다.
  - World가 순회기를 따로 두지 않는다(발견 규칙이 두 벌이면 순서가 갈라진다). World는 소속 판정·검증(6.4절)·Strip을 준다. 3.1절 `EncodeLevelBody`의 `nodes` 인자는 `ObjectHandle level`로 바뀐다.
  - 본문 한도는 `LevelGraphLimits`(2.6절)를 graph 옵션으로 넘긴다(LevelAssets 몫 — World는 한도를 모른다).
  - Outer로만 소유되고 강한 참조로 닿지 않는 객체는 저장되지 않는다. 그런 객체를 가리키는 weak는 graph 규칙대로 진단과 함께 null이 된다.
- **소유 배열 순서**: 소유 배열(`actors`·`components`)의 원소 순서는 값이다. 지금 Level은 Actor를 끝 원소와 바꿔 떼므로(`Level.h:44-46`, `WorldLevels.cpp:184-200`) 삭제 → undo → 저장만으로 byte가 바뀐다. UE는 자리를 null로 두고(`World.cpp:2892`) 순서를 지켜 null을 지운다(`Level.cpp:1476`). 그래서 **편집 World**(`WorldKind::Editor`)는 순서를 지켜 뗀다 — 1차는 정리 때 원소마다 순서 보존 제거(`RemoveReferenceAt`)와 뒤 Actor 위치 고치기(O(n))다. 큰 레벨의 대량 삭제가 느리면 재서 일괄 압축으로 바꾼다(Registry에 일괄 제거 API가 없다). 게임 World는 지금처럼 바꿔 뗀다(1M Actor에서 순서 보존 비용). 삭제 undo(ST4c)는 기록한 위치에 되돌린다. 열기 → 저장은 배열 순서를 그대로 돌려주므로 편집 없이 다시 저장하면 byte가 같다. 2.3절의 "편집 순서와 무관한" 문장은 이 규칙으로 바꾼다.
- **Level 소속**(LP-W4 — 시험용 EditorOnly fixture는 `WorldTestFixtures/EditorOnlyFixture.h`): 객체가 Level L의 소속이라는 것은 (a) L 자신, (b) L의 `actors`·`spawnedActors`(PF3 뒤)에 있는 Actor, (c) Outer 사슬이 (b)의 Actor나 L에 닿는 객체 중 하나라는 뜻이다. Actor·Level은 Outer가 없으므로(LP-W1) 판정은 outermost 하나로 한다. 어느 Level 목록에도 없는 Actor(고아 — Strip이 뺀 Actor 등)도 `OtherLevel`이다(본문에 둘 수 없다). 판정 함수:

```cpp
// World/LevelMembership.h
enum class LevelMembership : uint8 { Member, ExpandedPrefab, OtherLevel, OutsideWorld };

// 한 Level의 소속 판정이다(World 장부가 아니라 객체 그래프만 본다 — 편입하지 않은 Level에서도
// 돈다). Build가 Level의 Actor 목록을 색인하고(참조마다 목록을 훑지 않게), Classify가 Outer 사슬을
// 올라가며 판정한다. ExpandedPrefab은 spawnedActors 쪽 소속(본문에 저장되지 않음 — Prefab D22
// 경로, PF3 전에는 나오지 않는다).
class LevelMembershipMap {
    Result<void> Build(ObjectRegistry&, const ObjectAccessContext&, ObjectHandle level) noexcept;
    Result<LevelMembership> Classify(ObjectRegistry&, const ObjectAccessContext&,
                                     ObjectHandle object) const noexcept;
};
```

- **EditorOnly 판정 하나**(LP-W5): EditorOnly는 클래스 플래그(`ROCKS_CLASS(EditorOnly)` — `TypeFlags::EditorOnly`, 상속)로만 정한다(1.4절 — 클래스 단위). 지금 World의 인스턴스 virtual `Component::IsEditorOnly()`(`Component.h:199-203`, 쓰는 곳 `WorldComponents.cpp:722-733`)는 없애고 클래스 플래그 판정으로 바꾼다(하위호환 없이 — LP2w). 판정이 둘이면 virtual만 참인 Component가 쿠킹 본문에 남아 게임 World 편입이 통째로 `Unsupported`가 된다(`WorldLevelAdoption.cpp:417-422`).
- **Cooked 제외 — Strip**(LP-W6): EditorOnly 클래스 객체를 빼고 소유 배열을 압축하는 일은 값을 바꿔야 하므로 인코딩 전처리가 한다.

```cpp
// World/LevelStrip.h
struct LevelStripResult {
    uint32 removedActors = 0;        // 뺀 EditorOnly Actor 수
    uint32 removedComponents = 0;    // 뺀 EditorOnly Component 수(뺀 Actor의 것 제외)
};

// 편입하지 않은 level에서 EditorOnly 클래스 객체를 뺀다. 편입한 Level(World 장부에 있음 —
// Level::IsAdopted)이면 InvalidArgument. 배열을 고치기 전에 ValidateLevelForSave(Cook)를 돌려
// 위반을 found에 담고 InvalidArgument다(쿠커는 따로 검증하지 않고 found를 진단으로 낸다 — 검증 한 번).
Result<LevelStripResult> StripEditorOnlyLevelObjects(ObjectRegistry&, const ObjectAccessContext&,
                                                     ObjectHandle level,
                                                     Array<LevelDiagnostic>& found) noexcept;
```

  1. `actors`에서 EditorOnly 클래스 Actor 원소를 뺀다(순서 유지, null을 남기지 않는다). 남은 Actor마다 `components`에서 EditorOnly 클래스 Component를 같은 방식으로 뺀다. 뺀 객체는 어디에서도 강한 참조로 닿지 않으므로 Include 발견이 찾지 않는다(파괴 요청은 하지 않는다 — 임시 Registry를 통째로 버린다).
  2. 그 객체를 가리키던 weak는 인코딩 때 graph 규칙대로 null이 된다(집합 밖). 수는 인코딩 진단으로 세어 쿠커가 레벨마다 한 줄(Display)로 남긴다(4.1절).
  3. 소유 배열 밖 강한 참조·EditorOnly 부모에 붙은 비EditorOnly Component·EditorOnly root는 6.4절 검증(Cook)이 막는다. LP3w부터 Strip은 첫 단계에서 그 검증을 돌려 위반을 `found`로 돌려준다. 쿠커가 Strip 전에 따로 검증하면 1M Actor에서 쿠킹 검증이 두 번 돌아 쿠킹이 약 2.5배가 되었다(LevelBench — 02장 2.6절) — 쿠커는 Strip의 결과만 쓴다(LP2w의 Strip은 EditorOnly root만 스스로 거부하고 — 배열을 바꾸기 전에 판정한다 — 소유 배열 밖 강한 참조는 막지 않는다).
  - 쿠커·복제 hook처럼 버릴 임시 Registry에서만 부른다. Tryout 복제(ST10)도 편입 전 사본에 쓴다(Tryout World는 EditorOnly Component를 거부한다 — `WorldComponents.cpp:731`).
  - 4.1절 결정성 시험의 "편집기에서 Cooked 구성으로 직접 인코딩한 본문과 쿠커 결과가 같다"는 "편집 World 저장 본문을 임시 Registry로 읽어 Strip → Cooked 인코딩한 결과와 쿠커 결과가 같다"로 바꾼다 — Cooked 본문은 늘 임시 Registry에서 만든다.

## 6.3 저장 안전 지점

```cpp
// 저장 전에 미룬 일을 끝낸다: 미룬 편집 효과(FlushDeferredEditEffects) → World API 밖 파괴 복구
// (RepairBypassedObjects — Tick GC 단계와 같다) → 시스템 상태 다시 만들기(FlushSystemStateUpdates) → 대기 중인 파괴(FlushDestroys) → 빈 파괴 대기
// Level 회수를, 대기열이 모두 빌 때까지 되풀이한다(파괴 hook이 편집 효과를 다시 쌓을 수 있다). MaxSettlePasses(8)번 안에 비지 않으면 Error 로그 뒤 Busy.
// Tick·hook 안이면 Busy, 종료 이후 ShuttingDown.
Result<void> World::Settle() noexcept;

// Tick·hook 밖이고, 미룬 편집 효과·파괴 대기 Actor·Component·파괴 대기 Level이 하나도 없는지다.
bool World::IsSettled() const noexcept;
```

- `Settle`는 Tick의 정리 단계와 같은 함수를 부른다(따로 만들지 않는다). 시스템 상태를 파괴보다 먼저 다시 만드는 것도 Tick과 같다. 게임 중 막고 기다리기가 `Settle`을 부를 때, 내려간 셀을 대신해 보이기로 한 것이 늦으면 둘 다 없는 장면이 나간다(Hlod 6.4.4절). 파괴 hook은 그 World 종류의 규칙대로 돈다(편집 World 모드 — 6.6절).
- 저장(3.2절 1단계)은 `IsSettled`가 거짓이면 `Busy`이고, 편집기(Strata)가 `Settle` 뒤 다시 부른다. 저장이 World에서 바꾸는 것은 배치 기록(Prefab 14.7절)과 아래의 저장 알림이 채우는 값뿐이다.
- **저장 알림**(개정 14 — UE `PreSave`): 다른 객체에서 계산해 저장하는 값을 Component가 채우는 자리다. 에디터 데이터가 있는 빌드에만 있다.
  - `World::NotifyLevelSaving(level)`이 그 Level의 Component마다 `Component::OnLevelSaving()`을 부른다. 펼친 prefab의 것도 부른다. 순서는 정하지 않는다.
  - `SaveLevel`·`SaveLevelCopy`·`SyncLevelsForTryout`·`EncodeLevelForTryout`이 배치 기록을 다시 만들기 앞에 부른다.
  - 알림을 받은 쪽은 자기 필드만 고친다. Actor나 Component를 만들거나 없앴으면(파괴 대기도) `Busy`다. 만든 것은 되돌리지 않는다. 부착 변경은 찾지 않는다.
  - `OnLevelSaving`의 오류는 저장의 실패다. 앞서 바뀐 필드는 되돌리지 않는다.
  - 쓰는 곳: `SmartObjectCollectionComponent`([SmartObject 7.4절](../SmartObject/07-EqsScriptCollection.ko.md)).

## 6.4 레벨 저장 검증

```cpp
// World/LevelSaveChecks.h
enum class LevelCheckPoint : uint8 { EditorSave, Cook, CookedLoad };

enum class LevelDiagnosticCode : uint16 {
    CrossLevelReference,          // LD6 — 다른 Level·World 밖 객체를 Object 참조(강한·weak)
    DuplicateLevelScript,         // LD5 — LevelScript 둘 이상
    LevelScriptNotInLevel,        // LD5 — levelScript가 이 Level의 Actor가 아님
    EditorOnlyAttachment,         // 비EditorOnly Component가 EditorOnly 부모에 붙음
    EditorOnlyRoot,               // EditorOnly Component가 비EditorOnly Actor의 root
    EditorOnlyStrongReference,    // 소유 배열 밖 강한 참조가 EditorOnly 클래스 객체를 가리킴
    ExpandedPrefabReference,      // 펼친 프리팹 노드를 행으로 담을 수 없는 자리의 weak
    MissingWorldSettings,         // WorldSettings 없음(WorldSettings 4.2절 — object는 Level)
    DuplicateWorldSettings,       // 둘째 이후 WorldSettings마다(object는 그 Actor)
    WorldSettingsNotFirst,        // 첫 WorldSettings가 actors 0번이 아님(object는 그 Actor)
    LevelScriptCollider,          // LD18 — 레벨 스크립트의 PrimitiveComponent(object는 레벨 스크립트)
};

struct LevelDiagnostic {
    LevelDiagnosticCode code;
    ObjectHandle object;     // 위반한 객체(필드 주인)
    ObjectHandle target;     // 대상(없으면 null)
    String fieldPath;        // 필드 경로(2.4·3.2절 진단과 같은 꼴)
};

// level을 point 구성으로 검사해 모든 위반을 out에 담는다. 위반이 있으면 InvalidArgument.
Result<void> ValidateLevelForSave(ObjectRegistry&, TypeRegistry&, const ObjectAccessContext&,
                                  ObjectHandle level, LevelCheckPoint,
                                  Array<LevelDiagnostic>& out) noexcept;
```

- 규칙과 지점(LP-W7):

| 규칙 | EditorSave | Cook | CookedLoad |
|---|---|---|---|
| LD5 LevelScript 0·1개, 이 Level 소속 | ○ | ○ | ○(`CorruptData` — 출시 빌드도 끄지 않는다. 로더 진단 자리가 생기면 `CorruptPackage`) |
| LD6 Object 참조가 소속 밖(`OtherLevel`·`OutsideWorld`) | ○ | ○ | — |
| LD6 LevelScript의 다른 Level `SoftEntityId` | ○ | ○ | — |
| LD18 LevelScript의 PrimitiveComponent | ○ | ○ | ○(`CorruptData`) |
| EditorOnly 부착·root·강한 참조 | ○ | ○ | — |
| WorldSettings 정확히 하나·`actors` 0번(WorldSettings 4.2절) | ○ | ○ | ○(`CorruptData` — 쿠커가 막았으므로 손상) |

- 참조를 보는 길은 graph 인코더의 외부 참조 hook이다(LP3w): 소속 객체(Level·`actors`·그 Outer 아래 — Cook이면 EditorOnly 클래스 부분 트리를 뺀 집합)를 노드로 `SaveObjectGraphSet(externals = Admit)`을 돌려 집합 밖 참조마다 `AdmitExternalReference`(대상·참조한 노드·필드 경로·weak·유효 플래그)로 판정한다. 인코더와 같은 필드 규칙(Transient·구성별 EditorOnly 필드 제외)으로 훑으므로 Include 발견과 어긋나지 않는다. 그래서 World는 ObjectSerialization에 비공개로 의존한다(byte는 버린다). 편집기 저장의 쿠킹 구성 훑기는 EditorOnly 소속 객체가 없으면 건너뛴다(EditorOnly 규칙의 대상이 없다). 큰 레벨 비용은 graph 참조만 저장 모드(`ObjectGraphSaveOptions::referencesOnly` — 02장 2.6절 LP3f: 참조를 담을 수 없는 필드는 encode하지 않고 출력 byte를 만들지 않는다)로 줄인다(LevelBench 1M 측정 — 02장 2.6절). ObjectRuntime 공용 방문기는 두지 않는다(검증은 참조의 집합만 보면 된다).
- **펼친 프리팹 노드**: weak가 `ExpandedPrefab` 소속 객체를 가리키면 행으로 담을 수 있는 자리(필드·배열 원소 경로 — ReadOnly 자리 포함, 되살리기는 로드 복원 쓰기)에서는 위반이 아니다 — 인코딩이 Record를 null로 쓰고 펼친 노드 참조 행을 만든다(Prefab D22·LD17 — Prefab 14.8절, 6.11절). 담을 수 없는 자리(Map·Set 항목 안, SceneComponent `attachParent` — 부착 구조는 편입이 만든다)는 `ExpandedPrefabReference`다. 행은 편집기 저장 검증이 같은 훑기에서 함께 만든다. 강한 참조는 위반(`CrossLevelReference`)이다. 행 무결성 진단(`PlacementReferenceRowInvalid`)은 두지 않는다 — 행은 저장 때마다 다시 만들고, 로드 때 풀리지 않는 행은 고아(`PrefabPlacementReferenceOrphaned`)다.
- **EditorOnly 강한 참조 예외**: 유효 EditorOnly 필드(`#if ROCKS_WITH_EDITOR_DATA` 필드 — Cooked에서 쓰이지 않는다)가 EditorOnly 객체를 가리키는 일은 정상이라 검사에서 뺀다. 선언 subobject는 대상이 EditorOnly 클래스면 MetaCompiler가 필드와 상관없이 이미 거부한다(RMC3002 — `SchemaValidator.cs:1805`). 그래서 UE 스프라이트 Component처럼 EditorOnly 필드에 EditorOnly 선언 subobject를 두는 일은 지금 없다 — 허용하려면 subobject 테이블 생성·instancing·쿠킹을 편집 데이터 조건부로 바꿔야 해서 Prefab 후속 항목으로 따로 정한다.
- **LD6과 `SoftEntityId`**: 일반 객체의 다른 Level `SoftEntityId`는 허용한다(WE-D19 — `entityLevels`). LevelScript는 LD6 (가)가 다른 Level 참조를 `SoftEntityId`로도 거부한다(LevelScript/README.ko.md 431-436행 — 레벨 사이 연락은 World 이벤트). 이 검사는 LevelScript LS2에서 넣었다(LevelScript 11.8절 — 레벨 스크립트와 그 Component의 값이 이 Level Actor의 entity가 아니면 `CrossLevelReference`, 지운 같은 Level Actor 값도 위반 — LS2-D1). WorldEditing 7장이 약속한 LD6 개정은 "WP 셀 참조만 `SoftEntityId`로 허용, 다른 Level은 그대로 거부"로 LevelScript 담당에게 넘긴다.
- **WorldSettings**(Docs/Design/WorldSettings 4.2절 — 정본): `actors`의 WorldSettings 형(파생 포함) Actor가 없으면 `MissingWorldSettings`(object = Level, fieldPath `actors`), 둘째 이후마다 `DuplicateWorldSettings`(object = 그 Actor, fieldPath `actors[i]`), 첫 것이 0번이 아니면 `WorldSettingsNotFirst`(같은 꼴)다. 형 판정은 Registry의 타입 lease `IsA`다. 편집기 저장·쿠킹은 `InvalidArgument`, Tryout 복제(EditorSave 지점)도 같다. 편집 열기 수리(`World::RepairLevelWorldSettings`)와 편집 World `CreateLevel`·`NewLevelAsset`이 늘 맞는 상태를 만들므로 이 위반은 수리를 거치지 않은 길의 버그를 잡는다.
- 규칙의 정본은 각 문서다(LevelScript LD5·LD6·LD17, Prefab D22). 이 함수는 부르는 자리 하나다. LP3w는 LD6 Object 참조와 EditorOnly 규칙을, LevelScript LS2는 LD5·LD18·레벨 스크립트 `SoftEntityId` 규칙(`CheckLevelScriptRules` — LevelScript 11.8절)을 넣었다.
- World는 AssetRuntime에 의존하지 않으므로 진단은 World enum이다. `LevelAssets`가 `AssetDiagnosticCode`의 같은 이름 값(AS 4.6절에 등록)으로 옮겨 sink에 낸다. CookedLoad 위반은 지금 `CorruptData`와 Error 로그다(로더 callback은 오류 코드만 준다 — 로더 진단 자리가 생기면 `CorruptPackage`로 바꾼다, 05장 LP 진행). `PrefabPlacementReferenceOrphaned`는 Prefab D22의 뜻(로드 때 대상 노드 없음 — Prefab 04 28·158행) 그대로 두고 이 함수는 쓰지 않는다.

## 6.5 부착 관계

`SceneComponent.attachParent`(`WeakObjectRef` — 같은 본문 안 대상만 보존)를 저장하고, 편입이 부착 실행 상태를 다시 만든다(엔진 런타임 29장 — 이미 있다). 부착은 구조 명령이다(WE-D9). EditorOnly 부모 규칙은 6.4절.

## 6.6 편입 계약

```cpp
struct LevelAdoptOptions {
    Guid levelInstanceGuid{};                 // 비면 단독 편입(WE-D15)
    AssetId levelAsset{};                     // 레벨 패키지의 AssetId(비면 패키지 없는 Level — 시험·도구)
    bool clustered = false;                   // 본문 생성 때 Level을 클러스터 루트로 했는지(6.9절)
    UniquePtr<LevelKeepAlive> keepAlive{};    // 성공하면 Level 레코드로 옮긴다(6.8절)
    AssetId lightingData{};                   // 레벨 조명 자료 AssetId(비면 없음 — Ignis 14.6.6절)
    // 레벨 패키지에 실린 구운 조명(비면 없음 — Ignis 14.17.6절). lightingData나 levelInstanceGuid와
    // 함께 주면 InvalidArgument다.
    SharedPtr<const LevelLightingPayload> lightingPayload{};
};

// 실패하면 options.keepAlive는 그대로다(호출자 소유).
Result<LevelAdoption> World::AdoptLevel(RootRef<Object>&& loaded, LevelAdoptOptions&& options) noexcept;

// level을 편입할 때 받은 레벨 패키지 AssetId다(CreateLevel·패키지 없는 편입은 빈 값).
// 이 World의 Level이 아니면 StaleHandle.
Result<AssetId> World::GetLevelAsset(ObjectHandle level) const noexcept;

// level을 편입할 때 받은 레벨 조명 자료 AssetId다(Ignis 14.6.6절 — 오류는 GetLevelAsset과 같다).
Result<AssetId> World::GetLevelLightingData(ObjectHandle level) const noexcept;

// level을 편입할 때 받은 조명 payload다(없으면 빈 포인터. 오류는 GetLevelAsset과 같다). World는
// 내용을 모른다. payload가 있는 Level의 SetLevelLightingData는 InvalidArgument다.
Result<SharedPtr<const LevelLightingPayload>> World::GetLevelLightingPayload(
    ObjectHandle level) const noexcept;

// level이 파괴 요청을 받았는지다(DestroyLevel 뒤 실제 파괴 전 — Removing이 이미 지났다. Ignis
// 14.6.8절 — 편입 뒤 이미 있는 Level을 훑는 쪽이 건너뛴다). 오류는 GetLevelAsset과 같다.
Result<bool> World::IsLevelPendingDestroy(ObjectHandle level) const noexcept;
```

- **레벨 조명 자료·레벨 listener**(개정 11, Ignis 14.6.6절 IG1b): World는 `StaticLighting`을 모르고 형식 없는 id만 Level 레코드에 둔다(navigation 데이터와 같은 자리). `World::AddLevelListener`·`RemoveLevelListener`(`LevelListener` — `LevelChange::Adopted`·`Removing`)는 편입 확정 뒤·Actor 시작 앞과 첫 파괴 요청·Actor 파괴를 넣기 전(내비게이션 `OnLevelAdopting`·`OnLevelRemoving`과 같은 자리)에 hook 범위로 부른다. CreateLevel·persistent Level·EndPlay·Shutdown 정리는 알리지 않는다. `Removing`은 `Adopted`를 받은 Level에만 간다(개정 12). 조명을 다시 구우면 `World::SetLevelLightingData`가 id를 바꾸고 `LevelChange::LightingDataChanged`를 알린다(Ignis 14.16.3절). 알림 안의 `AdoptLevel`·`DestroyLevel`·`Shutdown`은 Busy다. 주 Level은 두 알림 안에서 `MainLevel()`이다(주 편입은 `Adopted` 앞에서 정하고 파괴는 `Removing` 뒤에 지운다 — WorldSettings `FinishSpawning`·유효 바뀜 알림 순서는 그대로). 오류 규칙은 `AddWorldSettingsListener`와 같다.

- `AdoptLevel(root, Guid)` 오버로드는 없앤다(하위호환을 두지 않는다 — 호출자를 옵션 struct로 바꾼다).
- **레벨 AssetId**(LP-W8): Level 레코드가 기억한다(Level 필드가 아니다 — 저장되는 값이 아니고, 같은 본문이 여러 인스턴스로 편입될 때도 패키지는 하나다). 4.4절 `entityLevels` 채우기는 `GetActorLevel` → `GetLevelAsset`이다. 빈 값(CreateLevel로 만든 Level의 Actor)은 4.4절의 "대상 레벨 모름" 경고로 간다. 같은 AssetId를 인스턴스 Guid 없이 두 번 편입하면 Entity ID 중복으로 거부된다(WE-D3 — Actor가 없는 레벨은 겹칠 값이 없어 거부되지 않는다).
- **편집 World 모드**(LP-W9 — Prefab D18 (가) 계약): 편집 World(`WorldKind::Editor`)의 `FinishSpawning`은 등록만 한다 — OnRegister와 시스템 상태(렌더·물리 표현)까지이고 OnAwake·OnEnable·OnStart 같은 게임 hook을 부르지 않는다. `SpawnActor`·`AddComponent`·`AdoptLevel`이 같은 규칙이다(편입에 hook 끄기 칸을 따로 두지 않는다). UE 편집기 World도 BeginPlay를 하지 않는다. LP3w가 넣는다.
- **편집 열기의 손실 금지**: 편집 열기(3.2절)에서 `AdoptLevel` 결과의 `failedActors`나 `droppedEntries`가 0이 아니면 `OpenLevel`은 Warning을 남기고 읽기 전용으로 연다(`MarkReadOnly` — 내용은 보여 주고 저장만 막는다. 이미 편입한 Level을 되돌려 실패시키는 것보다 원인을 보고 고칠 수 있다). 그 상태로 저장하면 레벨 내용이 조용히 바뀌기 때문이다. 게임 로드는 지금처럼 결과로 알린다.
- **레벨 Transform**(LP-W10, 개정 13): `LevelAdoptOptions::levelTransform`(기본 identity)·`LevelLoadOptions::levelTransform`이다. 상세는 [Prefab 16.42.2절 PF9a](../Prefab/34-Pf9LevelInstance.ko.md)다. 편입은 정리 뒤 최종 부모가 없는 Scene Component의 모든 성분과 부모 있는 Component의 absolute 성분을 옮기고(UE `FLevelUtils::ApplyLevelTransform`), Level 레코드가 값을 기억해 `World::GetLevelTransform`으로 돌려준다. 저장(`EncodeLevelBody`)은 역변환해 원래 좌표로 쓴다(UE PreSave·PostSave와 같다). 배치 기록은 레벨 좌표이고 펼칠 때 곱한다. 주 Level은 identity여야 한다.

## 6.7 생성 허가·Actor 묶음 편입

```cpp
// World/WorldCreationPermit.h — 바깥 로더가 이 World registry에 WorldOnly 객체를 만들 때 쥐는
// 허가다(move-only). 허가가 생성 문맥을 만들어 준다(키는 실수를 막는 장치이지 비밀이 아니다 — 아래).
class WorldCreationPermit {
public:
    // 키가 든 생성 문맥을 만든다(Stage·graph 생성이 쓴다).
    Result<UniquePtr<ConstructionContext>> CreateContext(Allocator&) const noexcept;
    // 편의 복원(LoadObjectGraph의 ObjectGraphLoadOptions::worldOnlyCreationKey)에 넣을 키다. 그
    // 호출 안에서만 쓰고 보관하지 않는다.
    const void* CreationKey() const noexcept;
    void Release() noexcept;
};

// SpawnActor와 같은 조건에서 발급한다(CanMutate — hook 안 허용. Created InvalidArgument, 종료
// 이후 ShuttingDown).
Result<WorldCreationPermit> World::BeginExternalCreation() noexcept;
```

- **키**(LP-W11): World 객체 안 private 멤버의 주소다(World마다 다르고, 비교만 한다 — 3.5절). 키는 비밀이 아니다 — `Objects().Policy().worldOnlyCreationKey`·`ConstructionContext::WorldOnlyCreationKey()`로도 읽힌다. 키 정책은 World API 밖의 실수(직접 `NewObject`·그래프 로드)를 막는 장치이고, 허가 없이 키를 얻어 쓰지 않는 것이 계약이다. World 내부 API는 키를 직접 쓴다. 허가는 문맥을 만들어 주고, 편의 복원(`LoadObjectGraph`)처럼 옵션 struct에 키 값을 넣어야 하는 길을 위해 `CreationKey()`도 준다 — 그 호출 안에서만 쓰고 보관하지 않는다(강제할 수단은 없다. 정말로 막으려면 ObjectRuntime이 `Policy()` 공개 값에서 키를 가리고 문맥 접근자를 없애야 한다 — 필요해지면 그때). graph Validate 사전 판정(`ObjectGraphLoadOptions` 칸)은 키 없이 "WorldOnly 노드가 있다"만 보고, 실제 생성은 허가의 문맥에서 한다.
- **남은 허가**: World가 살아 있는 허가 수를 센다. `Shutdown`은 남은 허가가 있으면 상태를 바꾸지 않고 `Busy`다(허가를 쥔 쪽이 편입을 끝낼 수 있게 — TearingDown에 들어가면 `CanMutate`가 거짓이라 편입하지 못한다). 소멸자까지 남으면 남은 허가 수와 함께 Fatal이다. `LevelLoader`는 3.3절 5단계(생성·편입) 안에서만 허가를 쥔다.
- **World 수명과 로더**: `LevelLoader`의 티켓은 여러 프레임에 걸쳐 World를 가리키므로 World 종료를 알아야 한다. 로더를 World Subsystem(`LevelLoaderSubsystem` — World마다 하나)으로 두어 Subsystem 정리에서 남은 티켓을 `ShuttingDown`으로 끝낸다(LP5 — 에셋 몫, World 쪽 추가 API는 없다).
- **허가 아래 만든 객체**: 편입하거나 버린다. 편입하지 않은 객체는 장부 밖 객체라(엔진 런타임 4.6절) World API가 거부하고, 호출자가 `RootRef`를 놓으면 GC가 회수한다. 허가가 끝날 때 따로 훑지 않는다.
- **Actor 묶음 편입**(LP-W12): 기존 Level에 Actor 묶음을 넣는 staged 등록이다(Prefab 3.3절 "World는 키로 보호한 staged 묶음 등록 API만 내준다"의 그 API, 붙여넣기도 같다).

```cpp
struct ActorBatchOptions {
    bool expandedPrefab = false;   // 참이면 spawnedActors(Transient)에, 거짓이면 actors에 넣는다
};

// 허가 문맥으로 만든 Actor 묶음(각 Actor와 그 하위 객체가 commit됨)을 level에 넣는다: 장부·Entity
// 색인·부착 재구성·클러스터 소속(만들 때 JoinLevelCluster로 가입했으면)·FinishSpawning. hook 안
// 허용(SpawnActor와 같다). 오류와 되감기는 AdoptLevel과 같다.
Result<LevelAdoption> World::AdoptActors(ObjectHandle level, Span<RootRef<Actor>> actors,
                                         const ActorBatchOptions&) noexcept;
```

- **경로 목록**:

| 경로 | 길 | 단계 |
|---|---|---|
| `SpawnActor`·`AddComponent`·`CreateLevel`·`RestoreComponent` | World 내부 키 | LP1w |
| 편집기 `OpenLevel`, 런타임 `LevelLoader` | 허가 → `AdoptLevel` | LP3·LP5 |
| 프리팹 spawn(staged graph — Prefab 3.3절, 실행 중 hook 안 포함) | 허가 → `AdoptActors(expandedPrefab)` | PF3 |
| 붙여넣기·편집 복제(graph 복원 → `ReissueEntityGuids`) | 허가 → `AdoptActors` | WE1b |
| Tryout 복제(편집 World → Tryout World graph 복원) | Tryout World의 허가 → `AdoptLevel` | ST10 |
| 구조 기록 복원(삭제 undo — ST4c) | World 내부 키로 스냅샷을 붙잡은 슬롯에 로드(`RestoreActor`·`RestoreComponent` — RocksStrata 17.7절)하고 `AdoptActors` 내부 경로로 기록한 배열 위치에 넣음 | ST4c2c |
| 시험의 장부 밖 객체(4.6절 규칙 시험) | 허가 | LP1w |
| 쿠커·복제 hook·새 레벨 팩토리 | 키 정책 없는 임시 Registry라 필요 없음 | — |

3.5절의 "World API(… 프리팹 spawn)는 그 키를 넘긴다"는 이 테이블로 바꾼다(프리팹 spawn은 World 밖 모듈이라 허가다).

## 6.8 `LevelAsset` lease의 자리

```cpp
// World/LevelKeepAlive.h — Level 레코드가 들고 있다가 Level을 놓을 때 소멸시키는 객체다(World는
// 내용을 모른다). 소멸자에서 World를 부르지 않는다.
class LevelKeepAlive {
public:
    virtual ~LevelKeepAlive() = default;
};
```

- **자리**(LP-W13): Level 객체의 NATIVE 칸이 아니라 World의 Level 레코드다. `AdoptLevel` 옵션으로 받는다(편입과 한 단계 — 편입 뒤 따로 달다 실패하면 lease를 잃는다). Level 객체에 두면 리플렉션 객체가 AssetRuntime 형식을 알아야 하고, 레코드는 이미 Level 수명의 장부다.
- **놓는 시점**: Level 레코드를 놓을 때(`ReleaseLevel`) — 소속 Actor가 모두 정리된 뒤(Component의 OnUnregister·시스템 상태 해제 끝)다. 정리된 객체는 에셋을 쓰지 않는다. keepAlive는 `ReleaseLevel`이 레코드를 지운 직후 소멸시킨다. 소멸자는 World를 부르지 않는다는 계약이라 회수 순회 안에서도 안전하다(그래서 따로 미루지 않는다). World 종료도 Actor 정리 뒤 같은 순서다. AssetManager(EngineAssets)는 World보다 오래 산다(엔진 종료 순서 — 레벨 lease가 마지막 World와 함께 풀린다).
- 그래서 `LoadedLevel`은 Level handle만 쥐고, `UnloadLevel`은 `DestroyLevel`만 부른다. 회수 통지는 필요 없다. 3.3절 6단계를 이 방식으로 바꾼다.

## 6.9 편입한 Level의 GC 클러스터

- **시점**(LP-W14): 본문을 만드는 그 트랜잭션에서 넣는다. 클러스터 가입은 생성 트랜잭션의 Commit 전에만 된다(`ConstructionContext.h:183-208`). 그래서 `CommitLevelBody`는 CheckRequired 뒤·Commit 전에 부르는 prepare 콜백을 받는다(`ObjectGraphLoadOptions::prepare` — `ObjectGraph.h:386`과 같은 모양 — 3.1절에 더한다). World가 그 콜백에 쓸 규칙 함수를 준다:

```cpp
// nodes(nodes[0] = Level)를 Spawn과 같은 규칙으로 클러스터에 넣는다: Level이 루트,
// completeFieldLayout인 Actor가 소속, Actor가 소속일 때만 그 Component·하위 객체도 소속. Level을
// 루트로 했으면 true다 — CreateLevel과 같은 규칙: SetClusterRoot가 Unsupported(Registry 클러스터가
// 꺼짐 — objects.clusters·levelClusters 둘 다 거짓, World.cpp:24-28 — 또는 Level 타입이 완전한
// 배치가 아님)면 false로 아무것도 하지 않는다.
Result<bool> World::JoinLevelCluster(ConstructionContext&, Span<const ObjectHandle> nodes) const noexcept;
```

- 결과를 `LevelAdoptOptions::clustered`로 넘긴다. `AdoptLevel`은 Level 레코드의 `clustered`와 Actor 레코드마다 `clustered`(= Level이 클러스터이고 Actor 타입이 `completeFieldLayout` — `JoinsCluster`와 같은 판정, `World.h:906`)를 채운다. 이후 `AddComponent`가 그 값으로 가입을 정한다(`WorldComponents.cpp:65`). 엔진 런타임 29장 "편입한 Level은 GC 클러스터가 아니다"는 이 규칙으로 바꾼다.
- `AdoptActors`(6.7절)의 묶음도 만들 때 같은 함수(대상 Level을 루트로 — 이미 루트인 Level에 가입)를 쓴다.
- native Actor(`ancestorFieldLayout` — 3.6절)는 `completeFieldLayout`이 아니라 클러스터에 들어가지 못한다(`ObjectRegistryClusters.cpp:792` — Spawn과 같다). 그 Actor의 Component도 들어가지 않는다.

## 6.10 복제 도메인과 Entity 다시 매기기

- 상수: `static constexpr StringView World::DuplicatedEntityDomain = "Rocks.World.DuplicatedEntity.v1"`(`LevelInstanceEntityDomain`과 같은 꼴, WE-D18).
- **공용 함수**(LP-W15): 레벨 에셋 복제(LP7 — 결정적)와 메모리 그래프 복제(`ReissueEntityGuids` — WE1b, 무작위)가 같은 다시 매기기 함수를 쓴다. 바뀌는 것은 새 값을 고르는 함수뿐이다. 붙여넣기 그래프에는 Level이 없으므로 노드 목록을 받는다.

```cpp
struct EntityRemap { Guid from; Guid to; };

struct EntityRemapCallbacks {
    // Actor entityGuid·배치 instanceGuid의 새 값을 고른다.
    FunctionRef<Result<Guid>(Guid)> issue;
    // 배치 대응 테이블(옛 instanceGuid → 새 값)을 받아 펼친 프리팹 노드의 파생 값 대응 테이블(4.2절 4단계)을
    // out에 더한다. 프리팹 배치가 없으면 비워 둔다.
    FunctionRef<Result<void>(Span<const EntityRemap> placements, Array<EntityRemap>& out)> deriveExpanded;
};

// 편입하지 않은 nodes(Editor 구성의 저장 노드 — Level 본문 또는 붙여넣기 묶음)에서 Actor entityGuid와
// 프리팹 배치·배치 참조 행의 instanceGuid를 바꾸고, 대응 테이블(Actor·배치·펼친 노드 파생 값)로 같은 Level
// 값인 SoftEntityId 필드를 고친다(배열·struct·Map·Optional 안 포함). 대응 테이블에 없는 값(다른 Level의
// Entity ID)은 그대로다. issued에 대응 테이블을 담는다(Guid 정렬).
Result<void> RemapEntities(ObjectRegistry&, TypeRegistry&, const ObjectAccessContext&,
                           Span<const ObjectHandle> nodes, const EntityRemapCallbacks&,
                           Array<EntityRemap>& issued) noexcept;
```

- 편입한 객체가 nodes에 있으면 `InvalidArgument`(World 색인이 낡는다). 새 값이 빈 Guid이거나 대응 테이블 안에서 겹치면 `InvalidArgument`.
- **쓰기 수단**: `entityGuid`·`SoftEntityId` 필드는 ReadOnly일 수 있고 setter가 없다. ReadOnly는 편집 경로 마커라 이 함수는 편집 경로가 아닌 리플렉션 값 쓰기로 쓴다. 그 쓰기가 ReadOnly를 막으면 LP7w가 "편입하지 않은 객체 전용" 값 쓰기를 ObjectRuntime에 더한다(편입 객체·편집 경로에서는 거부).
- **LP7w 구현**(2026-12-04 — rocks-73, rocks-e8 요청): 새 헤더 `World/EntityRemap.h`(World.h와 겹치지 않게)·`World/Private/WorldEntityRemap.cpp`. callback은 Core에 `FunctionRef`가 없어 함수 포인터 + `user`다(뜻은 위와 같다). Actor `entityGuid`는 setter가 없어 friend 문(`detail::EntityRemapAccess` — Actor.h)으로 쓰고, 편입 판정은 Actor의 World 포인터다. `SoftEntityId` 값은 타입 스키마를 따라 리플렉션 경로(PropertyPath — struct 멤버·배열·StaticArray·Map 값·Optional·InstancedStruct)로 찾아 `entity` 멤버를 `PathRead`·`PathWrite`로 고친다. ReadOnly인 `SoftEntityId` 필드는 경로 쓰기가 `Unsupported`로 거부한다 — 필요해지면 "편입하지 않은 객체 전용" 값 쓰기를 ObjectRuntime에 더한다(위 쓰기 수단). 프리팹 배치 형식(PF5) 전이라 배치 대응 테이블은 비어 있고 `deriveExpanded`만 부른다.
- LP7 hook은 `issue = DeriveGuid(DuplicatedEntityDomain, newAsset, 옛 값)`으로 부른다. 4.2절 2·3단계의 Guid 바꾸기와 참조 고치기가 이 함수다. LP7w(LP7 앞)에서 만든다.

## 6.11 나머지 항목

- **프리팹 배치 참조 행**(Prefab D22 — 정본은 Prefab 14.8절): 행은 저장 때 인코딩이 만든다 — 저장 Record의 weak가 `ExpandedPrefab` 소속을 가리키면 인코더는 그 자리를 0으로 쓰고(Include의 집합 밖 weak), 편집기 저장 검증(`ValidateLevelForSave(EditorSave, …, references)`)이 같은 훑기에서 행(참조 주체 = weak 값, 필드 경로, 대상 `SoftEntityId`, editorOnly)을 만들고 `EncodeLevelBody`가 그 행을 Level 필드 `expandedReferences`에 인코딩 동안만 맞바꿔 넣는다. 행의 참조 주체는 graph weak 값(`WeakObjectRef` — 노드 번호로 인코딩)이고 쿠킹 Strip이 뺀 주체·EditorOnly 행을 버린다. 메모리 행은 로드부터 배치 펼치기(PF5)까지만 있고 펼친 뒤 로드 복원 쓰기(`PathRestoreWeakReference` — ReadOnly 허용·setter·통지 없음)로 Record를 채우고 버린다. World는 실행 중 행을 관리하지 않는다(파괴마다 비용이 없다). Prefab 3.6절·D22 문장은 이 형식으로 고쳤다(Prefab 14.8절).
- **Sparks 클래스 Actor**: World는 Sparks 클래스를 리플렉션 클래스와 같게 다룬다(`completeFieldLayout` 상속 — `ScriptClasses.cpp:664`, 클러스터·소속 규칙 같음). 스크립트 host 등록과 임시 Registry session은 EI3·LP8 몫이고 World에 더할 칸은 없다.
- **편집 dirty**: 편집 Transaction의 대상 객체 → `GetActorLevel`(Component는 소유 Actor) → `GetLevelAsset` → 패키지 dirty. Strata ST9a가 `TransactionListener`로 한다. World가 줄 것은 `GetLevelAsset`뿐이다.

## 6.12 결정

| ID | 결정 | 버린 대안 |
|---|---|---|
| LP-W1 | Actor·Level은 Outer·객체 이름 없음(Prefab D14 (가) 유지) | Actor Outer = Level·`<타입>_<n>` — export 수집 이유가 LP-D1로 사라졌고 1M Actor 이름 색인·이동·붙여넣기 재명명 비용이 남는다 |
| LP-W2 | `label`은 EditorOnly 표시 이름 필드, 유일성은 편집기 생성 명령 | 실행 중 필드 — UE도 편집 전용이고 쿠킹 본문이 커진다. World가 유일 label 강제 — 표시 이름에 정체성 비용을 건다 |
| LP-W3 | 노드 집합·순서 = graph Include 발견(노드 1 Level). 편집 World는 소유 배열 순서를 지키며 뗀다 | World 전용 순회기 — 발견 규칙이 두 벌이 되어 순서가 갈라지고 World가 ObjectSerialization에 기댄다. Entity Guid 정렬 — 배열 값은 어차피 배열 순서로 쓰인다 |
| LP-W4 | Level 소속 = Level·`actors`·`spawnedActors`의 Actor·그 Outer 아래, 판정 함수 하나 | 소속에서 `spawnedActors`를 뺀다 — D22가 정한 펼친 노드 참조가 `CrossLevelReference`로 거부된다 |
| LP-W5 | EditorOnly는 클래스 플래그 하나(virtual `IsEditorOnly` 제거) | 둘 다 둔다 — 쿠킹이 남긴 Component로 게임 편입이 실패한다 |
| LP-W6 | Cooked 제외는 임시 Registry 전처리(`StripEditorOnlyLevelObjects`) | graph 인코딩에 "집합 밖 소유 원소 지우기" 정책 — graph v2에 새 정책(Prefab D15 (나)에서 버린 것)이 든다 |
| LP-W7 | 검증 함수 하나가 지점별 규칙을 고르고, 진단은 World enum → `LevelAssets`가 AS 코드로. 참조 판정은 graph 인코더의 외부 참조 hook(World → ObjectSerialization 비공개 의존) | 각 호출자가 규칙을 나눠 부름 — 지점마다 빠지는 규칙이 생긴다 |
| LP-W8 | 레벨 AssetId는 Level 레코드(편입 옵션) | Level 필드 — 저장 값이 아니고 인스턴스마다 같은 값을 객체에 둘 까닭이 없다 |
| LP-W9 | 편집 World 모드: Editor 종류의 FinishSpawning은 등록만(Prefab D18 (가)), 편집 열기의 손실은 실패 | 편입에만 hook 끄기 칸 — Spawn과 편입이 어긋난다. 손실을 결과로만 알림 — 저장하면 레벨이 조용히 바뀐다 |
| LP-W10 | 레벨 Transform은 편입 옵션·Level 레코드·저장 역변환(Prefab 16.42.2절 PF9a) | 레벨 인스턴스(PF9b)가 쓴다 — UE `AddToWorld` LevelTransform |
| LP-W11 | 키 정책은 실수 방지 장치, 허가는 move-only 객체(문맥을 만들고, 편의 복원용 키는 호출 안에서만 — 계약), 발급은 Spawn과 같은 조건, 남은 허가는 상태를 바꾸지 않는 Shutdown `Busy` | 키를 진짜 비밀로 — ObjectRuntime 정책·문맥 접근자를 다 가려야 하고 얻는 것이 적다(같은 프로세스 코드다). hook 안 금지 — 실행 중 프리팹 spawn이 막힌다 |
| LP-W12 | 기존 Level에 묶음을 넣는 `AdoptActors`(프리팹 spawn·붙여넣기 공용) | 경로마다 편입 — 장부·색인·클러스터 규칙이 여러 벌 |
| LP-W13 | lease는 편입 옵션으로 받는 Level 레코드의 `LevelKeepAlive`, 레코드를 지운 직후 소멸(소멸자는 World를 부르지 않는다) | Level NATIVE 칸 — 리플렉션 객체가 AssetRuntime을 안다. 회수 통지 — 콜백 하나가 더 생긴다 |
| LP-W14 | 편입 Level 클러스터는 본문 생성 트랜잭션의 prepare 콜백에서 World 규칙 함수로 | 편입 뒤 가입 — 생성 트랜잭션 밖 가입 API가 없고 만들면 클러스터 불변식이 넓어진다 |
| LP-W15 | 레벨 복제·메모리 복제가 노드 목록을 받는 다시 매기기 함수 하나를 쓰고 새 값 함수만 다르다 | 둘을 따로 — 참조 고치기 규칙이 두 벌이 된다 |

## 6.13 World 단계(5.2절 테이블의 World 행)

| 단계 | 내용 | 선행 |
|---|---|---|
| LP1w | World registry를 키와 함께 만들기, 내부 API가 키를 씀, `WorldCreationPermit`(`World/WorldCreationPermit.h`)·`BeginExternalCreation`·남은 허가 처리, 장부 밖 시험을 허가로 — **구현**(2026-12-04, 시험 `WorldCreationPermit_*`) | LP1 |
| LP2w | `label`(EditorOnly·setter·`ids add --field`), EditorOnly 판정 하나(virtual 제거), `LevelMembershipMap`, `StripEditorOnlyLevelObjects`, 편집 World 순서 보존 제거, `DuplicatedEntityDomain`, `LevelSaveConfig`(`World/LevelSaveConfig.h`) — **구현**(2026-12-04, 시험 `LevelPackage_*`) | LP1w |
| LP3w | 외부 참조 hook 판정(ObjectSerialization 비공개 의존), `ValidateLevelForSave`(LD6 Object 참조·EditorOnly 규칙)·`LevelDiagnosticCode`, `Settle`·`IsSettled`, `LevelAdoptOptions`·`GetLevelAsset`, `LevelKeepAlive`(`World/LevelKeepAlive.h`), `JoinLevelCluster`와 편입 `clustered`(Level·Actor), 편집 World 모드(LP-W9) | LP2w |
| LP7w | `RemapEntities`(WE1b `ReissueEntityGuids`와 공용) | LP3w |
| PF3·WE1b와 함께 | `AdoptActors` | LP1w |

시험(World 몫): Include 발견 순서가 값에서만 나옴(두 프로세스·다른 등록 순서·열기 → 저장 byte 같음, 편집 World 삭제 → undo → 저장 byte 같음), 소속 판정 넷(Member·ExpandedPrefab·OtherLevel·OutsideWorld); Strip의 배열 압축·하위 객체 파괴·편입 Level 거부·검증 재실행; 지점별 검증 테이블 양성·음성(EditorOnly 필드 예외 포함); `Settle`가 hook이 다시 쌓은 효과까지 비움·hook 안 `Busy`·`MaxSettlePasses` 초과; 편입 AssetId 기록·조회; keepAlive가 Actor 정리 뒤·순회 밖·World 종료 때 소멸(순서를 계수기로 단언), 편입 실패 때 호출자 소유; 클러스터(complete Actor 소속·native Actor 비소속·꺼진 Registry, 편입 뒤 `AddComponent` 가입); 편집 World 모드(게임 hook 없음, 열기 손실 실패); 허가 발급 조건(hook 안 성공)·키 없는/다른 키 생성 거부·남은 허가 Shutdown `Busy`; 다시 매기기의 상호 참조·다른 Level 값 유지·편입 객체 거부·겹침 거부·배치 파생 값.

## 6.14 개정 기록

| 개정 | 날짜 | 내용 |
|---|---|---|
| 15 | 2027-01-02 | 6.3절 `Settle`이 파괴를 정리하기 전에 시스템 상태를 다시 만듦(Hlod) |
| 13 | 2026-12-24 | 6.6절 `LevelAdoptOptions::lightingPayload`·`GetLevelLightingPayload`(Ignis 14.17.6절 IG13c — 셀이 자기 조명을 가지고 편입) |
| 14 | 2026-12-23 | 6.3절 저장 알림 `World::NotifyLevelSaving`·`Component::OnLevelSaving`(SmartObject SMO8b) |
| 12 | 2026-12-18 | 6.6절 `World::IsLevelPendingDestroy`(Ignis 14.6.8절 IG1b2 — 등록부 훑기), 레벨 listener 정정(IG1b1 리뷰): `Removing`은 `Adopted`를 받은 Level만, 알림 안 `DestroyLevel` Busy, 두 알림 안에서 주 Level이 `MainLevel()`(IG1b2 리뷰) |
| 11 | 2026-12-18 | 6.6절 `LevelAdoptOptions::lightingData`·`GetLevelLightingData`·레벨 listener(Ignis 14.6.6절 IG1b) |
| 10 | 2026-12-18 | 6.4절 레벨 스크립트 규칙 구현(LevelScript LS2 — 11.8절): 진단 `LevelScriptCollider`(LD18 행), LD5 CookedLoad 오류는 `CorruptData`(로더 진단 자리 전), 레벨 스크립트 `SoftEntityId` 문단을 구현 상태로 |
| 9 | 2026-12-07 | 6.7절 경로 목록: 구조 기록 복원을 RocksStrata 17.7절(`RestoreActor`·`RestoreComponent` → `AdoptActors` 내부 경로)로. `SettleForSave`·`IsSaveSettled`를 `Settle`·`IsSettled`로 개명(같은 동작) |
| 8 | 2026-12-04 | 검증 비용(rocks-73 LevelBench 1M: 편집기 저장 검증 = Editor 인코딩 1.27배, 쿠킹 검증 두 번): Strip이 검증 결과 `found`를 돌려주고 쿠커는 따로 검증하지 않는다, EditorOnly 소속이 없으면 편집기 저장의 쿠킹 구성 훑기를 건너뛴다 |
| 7 | 2026-12-04 | 6.6절 편집 열기 손실: 기본을 실패에서 Warning + 읽기 전용으로(rocks-73 연결 때 제안 — 03장과 맞춤) |
| 6 | 2026-12-04 | LP3w 2차: 편집 World 모드(Spawn·AddComponent·편입이 등록까지만 — `ActorRecord::registeredOnly`), `Settle`(우회 파괴 복구 포함)·`IsSettled`, `ValidateLevelForSave`(`World/LevelSaveChecks.h` — 편집·쿠킹 구성 두 번 훑기, hook은 참조만 모으고 판정은 인코딩 뒤, 한도는 LevelAssets `MaxLevel*`와 같은 값), Strip이 검증 위반을 Error 로그로 남기고 거부, `JoinLevelCluster`(nodes를 Outer 순서로 — `DescribeOuter`의 outermost로 소속 판정)와 `LevelAdoptOptions::clustered`·Actor 레코드 `clustered`, 편집 World도 Tick 설정 검증 |
| 5 | 2026-12-04 | LP3w 1차(편입 옵션): `LevelAdoptOptions`{levelInstanceGuid·levelAsset·keepAlive}(`WorldTypes.h`), `GetLevelAsset`, `LevelKeepAlive`(`World/LevelKeepAlive.h`) — 레코드를 지운 직후 소멸. `clustered`는 `JoinLevelCluster`와 함께 더한다 |
| 4 | 2026-12-04 | LP2w 구현: 소속 판정은 색인 객체 `LevelMembershipMap`(참조마다 O(n) 피함), Strip은 파괴 요청 없이 배열에서만 뺀다(`removedObjects` 칸 없음 — 임시 Registry를 버린다), 편집 World 제거는 1차 O(n) 순서 보존 |
| 3 | 2026-12-04 | LP1w 구현: 허가가 편의 복원용 `CreationKey()`도 준다(호출 안에서만 — 계약), `CreateContext(Allocator&)` |
| 2 | 2026-12-04 | LP1 결과 반영(rocks-73): EditorOnly 선언 subobject는 RMC3002가 이미 거부 — 6.4절 예외 문장 정정 |
| 1 | 2026-12-04 | 첫 작성(rocks-e8). 설계 교차 검증 1회(필수 8·권장 9·참고 12) 반영: 노드 집합을 graph Include에 맡김(World 순회기 없음 — 의존 방향·Outer 순서), Level 소속에 `spawnedActors`, EditorOnly 판정 하나, 행 무결성 진단 이름 분리, 클러스터는 prepare 콜백·`Result<bool>`·Actor 레코드까지, 허가 발급을 Spawn 조건으로·`AdoptActors`, 편집 World 모드(D18 (가))와 열기 손실 금지, 편집 World 순서 보존 제거, 허가가 문맥을 만듦, 로더 World 수명(Subsystem), keepAlive를 편입 옵션으로·순회 밖 소멸, 다시 매기기를 노드 목록·두 콜백으로, EditorOnly 필드 예외, 배치 참조 행은 인코딩이 만듦, LD6 LevelScript 규칙, 안전 지점 반복. 2–5장의 맞물린 문장을 함께 고쳤다 |
