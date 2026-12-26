# prefab 설계 — PF2 원형 데이터 형식 구현 명세

[목차](README.ko.md)

## 11. PF2 구현 명세

기준일 2026-12-07(개정 11, PF2d 리뷰 반영·d3 — 11.10절). 5.2절 PF2 행을 구현 단위로 내린다. 3.1·3.6절과 다르면 이 장이 정본이다(11.9절). 근거 코드는 2026-12-07 `feature/engine-runtime`(0d764af5b)이다. 레벨 패키지([LevelPackage](../LevelPackage/README.ko.md), 이하 LP)가 같은 "World 데이터를 값으로 담는 패키지" 방식을 먼저 구현했으므로(LP-D1·D2) PF2는 그 본문 계층을 공용으로 떼어 쓴다.

### 11.1 범위

- 들어가는 것: 공용 본문 모듈 `WorldBody`(레벨 본문 계층에서 레벨에 묶이지 않은 부분을 옮김 — 다중 root Commit 포함), graph decode 정책 `skippedFlags`, registry 없는 NodeTable 읽기, `Prefab` 모듈(5.2절 PF3 행에서 당김)의 `PrefabAsset`·`PrefabNodeInfo`·본문 인코딩·노드 정보 검증·`contentRevision`·에셋 hook, 편집기 저장(`PrefabEditor` 모듈 `SavePrefab`), `resolvedRevision`, 해석된 원형과 그 캐시(기준 사슬·중첩 없는 경우), AssetManager 패키지 Discard 통지.
- 빠지는 것(뒤 단계): spawn·편집 World로 열기(PF3 — World 묶음 등록 `AdoptActors`), override·`PrefabEditScopeViolation`(PF4), 레벨 배치·Runtime 출처 노드 거부(PF5 — PF1 10.5절 결정), 기준 사슬·중첩·그래프 사이 참조(PF6), 쿠킹 평탄화(PF8). 그래서 `PrefabAsset`에는 `base`·`overrides`·`crossReferences` 칸을 아직 두지 않는다 — 그 단계가 칸을 더한다(하위호환 없음).
- 본문 차이 쓰기로 빠진 **클래스 기본값의 Soft 참조**를 Hard 의존에 넣는 일(3.6절 의존 항목, RCM 68행)은 레벨 패키지도 하지 않는다(LP 2.4절은 본문 값만 본다). 둘에 공통인 후속으로 두고 PF2는 레벨과 같이 본문 값만 분류한다.

### 11.2 공용 본문 모듈 `WorldBody`(PF2a)

**문제.** `PrefabAsset`은 `LevelAsset`과 같은 칸(본문 타입 지문 표·의존 표)과 같은 해석 단계(표 대조 → Validate → Commit)를 쓴다(3.6절 — LP-D2). 그런데 그 계층이 `LevelAssets` 모듈 안에 레벨 이름으로 있다. `Prefab`이 `LevelAssets`에 기대면 PF5(레벨 로드 때 배치 spawn — `LevelAssets`가 `Prefab`을 부름)에서 순환이 된다.

**결정(P2-D1).** 레벨에 묶이지 않은 부분을 새 Runtime 모듈 `Engine/Source/Runtime/WorldBody`로 옮기고 이름을 `World*`로 바꾼다. 공개 의존은 Core·ObjectRuntime·ObjectSerialization·AssetRuntime(진단 코드·Soft 값·`BulkDataRef`)이고 비공개로 Compression이다 — World에 기대지 않는다(구성 인자는 `LevelSaveConfig`가 아니라 `ClassDefaultsConfiguration`과 제외 플래그). `LevelAssets`와 `Prefab`이 그 위에 선다. 옮기기는 동작을 바꾸지 않는 이동 커밋이고 기존 레벨 시험이 그대로 통과해야 한다.

| 옮기는 것(옛 이름 → 새 이름) | 비고 |
|---|---|
| `LevelBodyType`·`LevelBodySubobject`·`LevelBodyCodec` → `WorldBodyType`·`WorldBodySubobject`·`WorldBodyCodec` | 리플렉션 타입. stable ID는 그대로 두고 `.rocksids.json` 항목을 `WorldBody.rocksids.json`으로 옮겨 이름만 바꾼다 |
| `LevelBodyTables`·`LevelBodyDescription`·`DescribeLevelBody` → `WorldBodyTables`·`WorldBodyDescription`·`DescribeWorldBody` | |
| `DecodeLevelBodyBytes`·`CompressLevelBodyBytes` → `DecodeWorldBodyBytes`·`CompressWorldBodyBytes` | 상한을 인자 `maxRawBytes`로 받는다. `MaxLevelBodyBytes`는 레벨 graph 한도이기도 하므로 `LevelAssets`에 남는다 |
| `LevelTypeFingerprint(s)` → `WorldTypeFingerprint(s)` | |
| `LevelBodySoftUse`·`LevelBodySoftRewrite` → `WorldBodySoftUse`·`WorldBodySoftRewrite` | |
| `LevelBodyLoadOptions`·`LevelBodyPrepare`·`LevelBodyStage`·`Begin/Validate/CommitLevelBody` → `WorldBody*` | Commit은 root 노드 번호 목록을 받는다(아래) |
| 표 판정(정렬·중복·미등록·스키마·지문 — `BeginLevelBody` 앞부분) → `CheckWorldBodyTables` | registry 없이 TypeRegistry만 쓴다. Begin과 프리팹 해석(11.5절)이 같은 판정을 쓴다 |
| 인코딩 공통부 → `EncodeWorldBody` | 노드 집합 정책은 인자(11.4절 — 레벨은 Include, 프리팹은 정해 준 집합 + Admit), Soft 쓰임 수집, 표 만들기 |

- **남는 것**(`LevelAssets`): `LevelAsset`(칸 타입만 `World*`로), `LevelEntityLevel`, 레벨 graph 한도(`MaxLevelObjects`·`MaxLevelBodyBytes` 등), `EncodeLevelBody`(Level 타입 검사·`LevelSaveConfig` → 구성 변환·`actorCount`·다른 Level `SoftEntityId` 수집), `CommitLevelBody`(root = 노드 0), 편입·로더·진단 이관.
- **Commit의 root**: `CommitWorldBody(stage, transaction, Span<const uint32> rootNodes, Span<RootRef<Object>> out, prepare)` — 노드 번호(0부터)마다 `ConstructionContext::Commit(roots, out)`의 root다(다중 root Commit — OF 1.6절). 번호가 범위 밖·중복이거나, 그 노드가 Outer를 가졌거나(NodeTable outer ≠ 0), 건너뛴 노드(skipUnknownTypes — null 자리)면 `InvalidArgument`이고 transaction은 그 오류로 고정된다. `out` 길이가 `rootNodes`와 다르면 `InvalidArgument`. 레벨은 `{0}`, 프리팹(PF3)은 Outer 없는 노드 전부다.
- **인코딩 옵션** `WorldBodyEncodeOptions{configuration, limits, nodes, unsaveable, unsaveableTypeFlags, rewrite, hooks}`(roots는 함수 인자, 쿠킹의 EditorOnly 제외는 `unsaveableTypeFlags`) — `nodes`는 노드 집합 정책(`Include` — roots에서 발견, 또는 `Fixed` — roots가 곧 집합 — `Fixed`면 graph `externals = Admit`이고 `hooks.AdmitExternalReference`가 판정한다), `hooks`는 호출자 hook(레벨의 `SoftEntityId` 수집, 프리팹의 경계·entity 판정)이고 공통 hook(Soft 쓰임 수집·바꾸기)이 앞에서 받아 넘긴다. graph 한도는 호출자가 준다.
- **편집기 공통부**(Developer 모듈 `WorldBodyEditor`): 레벨 저장 5단계의 "Soft 쓰임 → 대상 분류"(`LevelEditing.cpp` 290-344행 — 색인 조회·대상 패키지 열기·LevelAsset 대표 타입 규칙·missing 수·Required MissingDependency)를 `ClassifyWorldBodyDependencies(set, softUses, rules) → WorldBodyDependencies{hard, editorOnly(handle 목록), soft(값 목록), missing}`로 옮긴다. `rules`는 "Hard 대신 Soft로 둘 대표 타입"(레벨 = 다른 `LevelAsset`, 프리팹 = 없음 — 프리팹이 쓰는 다른 프리팹은 PF3 spawn 대상이라 함께 읽힌다)과 자기 AssetId(자기 대상은 import하지 않는다)다. 칸 쓰기는 ReadOnly 칸이라 경로 쓰기가 아니라 각 에셋의 저장 칸 쓰기 콜백 안에서 `ResolveForWrite`·`AddReference`로 하고(지금 `WriteLevelSaveFields`와 같다), 공용 도우미 `ReplaceReferenceArray`(옛 값 보관·실패 시 되돌리기)를 둔다.

### 11.3 decode 정책 `skippedFlags`(PF2b)

- `FieldDecodePolicy::skippedFlags`(uint32, 기본 0): 유효 플래그에 이 비트가 있는 필드·struct 멤버(배열·컨테이너면 원소 포함)가 Record에 있으면 **검증은 하고 적용하지 않는다** — 값은 기준(생성 직후 값 + 앞 단계 적용)으로 남는다. Required 실효 값 검사에서도 뺀다. 없으면 그냥 기준이다.
- `excludedFlags`나 `includeFlags`와 비트가 겹치면 `InvalidArgument`다(뜻이 다르다 — 겹침의 우선순위를 정하지 않는다).
- 검증은 한다: 건너뛰는 값도 byte 손상·한도는 거부한다. 참조 값은 범위 검사만 하고 대상에 쓰지 않는다. **건너뛴 참조는 간선이 아니다** — 편의 복원(`LoadObjectGraph`)의 도달 검사에서 그 참조로만 닿는 노드는 지금처럼 도달하지 못한 노드로 실패한다. Stage 경로는 호출자 root 규칙을 따른다(프리팹 노드는 Actor root와 Outer로 닿으므로 영향이 없다).
- 이벤트 필드(`GraphLoad.cpp` 773-792행)가 건너뛰는 플래그를 가지면 그 바인딩 기록도 적용하지 않는다.
- 쓰는 곳: PF3 spawn이 `DuplicateTransient | NonTryoutDuplicateTransient`로 켠다(3.3절 7항). PF2 시험은 본문을 이 정책으로 해석해 확인한다.
- 구현에서 정한 점(PF2b): 문맥에 건너뛰기 범위(`FieldSkipScope`, `Skipping()`)를 두고 1단계가 그 안에서 검증만 한다. 2단계가 방문 순서로 소비하는 기록(Name·ClassRef·InstancedStruct 판정, struct 마이그레이션 결과)과 참조 token(기대 형식·외부 참조 쓰임 포함)은 남기지 않고, Soft 수집·struct 관찰·present 판정도 하지 않는다(진단은 낸다 — 검증의 일부). 건너뛰는 값의 struct 마이그레이션 결과는 2단계 기록이 아닌 별도 보관에 둔다(검증 decode가 읽는다). 최상위 필드는 2단계 적용 목록에 넣지 않고, struct 멤버는 2단계 `DecodeStructRecord`가 넘긴다. Required 실효 값 검사는 `excludedFlags | skippedFlags`를 제외한다. 단독 struct Record(`LoadStructRecord`)도 같은 길이다(겹침 검사 포함). 이벤트 바인딩 시험은 `EventFieldGraph_SkippedFlagsDropBindings`(이벤트 fixture를 쓴다)로 나눈다. 건너뛰는 값은 2단계 몫 예산을 청구하지 않는다(1단계 `Spend`는 한 배, `ReserveApply`는 0 — 배열·컨테이너·이벤트 바인딩 모두). 건너뛴 weak·외부 참조는 범위만 확인하고 기대 형식은 확인하지 않는다(간선이 아니다). 편의 복원의 도달 검사에서 건너뛴 참조로만 닿는 노드는 CorruptData다. skippedFlags는 그래프 복원 전용이다 — 패키지 로드(`PackageLoad`)는 자기 정책을 만들어 쓰지 않는다(건너뛴 참조는 외부 참조 쓰임에 들지 않아 Dependencies·import 대조와 맞지 않는다).

### 11.4 `Prefab` 모듈과 `PrefabAsset`(PF2c)

모듈 `Engine/Source/Runtime/Prefab` — 공개 의존 Core·ObjectRuntime·ObjectSerialization·AssetRuntime·World·WorldBody, 비공개 ContentHashing. PF3 spawn도 이 모듈이다(3.3절).

```cpp
ROCKS_ENUM()
enum class PrefabNodeKind : uint8 {
    Object = 0,          // 원형이 만든 노드(Actor·Component)
    ClassSubobject = 1,  // 선언 subobject(graph 노드 종류 1과 같다)
    // 2 = 중첩 인스턴스(PF6)
};

ROCKS_STRUCT()
struct PrefabNodeInfo {
    ROCKS_PROPERTY() Guid node;        // NodeGuid(3.4절)
    ROCKS_PROPERTY() PrefabNodeKind kind = PrefabNodeKind::Object;
    ROCKS_PROPERTY() Guid subobject;   // ClassSubobject면 SubobjectGuid, 아니면 0
};

ROCKS_CLASS()
class PrefabAsset final : public Asset {
    ROCKS_PROPERTY(ReadOnly) BulkDataRef body;                // graph v2 — 패키지 안 bulk
    ROCKS_PROPERTY(ReadOnly, MaxElements = 65536) Array<PrefabNodeInfo> nodeInfo; // PF8c3: 쿠킹 원형 합(30장 E6), 편집기 본문은 4096 이하
    ROCKS_PROPERTY(ReadOnly) Array<WorldBodyType> bodyTypes;
    ROCKS_PROPERTY(ReadOnly) Array<WorldBodySubobject> bodySubobjects;
    ROCKS_PROPERTY(ReadOnly) ObjectRefArray<Object> assetReferences;                 // Hard
    ROCKS_PROPERTY(ReadOnly, EditorOnly) ObjectRefArray<Object> editorAssetReferences; // #if 편집 데이터
    ROCKS_PROPERTY(ReadOnly) Array<SoftObjectRef<>> softReferences;                  // Soft
    ROCKS_PROPERTY(ReadOnly) uint32 objectCount = 0;
    ROCKS_PROPERTY(ReadOnly) ContentHash contentRevision;
};
```

- **본문 저장 위치(P2-D2)**: `body`는 **패키지 안 bulk**(`EditorPackageSet::StageBulk` — 레벨 편집기 저장과 같은 길, codec 없음 — 패키지 bulk가 압축)다. 값 칸(`Array<uint8>`)은 배열 원소 상한(기본 65,536, 최대 `MaxArrayElements` 1,048,576 — `TypeSchema.h:130-131`) 때문에 4096 노드 원형을 담지 못할 수 있다. 패키지 안 bulk는 패키지와 함께 상주하므로 해석 입력이 `Package::BulkBytes`로 Game 스레드에서 바로 읽는다(sidecar·스트리밍 아님). 본문 byte 상한 `MaxPrefabBodyBytes`(64 MiB)와 `MakePrefabGraphLimits().maxBytes`가 같다. 쿠킹 형태는 PF8이 정한다.
- **본문 형식**: graph v2(형식 3), NodeTable 있음, BaseOuter 없음, 외부 참조 0. 노드 Record는 클래스 기본값 레코드 대비 차이(선언 subobject는 subobject 기본값 레코드 대비 — 10.6절).
- **노드 집합과 순서**: Include 발견을 쓰지 않는다(경계 밖을 끌어와 진단이 한도 오류로 바뀌고, 저장 불가 객체를 Exclude로 조용히 null로 만들기 때문이다 — `ObjectGraph.h:84-109`). `EncodePrefabBody`가 집합을 정한다:
  1. roots를 검사한다(아래 입력 검사).
  2. roots를 **root NodeGuid 순**으로 정렬한다(선택 순서가 byte를 바꾸지 않게).
  3. root마다 그 자신, 그다음 `CollectInners(InnerOrder::DepthFirst)` 결과를 붙인다(Actor가 소유한 Component). 이 순서가 노드 순서다. 같은 값이면 같은 byte다.
  4. 집합의 노드마다 저장 불가 판정(아래)을 하고 걸리면 그 노드로 실패한다(조용히 빼지 않는다).
  5. graph `externals = Admit`·`unsaveable = UnsaveablePolicy::Keep`으로 저장하고 `AdmitExternalReference`는 모든 대상을 거부한다 — 강한·weak·이벤트 바인딩 대상 모두 원형 밖 World 참조라 `InvalidArgument`·`PrefabExternalReference`(related = 대상 타입)다(3.5절, D12). `Keep`이어야 한다: 기본 `Exclude`는 집합 밖 저장 불가 대상(Transient·Deprecated 클래스)을 Admit을 묻기 전에 null로 쓰고 진단만 남긴다(`GraphSave.cpp` 96-100행). 집합 안 저장 불가 노드는 4단계가 이미 거부했다.
- **Include와 다른 점**: `CollectInners`는 필드가 가리키지 않는 Inner(어느 필드에도 없는 Component, Transient 필드만 소유한 Inner)도 집합에 넣는다 — Actor가 소유한 것은 모두 원형이다. 지금 World에는 그런 객체가 생기는 길이 없지만 생기면 저장(또는 저장 불가 거부)된다.
- **입력 검사**(순서대로, 첫 실패로 끝남): roots가 비었거나 null 원소 `InvalidArgument`, 다른 Registry의 handle `WrongContext`, stale 원소 `InvalidArgument`, 중복 `InvalidArgument`, Actor가 아님(Component면 BaseOuter가 생긴다) `TypeMismatch`, Outer가 있음 `InvalidArgument`. 진단은 앞 셋이 없고 나머지는 `PrefabUnsaveableNode`다. 서로 다른 Level 소속 검사는 World가 있는 `SavePrefab`이 한다(`EncodePrefabBody`는 Registry만 받는다 — 복제 hook이 World 없는 임시 Registry에서 부른다).
- **저장할 수 없는 노드**(`PrefabUnsaveableNode`, `Unsupported`): Transient·Deprecated 클래스(RX 9.2절), `Level` 파생, LevelScript 파생(1.3절). native 파생은 **저장한다**(11.9절 — LP-D7 규칙과 같다).
- **노드 수**: graph 한도 `maxObjects = MaxPrefabNodes`(4096 — `Prefab/PrefabLimits.h`, 3.8절)다. 집합을 정하는 3단계에서 먼저 센다 — 넘으면 graph 저장 전에 `CapacityExceeded`·`PrefabNodeLimit`이다. 그 밖의 graph 한도(필드·원소·byte) 초과는 `CapacityExceeded`이고 진단은 `PrefabNodeLimit`이 아니다(graph 진단 그대로).

**NodeGuid와 entity.**

- **Actor 노드의 NodeGuid = 그 Actor의 `entityGuid`**(`Actor.h` 영속 필드)다. 0이면 저장은 `InvalidArgument`·`PrefabDuplicateNodeGuid`다. 그래서 본문에 저장되는 Actor `entityGuid`는 늘 그 노드의 NodeGuid이고, 편집으로 열 때(PF3) `entityGuid = NodeGuid`로 만들면 열고 저장해도 본문이 바뀌지 않는다. spawn(PF3)은 `entityGuid`에 파생 Entity ID(`DeriveGuid(PrefabInstanceGuid, 주소)` — 3.4절)를 쓴다.
- **ClassSubobject 노드**의 NodeGuid는 `DeriveGuid("Rocks.Prefab.SubobjectNode.v1", 소유 노드 NodeGuid, SubobjectGuid)`다(3.4절 — DeriveGuid 형식 그대로).
- **나머지 노드**(Actor가 추가한 Component): 호출자에게 묻는다. Component에는 entity ID가 없으므로 편집 세션(PF3)이 NodeGuid를 기억한다.

```cpp
struct PrefabNodeGuids {
    // Actor도 ClassSubobject도 아닌 노드마다 부른다. 0이 아닌 Guid를 돌려준다. 실패는 그 오류로
    // 저장을 끝낸다.
    Result<Guid> (*nodeGuid)(ObjectHandle node, void* user) noexcept = nullptr;
    void* user = nullptr;
};
```

- NodeGuid가 0이거나 겹치면 저장은 `InvalidArgument`·`PrefabDuplicateNodeGuid`다. 콜백이 없는데 그런 노드가 있으면 `InvalidArgument`다.
- **본문 `SoftEntityId` 값**: null이 아니면 대상 entity가 집합 안 Actor 노드의 `entityGuid`여야 한다. 아니면(원형 밖 entity) `InvalidArgument`·`PrefabExternalReference`다(D12 — 원형 밖 World 참조는 1차에 저장하지 않는다). spawn 때 안쪽 값을 파생 ID로 다시 매기는 일은 PF3이다.

**함수**(`Prefab/PrefabBody.h`, `Prefab/PrefabRevision.h`):

```cpp
// roots(편집 World 최상위 Actor)에서 Editor 본문을 인코딩한다(위 순서).
Result<void> EncodePrefabBody(Allocator&, ObjectRegistry&, TypeRegistry&, const ObjectAccessContext&,
                              Span<const ObjectHandle> roots, const PrefabNodeGuids&,
                              PrefabBodyEncodeResult& out) noexcept;   // bytes·nodeInfo·description·softUses
// nodeInfo가 body NodeTable과 맞는지 본다(registry 없이 — ReadGraphNodeTable). 어느 스레드나.
Result<void> ValidatePrefabNodeInfo(Allocator&, Span<const uint8> body,
                                    Span<const PrefabNodeInfo> nodeInfo) noexcept;
ContentHash ComputePrefabContentRevision(Span<const uint8> body, Span<const PrefabNodeInfo>) noexcept;
```

- **registry 없는 NodeTable 읽기**(ObjectSerialization, PF2c): 지금 노드 종류·SubobjectGuid·outer는 `ObjectGraphStage::Validate` 뒤 `NodeSummary`로만 얻는다(`ObjectGraph.h:465-476`). Stage는 registry(World 정책)를 요구하므로 `ReadGraphNodeTable(Allocator&, Span<const uint8> bytes, const ObjectGraphLimits&, Array<GraphNodeTableEntry>& out)`를 더한다. 항목은 `{TypeId type, uint32 outer, uint8 kind, Guid subobject}`(이름은 담지 않는다)이다. 종류 1 노드의 타입은 소유 타입의 subobject 표에서만 나오므로(`GraphInternal.h:24`) registry 없는 읽기에서는 `type`이 0이고 소유 노드는 `outer`가 가리킨다. 읽기는 머리·NodeTable을 파싱·검증하고 Record는 경계(길이 prefix·남는 byte)만 확인한다(내용은 읽지 않는다 — byte 손상·모르는 노드 종류·자기 번호 이상을 가리키는 outer `CorruptData`, 형식 번호 `Unsupported`, 노드·외부 참조 수 한도 `CapacityExceeded`, NodeTable 없음·한도 인자 2^31 이상 `InvalidArgument` — 편의 복원의 envelope 읽기와 같은 코드다). 어느 스레드나 부른다.
- `ValidatePrefabNodeInfo`: 길이가 NodeTable과 다르면, 종류 1 노드인데 `kind ≠ ClassSubobject`·`subobject`가 항목과 다름·NodeGuid가 파생 식과 다름, 종류 0인데 `kind ≠ Object`·`subobject ≠ 0`이면 `CorruptData`·`PrefabNodeTableMismatch`. NodeGuid 0·중복은 `CorruptData`·`PrefabDuplicateNodeGuid`. 로드 쪽 진단이며 3.11절의 `CorruptPackage`는 패키지 진단으로 옮길 때다.
- **해시 형식**(`Prefab/PrefabRevision.h`, `ContentHasher` — 도메인·길이 접두는 `DeriveGuid`와 같은 꼴):
  - `contentRevision` = 해시(도메인 `"Rocks.Prefab.Content.v1"`의 길이 접두(u32 LE) + byte, body 길이(u64 LE) + byte, 노드 수(u32 LE), 노드마다 NodeGuid 16 byte·kind 1 byte·SubobjectGuid 16 byte). Guid·TypeId는 `GuidBytes`(high·low 각각 big-endian 8 byte — `DeriveGuid.h`)로 넣는다. **body는 자기 참조를 표지로 바꾼 본문이다**(정규화 — `Prefab` 모듈 `ComputePrefabNormalizedRevision` 하나가 한다): 본문 Soft 값이 원형 자신(`asset`)을 가리키면 `WorldBodySoftRewrite{asset, PrefabSelfReference}`로 한 번 더 인코딩해 그 byte로 해시한다(자기 참조가 없으면 저장 본문 그대로). 두 번째 인코딩의 nodeInfo는 저장할 nodeInfo와 같아야 한다(`PrefabNodeGuids` 콜백은 결정적이어야 한다 — 다르면 `InvalidArgument`·`PrefabDuplicateNodeGuid`와 Error 로그). 그래서 복제가 자기 참조를 사본 id로 바꿔도 사본의 `contentRevision`이 다시 셀 필요 없이 맞다. `PrefabSelfReference`는 고정 AssetId `{0x524f434b53505246, 0x53454c4652454631}`("ROCKSPRF"·"SELFREF1")다.
  - `resolvedRevision`은 11.5절.

- **구현에서 정한 점(PF2c1·PF2c2)**:
  - `EncodePrefabBody`·`ValidatePrefabNodeInfo`는 끝 인자로 `AssetDiagnostic* failure = nullptr`를 받는다(진단 코드는 위 표대로).
  - `PrefabExternalReference`의 대상 타입은 Error 로그로 남긴다(`AssetDiagnostic::related`는 AssetId 칸이다).
  - 다른 Registry 판정은 handle의 registry 칸(`ObjectRegistry::HandleDomain`)으로 한다(이 Registry로는 남의 slot을 볼 수 없다).
  - 노드 정보는 인코딩한 본문 NodeTable(`ReadGraphNodeTable` — Fixed 노드 순서 = 집합 순서)에서 종류·SubobjectGuid를 읽어 만든다.
  - 한도 값: `MaxPrefabTotalFields` 2^20, `MaxPrefabTotalElements` 2^22, `MaxPrefabValueBytes` 16 MiB(`Prefab/PrefabLimits.h`).
  - LevelScript 파생 노드도 같은 길로 거부한다(`PrefabUnsaveableNode`·`Unsupported` — LevelScript LS2, 11.8절. 시험은 `PrefabAsset_RejectsUnsaveableNodes`).
  - `objectCount`와 NodeTable 대조는 해석(PF2d 2단계)이 한다.
  - 진단 이름 표는 `PackageReader.cpp` `AssetDiagnosticName` 하나다(AssetEditCommandlet도 이것을 쓴다).
  - 시험은 `PrefabAsset_NodeInfoRejectsZeroAndDuplicateGuids`를 따로 둔다. 이벤트 바인딩 대상 거부 시험은 이벤트 필드가 있는 World fixture와 함께 PF2c4에서 한다.
  - 같은 Actor에 Component 4096개를 붙이는 시험이 `World::ComposeComponentName`의 O(n²)를 드러냈다(4096개 18.5초 — World 담당에 보고, 인코딩은 4 ms). 노드 한도 시험은 Actor 65개 × Component 63개로 나눈다(0.4초).
  - 리뷰 반영(PF2c1·PF2c2):
    - 입력 검사는 **범주마다 roots 전체를 본다**(null → 다른 Registry → stale·접근 오류 → roots 수 → 중복 → Actor 아님 → Outer → entityGuid — 남의 Registry handle은 조회할 수 없으므로 Registry 대조가 stale보다 먼저다). 결과가 roots 순서와 무관하다. stale(`StaleHandle`·`Destroyed`)은 `InvalidArgument`, 그 밖의 접근 오류(`Busy`·`ShuttingDown`)는 그 코드다.
    - roots 수가 `MaxPrefabNodes`를 넘으면 중복 검사(정렬) 전에 `CapacityExceeded`·`PrefabNodeLimit`이다. root끼리 같은 entityGuid는 정렬 직후 `InvalidArgument`·`PrefabDuplicateNodeGuid`다(graph 전).
    - root가 아닌 Actor 노드(정책 없는 Registry에서만 생긴다)도 NodeGuid = entityGuid이고 `SoftEntityId` 허용 집합에 든다(entity 0이면 `PrefabDuplicateNodeGuid`).
    - `failure`는 들어올 때 비우고, 진단 없는 실패도 `failure.error`에 담는다(`SaveLevel`과 같다). 실패하면 `out`은 빈다.
    - 노드 종류는 공개 상수 `GraphNodeKindObject`·`GraphNodeKindDeclaredSubobject`(`ObjectGraph.h`)다. `ReadGraphNodeTable` 계약에 "선언 subobject 항목은 outer ≥ 1(아니면 `CorruptData`)"을 적고 시험한다. 소유 노드 번호를 쓰는 곳은 범위를 한 번 더 본다.
    - `ValidatePrefabNodeInfo`는 종류 0 노드의 NodeGuid를 registry 없이 대조할 수 없다. Actor 행을 맞바꿔도 통과하므로 본문 Actor entityGuid 대조는 PF2d 해석이 Commit 뒤에 한다. 소유 노드 NodeGuid가 0이면 파생 대조가 먼저라 `PrefabNodeTableMismatch`다.
    - 원형 밖 weak·이벤트 바인딩 거부는 **살아 있는 대상**에 대한 것이다. 이미 죽은 대상은 graph 계약대로 null이다.

**에셋 hook**(`PrefabEditor` 모듈 `RegisterPrefabAssetHooks` — 편집기·쿠커가 부른다. 편집기 기능이라 Developer 모듈에 둔다 — 레벨의 `LevelAssetsEditor`와 같다):

- `valueGraphRepresentative = true`(LP3a — `PrefabAsset` 패키지 안을 가리키는 형식 없는 Soft 값 거부가 레벨과 같이 걸린다).
- 태그 hook: `bodyTypes` 행마다 `Prefab.BodyType` = 타입 Guid 표준 문자열 태그(LP 4.1절 `Level.BodyType`과 같은 꼴 — PF8 cookKey 입력. 지금 넣어 PF8 때 재색인이 없게 한다).
- 복제 hook(`duplicate`): 본문 Soft 값이 원본 자신을 가리키면 사본 id로 바꾼다(`WorldBodySoftRewrite` — LP 4.2절과 같다). 사본의 본문 bulk만 바꾼다(`AssetDuplicateSink::ReplaceBulk` — 복제 hook은 대표 객체의 칸을 바꿀 수 없다). 나머지 칸은 원본 그대로 맞다: 의존 표는 자기 대상을 넣지 않으므로 바뀌지 않고, `contentRevision`은 자기 참조를 표지로 바꾼 본문의 해시라 사본에서도 같다. NodeGuid는 바꾸지 않는다(주소는 원형마다라 겹쳐도 문제가 없다). 순서:
  1. 본문을 정책 없는 임시 Registry에 해석한다(모든 root, 바인딩은 `keepUnresolvedEventBindings`). Component NodeGuid는 원본 nodeInfo에서 찾는다(Stage 노드 handle → 노드 번호 색인).
  2. `ComputePrefabNormalizedRevision(self = 원본, expected = 원본 nodeInfo)`로 **불변식을 직접 확인한다**. 자기 참조가 없으면 사본 본문은 원본 byte 그대로라 bulk를 바꾸지 않고 끝낸다(저장 뒤 클래스 기본값이 바뀌어도 복제된다). 자기 참조가 있는데 정규화 해시가 원본 `contentRevision`과 다르면(저장 뒤 graph writer·codec·클래스 배치·기본값이 바뀌어 같은 값이 다른 byte가 된다 — 사본 `contentRevision`이 본문과 어긋난다) `Unsupported`와 Error 로그("save it again before duplicating it")로 끝낸다.
  3. 같으면 `{원본 → 사본}`으로 다시 인코딩해 사본 bulk를 바꾼다. 실패는 단계 이름과 오류 코드를 Error 로그로 남긴다(sink는 오류만 받는다).
- 쿠킹 처리기는 PF8 전까지 `Unsupported`와 Error 로그(`Prefab cooking requires PF8 flattening`)로 실패한다 — 편집 본문을 그대로 쿠킹 패키지에 담지 않는다(조용한 대체 없음).

**편집기 저장**(`PrefabEditor` 모듈, Developer — 의존 Prefab·AssetDatabase·WorldBodyEditor):

```cpp
Result<PrefabSaveResult> SavePrefab(Allocator&, EditorPackageSet&, const AssetDatabaseLock&, World& world,
                                    Span<const ObjectHandle> roots, const PrefabNodeGuids&,
                                    AssetId asset, AssetDiagnostic* failure = nullptr) noexcept;
```

- 순서는 `SaveLevel`과 같다: set에 색인·hook 표 없음 `InvalidArgument` → 패키지 열기(열려 있지 않으면 — 열기 오류 그대로) → 대표 타입이 `PrefabAsset`이 아님 `TypeMismatch` → 읽기 전용 패키지 `NewerVersion`(`LevelEditing.cpp:188-196`과 같다) → `World::IsSettled` 거짓 `Busy` → roots가 world의 Actor이고 모두 같은 Level 소속인지(아니면 `InvalidArgument`·`PrefabUnsaveableNode`) → `EncodePrefabBody` → `ValidatePrefabNodeInfo`(자기 검사) → `ClassifyWorldBodyDependencies`(규칙 `{softRepresentatives 비움, editorOnlyIgnored = LevelAsset, self = asset}`) → `contentRevision`(본문 Soft 쓰임에 `asset`이 있으면 표지로 바꿔 다시 인코딩한 byte로) → `StageBulk` → 칸 쓰기(실패하면 옛 값으로 되돌림) → 패키지 저장. 레벨 저장 검증(LP 6.4절)은 부르지 않는다 — 프리팹 경계 규칙은 인코딩이 본다.
- 실패 원자성: 칸 쓰기 전 실패는 패키지 객체를 바꾸지 않는다. 칸 쓰기 뒤 디스크 저장이 실패하면 메모리의 에셋 객체는 새 값이고 dirty로 남는다(레벨 저장과 같다).
- 편집 World는 PF3 전에는 시험이 만든 World다(편집 열기는 PF3).
- **구현에서 정한 점(PF2c3·PF2c4)**:
  - 새 프리팹 패키지는 `EditorPackageSet::Create(path, PrefabAsset 타입, id)`로 만든다(빈 대표 에셋 — 첫 `SavePrefab`이 본문을 쓴다). 레벨의 `NewLevelAsset` 같은 팩토리는 편집 열기(PF3) 때 더한다.
  - Level 소속 검사는 이 World의 Actor인 root끼리만 본다(`World::GetActorLevel`이 실패하는 root — null·다른 Registry·Component·죽은 handle — 는 건너뛰고 인코딩 입력 검사가 그 코드로 거부한다). 단 `GetActorLevel`이 실패했는데 World Registry의 Actor 타입이면(바깥 생성 허가로 만들고 장부 등록 전) 이 World의 Actor가 아니므로 `InvalidArgument`·`PrefabUnsaveableNode`와 Error 로그다.
  - `PrefabSaveResult`는 `objects`·`roots`·`missingReferences`·`selfReference`다. 분류 규칙은 `PrefabReferenceRules(asset)`(공개)이다. EditorOnly 쓰임만 있는 레벨 대상은 의존이 아니다(레벨 메시 묶음의 원본 레벨 — [16.43.2절](35-Pf9cMeshBatch.ko.md) MB1).
  - Required Soft 대상 없음은 `ClassifyWorldBodyReferences`대로 `NotFound`·`MissingDependency`다.
  - 쿠킹 거부 처리기는 `PrefabEditor` `PrefabCookProcessor`(`PrefabCookProcessorId`)·`RegisterPrefabCookProcessor`다. 제품 hook 묶음(`ProductAssetHooks`)이 Prefab hook을, 제품 쿠킹 처리기 묶음(`ProductCookProcessors`)이 이 처리기를 등록한다 — 등록하지 않으면 기본 처리기가 편집 본문을 그대로 쿠킹한다(조용한 대체).
  - 2차 리뷰 반영:
    - 정규화 절차는 `ComputePrefabNormalizedRevision`(`Prefab/PrefabBody.h`) 하나다. `SavePrefab`은 자기 참조가 있을 때 이것을 부르고(기대 nodeInfo = 처음 인코딩의 nodeInfo), 복제가 같은 함수로 불변식을 확인한다. 공용 `SameTables` 대리 검사는 지웠다.
    - `contentRevision`은 저장 byte의 해시가 아니다. 본문 무결성 확인에 쓰려면 정규화해야 한다. 원본과 사본이 다른 본문으로 같은 `contentRevision`을 가지므로, `contentRevision`으로 파생 데이터를 묶는 쪽(PF8 cookKey, 공유 캐시)은 AssetId도 함께 넣는다. PF2d 캐시 키는 (AssetId, `resolvedRevision`)이라 이미 그렇다.
    - 표지 정규화는 "복제 hook은 bulk만 바꾼다"는 sink 제약 아래의 결정이다. 정공법(sink에 사본 대표 객체의 칸 쓰기를 더함)은 AssetDatabase 몫이고, 그때 사본의 `contentRevision`을 다시 세는 방식으로 바꿀 수 있다.
    - **알려진 한계**: ID 수정(`FixDuplicateId`)은 복제 hook을 부르지 않는다(`AssetTypeHooks.h`). 그래서 자기 참조가 있는 프리팹의 id를 바꾸면 본문 자기 참조와 정규화가 옛 id에 남는다. 레벨도 같은 문제다(Entity ID). AssetDatabase 후속(ID 수정이 복제 hook 또는 같은 계약의 hook을 부름)으로 기록한다. 그 전에는 id를 바꾼 뒤 다시 저장하면 맞아진다.
    - `contentRevision` 시험에 고정 입력의 기대 해시(golden) 하나를 더해 형식과 해시 알고리즘을 함께 고정한다.
  - 시험 이름: `SavePrefab`의 다른 Level 몫은 `PrefabAsset_SaveRejectsRootsInDifferentLevels`, 이벤트 바인딩·패키지 바뀜 없음은 `PrefabAsset_SaveRejectsExternalEventBinding`(fixture `PrefabEventComponent`), 의존 분류 fixture는 `PrefabSoftActor`(plain·LazyLoad·EditorOnly·Required Soft 필드)다. `PrefabAsset_NodeInfoMaxElementsMatchesLimit`은 `nodeInfo`의 리플렉션 `MaxElements` 리터럴이 `MaxPrefabNodes`와 같은지 본다(PF8c3부터는 `MaxPrefabCookedNodes`와 쿠킹 칸 한도 전부 — 30장 16.38.1절 E6. 편집기 본문 4096 한도는 `ValidatePrefabComposition`이 본다).

### 11.5 `resolvedRevision`과 해석된 원형(PF2d)

- `resolvedRevision` = 해시(도메인 `"Rocks.Prefab.Resolved.v1"` 길이 접두 + byte, 구성 byte(Editor 0·Cooked 1), `contentRevision` 32 byte, **기준 자리**(있음 1 byte — PF2는 0, PF6이 기준의 `resolvedRevision`을 잇는다), **중첩 수**(u32 LE — PF2는 0), 본문 타입 수(u32 LE)와 TypeId 정렬 목록의 (TypeId 16 byte, 현재 스키마 버전 u32 LE, 현재 클래스 기본값 지문 32 byte, 선언 subobject 기본값 지문 수 u32 LE + 지문들))이다. 지문은 `WorldTypeFingerprints`(현재 등록)다 — 코드 기본값이 바뀌면 바뀌어야 한다(3.6절). 기준·중첩 자리를 지금 0으로 두어 PF6이 형식을 바꾸지 않게 한다(PF5 `baseRevision`이 PF6에서 한꺼번에 바뀌지 않는다).
- **해석 키**(Game — `AssetManager::With`): `ComputePrefabResolvedRevision(types, configuration, const PrefabAsset&)` — 본문 byte 없이 `contentRevision`·`bodyTypes`·`bodySubobjects`로 1단계 판정(아래)과 `resolvedRevision`을 구한다. 캐시 조회는 이 키로 하므로 적중하면 본문을 복사하지 않는다(3.9절 spawn 경로 비용 — 1만 회 spawn이 본문을 매번 복사하지 않는다).
- **해석 입력**(Game — 캐시에 없을 때만): `CopyPrefabArchetypeInput(const Package&, const PrefabAsset&, AssetId, AssetDiagnostic*)` — `Package::BulkBytes(body)`·nodeInfo·bodyTypes·bodySubobjects·objectCount 복사, `contentRevision`, 키. 편집기 패키지의 `BulkBytes`는 저장소에서 지연 읽기를 하므로 `CorruptPackage`·`ExternalModification`이 날 수 있고 진단은 인자로 낸다.
- **해석**(어느 스레드 — 입력 byte와 TypeRegistry만 쓴다): `ResolvePrefabArchetype(Allocator&, TypeRegistry&, ClassDefaultsConfiguration, PrefabArchetypeInput&&) → Result<SharedPtr<const PrefabArchetype>>`. 하는 일:
  1. `CheckWorldBodyTables`(11.2절 — 정렬·중복 `CorruptData`, 미등록 `NotFound`, 낮은 스키마 `Unsupported`, Cooked는 높은 스키마·지문 다름 `Unsupported`·`UnsupportedVersion`, Editor는 지문 다름이면 Warning과 계속, 높은 스키마는 `Unsupported`·`NewerVersion` — 해석된 원형은 spawn용이라 읽기 전용 열기가 없다).
  2. `ReadGraphNodeTable`로 NodeTable을 읽고 `objectCount`와 대조(다르면 `CorruptData`·`PrefabNodeTableMismatch`), `ValidatePrefabNodeInfo`.
  3. 본문 타입 TypeLease 획득, `resolvedRevision` 계산, NodeGuid → 노드 번호 색인(`HashMap`), root 노드 번호 목록(outer 0인 노드).
- `PrefabArchetype`(불변 공유): AssetId, `resolvedRevision`, 부분 그래프 목록(PF2는 하나 — body byte), 노드 정보, 노드 색인, root 목록, TypeLease 목록. **에셋 lease를 쥐지 않는다**(3.9절).
- **캐시** `PrefabArchetypeCache`(Game 스레드 — 만든 쪽이 소유한다). 생성자는 둘이다: `PrefabArchetypeCache(Allocator&, AssetManager&)`(게임 — Discard 관찰자를 등록하고 AssetManager보다 먼저 없앤다), `PrefabArchetypeCache(Allocator&)`(편집기 — EditorPackageSet에는 AssetManager가 없어 관찰자 없이 아래 "AssetId마다 한 항목" 규칙과 명시 `Forget(AssetId)`로 정리한다):
  - `Find(AssetId, resolvedRevision)`, `Insert`. 같은 AssetId에 다른 revision 항목을 넣으면 옛 항목을 버린다 — AssetId마다 항목 하나다. 편집기(EditorPackageSet — Discard 통지 없음)에서 저장마다 옛 revision이 쌓이지 않는다.
  - 실패 기억: `resolvedRevision`을 구한 **뒤**의 실패(1단계 판정 중 지문 다름 등 키를 구한 뒤의 판정, 2·3단계)만 (AssetId, resolvedRevision) 키로 기억한다(할당 실패와 환경이 원인인 `WrongContext`·`Busy`는 기억하지 않는다 — 3.11절). 키를 구하기 전의 실패(미등록 타입 `NotFound`, 지문 계산 실패)는 기억하지 않는다 — 타입 등록이 바뀌면 다시 시도해야 한다.
  - 생성 때 AssetManager Discard 관찰자를 등록하고 소멸 때 해제한다. 통지가 그 AssetId를 보고하면 그 항목과 실패 기억을 버린다. 캐시 밖에서 `SharedPtr`을 쥔 쪽(진행 중 spawn)은 그대로 쓴다.
- 조회 길(PF3이 쓴다): `GetPrefabArchetype(cache, types, configuration, package, asset, id, AssetDiagnostic*)` 한 함수(Game 전용) — 1단계 판정과 `resolvedRevision` 계산 → 캐시 조회 → 없으면 입력 복사와 2·3단계를 그 자리에서 하고 넣는다.
- **PF5로 넘기는 것**: 레벨에서 고른 Actor로 프리팹을 만들면(Actor NodeGuid = 그 `entityGuid`) 레벨에 남은 배치 인스턴스의 Actor는 파생 ID를 받는다. 레벨 쪽에서 그 Actor를 가리키던 `SoftEntityId` 값을 파생 ID로 다시 매기는 규칙은 PF5가 정한다.
- **PF2d 단계**: d1 `resolvedRevision`·`ResolvePrefabArchetype`·`PrefabArchetype`, d2 편집기 형태 캐시(`PrefabArchetypeCache(Allocator&)`)·`GetPrefabArchetype`, d3 AssetManager Discard 통지(11.6절)·게임 형태 캐시 생성자·AS 11.7절 개정.
- **d1·d2 구현 반영**(위 문단과 다른 점):
  - 키 함수는 `ComputePrefabResolvedRevision(Allocator&, TypeRegistry&, ClassDefaultsConfiguration, const PrefabResolveKeyInput&)`다. 입력은 `PrefabAsset`의 bulk 밖 칸(`contentRevision`·`objectCount`·`bodyTypes`·`bodySubobjects` — `MakePrefabResolveKeyInput(asset)`)이라 적중 길이 본문을 읽지 않는다. 타입 순서는 `bodyTypes` 순서다(정렬은 표 판정이 확인한다 — 어긋난 표는 다른 키가 되지만 1단계에서 실패한다).
  - **키 형식(리뷰 반영 — 위 첫 문단을 고친다)**: 해석 결과를 정하는 입력을 모두 담는다. 본문·노드 정보는 `contentRevision`으로, 표 판정 입력은 저장 표와 지금 등록으로 담는다. 그래서 같은 키는 같은 해석 결과다. 형식: 도메인, 구성 byte, `contentRevision`, 기준 자리, 중첩 수, **`objectCount` u32 LE**, 본문 타입 수, 타입마다 (TypeId, **저장 스키마 버전 u32 LE, 저장 클래스 기본값 지문 32 byte**, 현재 스키마 버전, 현재 클래스 기본값 지문, 현재 subobject 지문 수 + 지문들), **subobject 행 수 u32 LE, 행마다 (소유 TypeId, SubobjectGuid, 저장 기본값 지문)**. 처음 형식(지금 등록만)에서는 Editor가 Warning과 계속한 원형이 남았다. 아무것도 고치지 않고 다시 저장하면 body·nodeInfo byte가 같아 `contentRevision`이 그대로이고 저장 지문만 새 값이 되는데, 키가 같아 낡은 원형(`ChangedDefaults`)이나 기억한 실패를 계속 돌려줬다.
  - subobject 행의 소유 타입이 `bodyTypes`에 없으면 키 계산이 등록됐는지 본다(미등록은 키 전 실패 `NotFound` — 3.11절 "미등록은 기억하지 않는다").
  - 키 함수는 표 판정을 하지 않는다. 1단계 판정은 `ResolvePrefabArchetype`이 한다. 그 실패(지문 다름·높은 스키마 등)는 키를 구한 뒤라 기억한다 — 위 "키를 구한 뒤의 판정" 규칙과 같은 결과다. 키 전 실패는 키 계산의 실패(미등록 타입 `NotFound`, 지문 계산 실패)뿐이다.
  - 키는 조회하는 쪽이 한 번 구해 입력(`PrefabArchetypeInput::resolvedRevision`)에 담는다. 해석은 다시 세지 않는다(3단계의 "계산"을 뺀다). 그래서 `CopyPrefabArchetypeInput`은 키 인자를 받는다.
  - `PrefabArchetype`은 spawn이 WorldBody 해석에 넘길 `BodyTypes`·`BodySubobjects`, 구성(`Configuration`), Editor 지문 다름 표지(`ChangedDefaults` — Warning과 계속한 원형)를 더 담는다. 노드 찾기는 `FindNode(NodeGuid) → 노드 번호`(없으면 `NotFound`)다.
  - 캐시 API: `Find(AssetId, revision)`(성공 항목만), `FindFailure(AssetId, revision, AssetDiagnosticCode*)`, `Insert(SharedPtr)`(null `InvalidArgument`), `RememberFailure`(오류 None `InvalidArgument`, `OutOfMemory`는 기억하지 않고 성공), `Forget(AssetId)`, `Clear()`, `Size()`. `GetPrefabArchetype`은 실패 진단의 `asset`을 채운다. 입력 복사 실패(지연 읽기·빈 bulk 참조)는 기억하지 않는다. 처음 적은 시그니처와 다른 점: `GetPrefabArchetype`·`ResolvePrefabArchetype`은 `Allocator&`(원형 메모리)를 받고, `ResolvePrefabArchetype`은 `AssetDiagnostic*`도 받는다.
  - 진단(리뷰 반영): `GetPrefabArchetype`은 진단을 언제나 지역으로 받아 기억하고 끝에 호출자에게 복사한다 — 첫 호출이 진단을 넘기지 않아도 기억한 진단 코드가 같다. 기억은 오류와 진단 코드만 담는다(`detail`·`section`·`related`는 첫 실패에만 있다). 실패를 기억하는 할당이 실패하면 Warning 로그를 남기고 해석 오류를 그대로 돌려준다(반환 오류와 진단이 어긋나지 않는다 — 기억은 최적화다).
  - 해석 보강(리뷰 반영): NodeTable 읽기 오류는 코드를 그대로 둔다(형식 `Unsupported`·한도 `CapacityExceeded`·손상 `CorruptData` — `ValidatePrefabNodeInfo`와 같다)·Error 로그. 원형이 만든 노드(종류 0)의 타입은 `bodyTypes`에 있어야 한다(없으면 `CorruptData`·`PrefabNodeTableMismatch` — 표 판정·타입 lease·키가 그 타입을 덮지 않으면 spawn마다 실패한다).
  - 캐시 수명 조건(헤더에도 적는다): 원형은 본문 TypeLease를 쥐므로 그 타입 등록 해제·TypeRegistry 종료 전에 `Clear`하거나 캐시를 없앤다. 원형 allocator는 캐시와 밖에서 쥔 원형보다 오래 산다. 캐시 하나는 구성 하나에만 쓴다.
  - **d3 게임 형태**: 생성자는 실패를 돌려줄 수 없으므로(관찰자 상한·Shutdown 뒤) 위 두 생성자 대신 `PrefabArchetypeCache(Allocator&)` 하나와 `AttachDiscardObserver(AssetManager&) → Result<void>`(AddDiscardObserver 오류 그대로, 이미 걸었으면 `AlreadyExists`)·`DetachDiscardObserver()`로 한다. 소멸이 걸린 관찰자를 해제한다. AssetManager보다 먼저 없앤다(Shutdown 뒤 해제는 무동작 성공이라 Shutdown 뒤 소멸도 된다). AssetManager callback·관찰자 안에서 소멸·Detach하면 해제가 `WrongContext`라 관찰자가 남는다 — 계약 위반이라 `platform::Fatal`이다. 통지는 받은 AssetId마다 `Forget`한다.
  - `PrefabRevision_ResolvedChangesWithContentAndTypeFingerprint`는 지금 등록을 프로세스 안에서 바꿀 수 없어서, 시험이 지금 등록의 지문으로 형식을 다시 세어 키와 같은지 보고, 형식의 각 자리(스키마 버전·클래스 기본값·subobject 기본값)를 바꾸면 값이 달라지는지 본다. 저장 지문(`bodyTypes` 행)을 바꿔도 키가 그대로인지도 본다.

### 11.6 AssetManager Discard 통지(PF2d)

- `AssetManager::AddDiscardObserver(void (*observer)(Span<const AssetId> assets, void* user) noexcept, void* user) → Result<AssetDiscardObserverId>`, `RemoveDiscardObserver(AssetDiscardObserverId) → Result<void>`.
- **언제**: Pump가 상주 단위를 Discard할 때(11.7절 3 — `discardedPackages`를 세는 자리) 그 단위의 구성 AssetId 목록으로 한 번 부른다(단위 표를 다 돈 뒤 모아서 — AS 11.7절 15). Game 스레드, Pump 안이다. Shutdown은 통지하지 않는다(관찰자는 Shutdown 전에 해제하고, Shutdown 뒤 `Remove`는 아무것도 하지 않고 성공한다).
- **계약**: 관찰자 실행은 기존 콜백 표지(`inCallback`)를 켠다 — OnReady 콜백과 같은 문맥이라 Pump·LoadBlocking·Shutdown·등록·해제는 `WrongContext`이고 요청은 된다(PF2d3 구현 반영 — 처음 문구 "요청·lease도 WrongContext"는 OnReady 콜백 규칙과 달랐다). Pump 밖에서 등록·해제한다. 관찰자 수 상한 `MaxAssetDiscardObservers`(64 — 넘으면 `CapacityExceeded`), 없는 id 해제는 `NotFound`.
- AS 11.7절에 이 통지를 적는다(AS 개정).

### 11.7 진단

`AssetDiagnosticCode` 끝(지금 마지막 `SoundGraphNoFinish` 뒤)에 붙인다: `PrefabNodeTableMismatch`, `PrefabDuplicateNodeGuid`, `PrefabUnsaveableNode`, `PrefabExternalReference`, `PrefabNodeLimit`. 다섯 다 오류다(`AssetDiagnosticIsWarning` 거짓). 이름 표(PackageReader·AssetEditCommandlet)와 AS 4.6절 표에 등록한다. 나머지 3.11절 진단은 그것을 내는 단계가 더한다. 로그 문구는 영어다.

### 11.8 단계와 시험

| 단계 | 내용 | 시험 |
|---|---|---|
| PF2a | `WorldBody` 모듈 이동·이름 바꾸기, `CheckWorldBodyTables`, `CommitWorldBody` root 목록, `EncodeWorldBody` 공통부(노드 정책 인자), `WorldBodyEditor`(`ClassifyWorldBodyDependencies`·`ReplaceReferenceArray`) | 기존 Level·LevelBody·LevelEditing·LevelLoader·LevelCook 시험 그대로 통과(이름만 바뀜), LevelBench 결과 같음, `WorldBody_CommitMultipleRoots`, `WorldBody_CommitRejectsBadRootNodes`(범위 밖·중복·Outer 있음·건너뛴 노드·out 길이) |
| PF2b | `skippedFlags` | `FieldDecode_SkippedFlagsKeepBaseline`(필드·struct 멤버·배열 원소·이벤트 바인딩, Required 제외), `FieldDecode_SkippedFlagsOverlapRejected`(excluded·include), `FieldDecode_SkippedValueStillValidated`(손상 byte·범위 밖 참조 거부), `FieldDecode_SkippedReferenceIsNotAnEdge` |
| PF2c | `ReadGraphNodeTable`, `Prefab` 모듈·`PrefabAsset`·인코딩·노드 정보·`contentRevision`·hook(표지·태그·복제·쿠킹 거부), `PrefabEditor` `SavePrefab`, 진단 다섯 | `Graph_ReadNodeTableMatchesStage`·`Graph_ReadNodeTableRejectsCorrupt`, `PrefabAsset_RoundTripNodesAndBody`(저장 → 패키지 다시 열기 → 본문을 새 Registry에 다중 root Commit해 값·subobject·부착 대조), `PrefabAsset_BodyIsDiffAgainstClassRecord`, `PrefabAsset_DuplicateTransientKeptInBodyExcludedAtSpawn`, `PrefabAsset_NodeInfoMustMatchNodeTable`(길이·순서·종류·SubobjectGuid·파생 NodeGuid·0·중복·objectCount), `PrefabAsset_RejectsUnsaveableNodes`(Transient·Deprecated·Level·LevelScript, 저장 불가 Component도 조용히 null이 아님), `PrefabAsset_NativeDerivedNodesRoundTrip`, `PrefabAsset_RejectsExternalWorldReference`(강한·weak·이벤트 바인딩·밖 `SoftEntityId`·밖의 Transient 클래스 객체 참조가 조용히 null이 되지 않음, 패키지 바뀜 없음), `PrefabAsset_RejectsBadRoots`(빈·null·다른 Registry·중복·Component·Outer, `SavePrefab`의 다른 Level 소속), `PrefabAsset_RootOrderDoesNotChangeBytes`, `PrefabAsset_NodeGuidRules`(Actor entityGuid 0, 콜백 없음·실패 전파, 중복), `PrefabAsset_BodyTablesCarryTypeFingerprints`, `PrefabAsset_NodeLimitIsCapacityExceeded`(4097 노드는 graph 전에, 다른 graph 한도는 다른 진단), `PrefabAsset_ContentRevisionDeterministic`, `PrefabAsset_SaveDependencies`(Hard·EditorOnly·Soft·missing 경고·Required Soft `MissingDependency`·자기 대상 import 없음), `PrefabAsset_SaveRejectsReadOnlyBusyAndWrongType`, `PrefabAsset_RepresentativeRejectsSoftIntoPrefab`, `PrefabAsset_TagsListBodyTypes`, `PrefabAsset_DuplicateRewritesSelfReference`(선언 subobject·더한 Component·원형 안 바인딩·태그·의존 표), `PrefabAsset_DuplicateChecksSavedRevision`(정규화가 저장 값과 다르면 `Unsupported`, 자기 참조 없으면 본문 그대로), `PrefabCook_UnsupportedUntilFlatten` |
| PF2d | Discard 통지, `resolvedRevision`, 해석된 원형·캐시 | `AssetManager_DiscardObserverReportsUnitAssets`(구성 AssetId·등록 순서·관찰자 안 Pump·등록·해제 WrongContext·관찰자 안 요청 성공·null 관찰자·상한·없는 id·Shutdown 무통지·Shutdown 뒤 해제), `PrefabRevision_ResolvedChangesWithContentAndTypeFingerprint`(내용·스키마 버전·클래스 기본값·subobject 기본값·구성), `PrefabArchetype_TableJudgement`(Cooked 지문 다름 UnsupportedVersion·Editor Warning·높은 스키마·미등록), `PrefabArchetypeCache_HoldsNoLeaseAndDropsOnDiscard`(d3 — 원형을 쥔 채 단위가 Discard되고 통지가 그 AssetId 항목·실패 기억만 버림·상주 에셋 항목 유지·Detach 뒤 통지 무시·두 번 Attach `AlreadyExists`), `PrefabArchetypeCache_KeepsOneRevisionPerAsset`(저장 뒤 옛 항목 바꿈·다른 AssetId 유지·쥔 옛 원형 유지·Forget), `PrefabArchetypeCache_RemembersOnlyKeyedFailures`(높은 스키마 기억·진단 없이 첫 호출해도 코드 유지·표를 되돌리면 다른 키로 재해석·미등록 타입 무기억·할당 실패 무기억·잘못된 인자·Clear), `PrefabArchetypeCache_HitDoesNotCopyBody`(bulk 참조를 지워도 적중·복사 실패 무기억), `PrefabArchetypeCache_EditorFormWithoutObserver`(쥔 채 패키지 닫기·Forget·다시 열어 같은 키), `PrefabArchetype_IndexesNodesAndRoots`(NodeGuid 색인·root 목록·World를 닫아도 본문 유지·쥔 동안 타입 등록 해제 `Busy`). `PrefabArchetype_TableJudgement`는 objectCount 다름·NodeGuid 0(`CorruptData`·`PrefabDuplicateNodeGuid`)·subobject 표(Cooked 지문 다름 `UnsupportedVersion`·Editor Warning)·표 정렬 `CorruptData`·종류 0 노드 타입이 표 밖 `CorruptData`·`PrefabNodeTableMismatch`도 본다. 키 시험은 저장 표·objectCount·subobject 행이 키에 들어가는지와 표 밖 subobject 소유 타입 미등록 `NotFound`도 본다. 할당 실패 allocator로 조회 길을 지나는 시험은 없다(`RememberFailure(OutOfMemory)` 직접 호출로 본다). 캐시 시험은 편집기 패키지가 필요해 `PrefabEditor` 시험에 둔다 |

- 5.3절 PF2 시험 이름 가운데 `PrefabAsset_SummaryCarriesBodyTypeFingerprints`는 `PrefabAsset_BodyTablesCarryTypeFingerprints`로(Summary 행이 아니라 본문 표 — LP-D2), `PrefabAsset_RejectsUnsaveableAndNativeDerivedNodes`는 `RejectsUnsaveableNodes`와 `NativeDerivedNodesRoundTrip`으로, `PrefabRevision_ResolvedChangesWithBaseNestedAndTypeFingerprint`의 기준·중첩 몫은 PF6 시험으로 옮긴다.
- 단계마다 Debug 빌드·format·policy·바뀐 시험을 돌린다. 새 리플렉션 타입은 `ids add --type`·`--field`로 등록한다. PF2a는 rocks-e8(레벨 패키지 World 몫)에게 이름 바뀜을 알린다.

### 11.9 앞 절과 달라진 점

- **native 파생 노드**(3.9·3.11절): "native 파생은 원형 본문에 저장할 수 없다"를 고친다. 레벨 패키지 LP1이 native 파생을 리플렉션 조상 배치로 저장하게 했으므로(LP 3.6절 — LP-D7) 프리팹도 같다. 기본값 레코드가 없어 전체 Record로 저장되고, GC 클러스터 조건(`completeFieldLayout`)을 만족하지 못해 Level 클러스터에 들어가지 못한다(LP 3.6절 GC 행과 같다).
- **본문 위치**(3.6절 "Bulk entry로 옮길지는 PF2에서", `body` = graph v2 바이트 값): 패키지 안 bulk로 정했다(P2-D2 — 배열 원소 상한).
- **revision 해시**(3.6절 SHA-256): Core `ContentHash`(BLAKE3)이고 형식은 11.4·11.5절이다.
- **공용 칸**(3.6절 "공용 struct로 묶을지는 LP2가 정한다"): 칸 struct(`WorldBodyType`·`WorldBodySubobject`)와 해석 단계는 공용 모듈이고 대표 에셋은 각자 칸을 둔다(P2-D1).
- **단계 경계**(5.2절): `Prefab` 모듈 신설과 다중 root Commit을 PF3에서 PF2로 당겼다. PF2 행의 "Summary `ClassDefaults` 본문 타입 행·Hard 의존을 내주는 저장 hook"은 LP-D2 칸 방식(`bodyTypes`·의존 표)으로 바뀌었다. Runtime 출처 노드 거부(3.3절 10항)는 PF5다(10.5절).
- **NodeGuid 출처**(3.4절 "prefab 편집기가 노드를 만들 때 무작위 발급"): Actor 노드는 그 `entityGuid`가 NodeGuid다(편집 World의 Actor는 이미 영속 entity ID를 갖는다). Component 노드만 편집 세션이 기억한다.
- **PF2에 없는 칸**: `base`·`overrides`·`crossReferences`는 PF4·PF6에서 더한다(11.1절).

### 11.10 개정 기록

- 개정 11(2026-12-07): PF2d 리뷰 반영·d3 — 키에 저장 표·subobject 행·objectCount(같은 키 = 같은 해석 결과), 표 밖 subobject 소유 타입 키 전 확인, 지역 진단으로 기억, 기억 할당 실패는 Warning, NodeTable 읽기 오류 코드 유지·종류 0 노드 타입 확인, `Clear`·수명 조건, 게임 형태는 `AttachDiscardObserver`, Discard 통지 계약을 OnReady callback과 같게(요청 허용·단위 표를 다 돈 뒤 통지 — AS 11.7절 15).
- 개정 10(2026-12-07): PF2d1·d2 구현 반영 — d1·d2·d3 단계 나눔, 키 함수 인자(`bodySubobjects` 없음)·표 판정은 해석이·키는 입력에 담음, 원형 추가 칸(타입 표·구성·`ChangedDefaults`), 캐시 API, 키 시험 방식, 시험 세부. 2차 리뷰 반영 뒤 발견: Core 수집 규칙상 `softUses`는 치환 뒤 값이라 정규화의 자기 참조 판정은 표지(`PrefabSelfReference`)로 한다.
- 개정 9(2026-12-07): PF2c 2차 리뷰 반영 — 정규화 함수 `ComputePrefabNormalizedRevision` 공용화(콜백 결정성 확인), 복제가 정규화 해시로 불변식을 직접 확인·자기 참조 없으면 본문 그대로·실패 원인 로그, hook을 `PrefabEditor`로 옮김, 장부에 없는 Actor root 거부, 입력 검사 handle 순서 문구 정정, `contentRevision`의 AssetId 동반·sink 제약·ID 수정 한계 기록, golden 해시·복제 시험 보강.
- 개정 8(2026-12-07): PF2c 구현 반영 — `contentRevision`은 자기 참조를 `PrefabSelfReference`로 바꾼 본문의 해시(복제 hook은 본문 bulk만 바꾼다), 입력 검사 범주 순서·roots 수 한도·root 아닌 Actor 노드 규칙·실패 때 진단과 out, 노드 종류 공개 상수, `SavePrefab` 순서의 분류 규칙·`contentRevision` 단계, PF2c3·PF2c4 구현 결정, AS 4.6절 진단 등록.

- 개정 7(2026-12-07): 첫 작성. 교차 검증 1차(필수 4·권장 10·시험 빈틈·참고 4) 반영 — 노드 집합을 Include에서 `CollectInners` + Admit 전부 거부로(Include는 Admit hook을 부르지 않고 경계 밖을 끌어온다), 본문을 값 칸에서 패키지 안 bulk로(배열 원소 상한), registry 없는 `ReadGraphNodeTable`, 의존 칸 쓰기를 경로 쓰기에서 저장 칸 콜백·`ReplaceReferenceArray`로, roots 입력 검사·정규 순서, Actor NodeGuid = `entityGuid`·밖 `SoftEntityId` 거부, 해시 byte 형식과 기준·중첩 자리, Discard 관찰자 `WrongContext`·Shutdown 규칙, 캐시 AssetId당 한 항목·키 뒤 실패만 기억, 해석의 표 판정(`CheckWorldBodyTables`), Commit root 번호 오류, codec 상한 인자, `skippedFlags` 겹침·간선·이벤트, `Prefab.BodyType` 태그·복제 hook, 클래스 기본값 Soft 의존은 레벨과 공통 후속, 시험 보강. 교차 검증 2차(필수 2·권장 4·참고 4) 반영 — 집합 밖 저장 불가 대상이 null로 빠지지 않게 `UnsaveablePolicy::Keep`, 해시의 Guid byte는 `GuidBytes`, 캐시 키를 본문 복사 없이 먼저 구함, Level 소속 검사는 `SavePrefab`으로, 편집기용 관찰자 없는 캐시, 종류 1 노드의 `type` 0, `CollectInners`와 Include 차이·`BulkBytes` 진단·PF5 entity 규칙 기록.
