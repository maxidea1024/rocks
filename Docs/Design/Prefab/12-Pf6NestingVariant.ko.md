# prefab 설계 — PF6 중첩·variant 구현 명세

[목차](README.ko.md)

## 15. PF6 구현 명세

기준일 2026-12-10(개정 2 — 설계 교차검증 반영: 펼치기를 세 단계(층 Stage → 안쪽부터 적용·다시 매기기 → 끝 검사)로, Required 자리 행 거부, 추가 중첩 층 분리, 걷기 메모의 높이·노드 추정, 지운 노드 SoftEntityId 비우기, `NodeEntity` 자리 목록·레벨 복제, worker 계약, 키 메모, 깊이 정의, 저장 때 shear 검사 — 15.11절). 5.2절 PF6 행과 3.4절(주소)·3.6절(`base`·`overrides`·`crossReferences`)·3.8절(중첩·variant·우선순위·순환·한도)·3.12절(해석 입력 복사·worker 해석)을 구현 단위로 내린다. 3장·4장·11–14장과 다르면 이 장이 정본이다(15.10절). 근거 코드는 2026-12-10 `feature/engine-runtime`(37e2ab1e1)이다. 단계마다 세부는 착수 때 이 장에 먼저 쓴다.

### 15.1 범위

- 들어가는 것: `PrefabAsset`의 `base`·`overrides`·`nested`·`crossReferences` 칸과 `contentRevision`·해석 키 형식, 중첩 노드 주소(경로)와 파생 Entity ID, override 집합의 주소 경로·추가 중첩 인스턴스, 해석 입력 모으기(Game — 순환·깊이·노드 수 점진 검사)와 펼치기(worker — 우선순위), 펼친 원형으로 spawn·수집·노드 조회, 편집기 저장·열기(중첩 인스턴스·variant), 진단 다섯.
- 빠지는 것: 전파·제자리 갱신·Apply to source·Make variant·Unpack(PF7), 쿠킹 평탄화와 **4096 노드를 넘는 펼침의 부분 그래프 분할**(PF8 — P6-D6), 실행 중 spawn·레벨 배치 override가 중첩 인스턴스를 더하기(P6-D8), 중첩 인스턴스 안 노드에서 바깥 노드를 가리키는 객체 참조(P6-D9).

### 15.2 결정

- **P6-D1 중첩 인스턴스는 본문 노드가 아니라 배치 기록이다**: `PrefabAsset.nested`는 `Array<PrefabPlacement>`(14.7절 형식 그대로)이고 `instanceGuid`가 그 중첩 노드의 NodeGuid, `transform`이 바깥 prefab 공간 원점, `overrides`가 중첩 prefab 기준 override, `baseRevision`이 저장 때 중첩 prefab의 해석 키다(PF7 전파 판정 — PF6은 쓰지 않는다). graph v2에는 "아무 객체도 만들지 않는 자리 노드"가 없고(OF 5.1절), 편집 World에서 중첩 인스턴스는 바깥 본문과 섞이지 않는 **추적 인스턴스**로 펼쳐진다 — 레벨 배치(PF5e)와 같은 구조라 저장(`CapturePrefabPlacement`)·열기(`SpawnPrefabPlacement`)·복제 다시 매기기를 그대로 쓴다. UE도 Level Instance 중첩을 "World 에셋 안의 LI 액터"(배치)로 저장한다(2.5절). 그래서 3.1절 `PrefabNodeInfo`의 "노드 종류: 중첩 인스턴스"와 11.4절의 종류 2 자리는 두지 않는다(`PrefabNodeKind` 주석을 지운다).
- **P6-D2 해석은 펼쳐서 다시 인코딩한다**: 기준 사슬·중첩이 있는 prefab의 해석된 원형은 해석이 **임시 Registry**(정책 없음 — 복제 hook과 같다, 11.4절)에 안쪽 원형을 staged로 만들고 override를 적용한 뒤 하나의 graph로 다시 인코딩한 **펼친 본문**이다. spawn은 지금처럼 본문 하나를 해석한다(3.9절 "spawn 경로에서 사슬 해석·원형 비교를 하지 않는다"). 우선순위(3.8절)는 적용 순서가 정한다: 안쪽 원형 → 그 variant 사슬(기준부터) → 바깥이 중첩 노드에 둔 override → … → 레벨 배치 override(spawn) → spawn 인자. override 적용은 spawn의 PF4 코드(`BuildOverridePlan`·`OverrideApply`)를 그대로 쓴다 — 같은 집합은 spawn과 해석에서 같은 결과다. 쿠킹(PF8)은 같은 펼치기를 Cooked 구성으로 돌려 저장한다(3.6절 "편집기 해석 결과를 Cooked 구성으로 낸 것과 cooked 평탄화 결과는 같은 byte" — 같은 코드라 성립한다). 기준·중첩이 없는 prefab은 펼치지 않고 저장 본문을 그대로 쓴다(지금 길).
- **P6-D3 주소 Entity는 접기다**: 경로 `[N1, …, Nk]`·노드 X의 **주소 Entity** `AddressEntity([], X) = X`, `AddressEntity([N1] + rest, X) = DerivePrefabEntityId(N1, AddressEntity(rest, X))`. 인스턴스 I에서 그 노드의 Entity ID는 `DerivePrefabEntityId(I, AddressEntity(경로, X))`다. 그래서 `DerivePrefabEntityId`의 byte 형식(12.4절 — 경로 원소 수 0)은 바뀌지 않고, 편집 World에서 중첩 인스턴스를 instanceGuid = N1로 추적 spawn하면 그 Actor Entity가 바로 바깥 기준 주소 Entity다. 레벨 인스턴스 안 유도(14.7절 — `DeriveGuid(LevelInstanceEntityDomain, levelInstanceGuid, 지역 값)`)는 도메인이 다른 바깥 층이라 충돌하지 않는다. 3.4절 "주소는 경로 원소 수 + 각 NodeGuid 16 byte로 쓴다"를 이 접기로 바꾼다(같은 목적 — 서로 다른 주소가 같은 byte열을 만들지 않는다. `DerivePrefabEntityId`의 입력은 고정 폭(16 + 4 + 16 byte)이라 단계마다 경계가 분명하다).
- **P6-D4 펼친 본문 안 `SoftEntityId`·`entityGuid`는 주소 Entity다**: 펼치기는 안쪽 노드의 Actor `entityGuid`와 그것을 가리키는 `SoftEntityId` 값을 주소 Entity로 다시 매긴다(`RemapEntities`). 그래서 spawn의 다시 매기기(`IssueInstanceEntity` = `DerivePrefabEntityId(I, old)`)와 수집의 되돌림(파생 ID → 원형 Actor `entityGuid`)이 바뀌지 않는다. 노드 정보는 주소(경로 번호 + NodeGuid)를 따로 담는다(15.4절).
- **P6-D5 중첩 최상위 root는 인스턴스 최상위 root이고 앵커가 경로 행렬을 곱한다**: 중첩 노드의 `transform`은 바깥 prefab 공간이다(3.10절). 펼친 원형은 root마다 경로를 알고, 추적 spawn은 그 root 앵커를 `M(Tk) × … × M(T1) × 인스턴스 앵커`(행 벡터 — 안쪽이 먼저)로 둔다. root `relativeTransform`은 안쪽 prefab 공간 값 그대로라 원형과 byte로 같다(override 판정이 깨지지 않는다). 추적하지 않는 spawn은 `TryMultiply`를 안쪽부터 차례로 구워 넣고 shear면 지금처럼 `PrefabTransformShear`다. 경로 합성은 World 앵커 항목의 **앵커 frame**(행렬)으로 두고 앵커는 인스턴스 Transform 그대로다(개정 21 — 15.27절 PF6d2): 월드 행렬 = 상대 × frame × 앵커 × 부모 frame이라 추적 spawn은 shear여도 실패하지 않는다.
- **P6-D6 펼친 본문은 graph 하나(4096 노드 이하)다**: 펼친 노드 수가 `MaxPrefabNodes`를 넘으면 해석이 `CapacityExceeded`·`PrefabNodeLimit`와 Error 로그(`... expands to more than 4096 nodes; partial graph splitting arrives with PF8`)로 실패한다. 부분 그래프 분할·그래프 사이 강한 import·weak 행 spawn은 쿠킹 형태(3.6절 D8)와 같은 형식이라 PF8에서 편집기 해석과 함께 넣는다(조용한 대체가 아니라 명시 실패다). `MaxPrefabInstanceNodes`(65536)는 그대로 spawn 묶음 한도다. 노드에는 Component·선언 subobject가 들어가므로 4096은 실제로 Actor 수백 개 규모다.
- **P6-D7 그래프 사이 참조는 본문 행이다**: 바깥 본문 노드의 강한·weak 참조가 중첩 인스턴스의 노드를 가리키면 본문 Record는 null이고 `crossReferences` 행 `{referrer(본문 노드 번호), 경로, 대상 주소}`가 그 자리를 맡는다(14.8절 레벨 행과 같은 생각 — 행의 경로 단계는 World `LevelExpandedReferenceStep`을 쓴다). 펼치기가 바깥 본문을 staged로 만든 뒤 행을 staged 경로 쓰기로 채운다(같은 트랜잭션 — 강한 참조도 된다, D17의 "강한 = import"는 펼친 본문이 graph 하나라 필요 없다). 대상이 펼침에 없으면(중첩 override로 지움) null과 `PrefabReferenceToRemovedNode`다. `SoftEntityId`는 행이 필요 없다 — 값이 주소 Entity라 펼친 본문에서 그대로 맞는다(P6-D4).
- **P6-D8 추가 중첩 인스턴스는 원형 저장물에서만**(개정 144: 레벨 배치 집합은 PF8b2가 해제 — 29장 16.37.3절 B9. 실행 중 추적 아닌 spawn의 거부는 그대로): `PrefabAddedNodeKind::NestedInstance`(추가 노드가 다른 prefab 인스턴스 — 3.8절)는 `PrefabAsset.overrides`(variant)와 `nested[i].overrides`(중첩 노드 override)에서만 받는다 — 해석이 펼친다. 실행 중 spawn·레벨 배치 집합에 있으면 spawn이 `Unsupported`·`PrefabOverridePathInvalid`와 Error 로그(`... add a nested prefab instance; make a variant instead`)다: 그 길은 spawn 중 다른 원형의 lease·해석이 필요해 Game spawn 경로 비용 계약(3.9절)을 깬다. UE Level Instance override도 LI를 더하지 않는다. 편집기는 그런 편집을 variant로 만들게 안내한다(ST).
- **P6-D9 중첩 안에서 바깥으로의 객체 참조는 저장하지 않는다**: 중첩 노드 override의 payload 참조는 중첩 prefab의 주소 표 안만 가리킨다(13.3절). 중첩 노드가 바깥 본문 노드를 강한·weak로 가리키면 수집이 지금처럼 `PrefabExternalReference`로 거부한다. `SoftEntityId`는 된다(값이 바깥 Actor의 주소 Entity라 펼친 본문에서 맞다). UE Level Instance도 안에서 바깥을 하드 참조하지 못한다.
- **P6-D10 해석 입력은 Game에서 모으고 펼치기는 어느 스레드에서나**(3.12절): Game이 사슬을 걸으며 각 `PrefabAsset`의 칸·본문 byte를 한 번씩 복사하고(같은 prefab을 여러 번 쓰면 한 번) 순환·깊이·노드 수를 점진 검사한다. 펼치기는 복사한 byte·TypeRegistry·자기 임시 Registry만 쓴다. 캐시에 이미 있는 안쪽 원형은 복사 대신 그 원형을 넘긴다.

### 15.3 형식(PF6a)

**`PrefabAsset` 칸**(하위호환 없음 — 기존 TestContent prefab은 다시 저장한다):

```cpp
// 기준 prefab이다(variant면 대상, 아니면 null). Hard 의존이다.
ROCKS_PROPERTY(ReadOnly) SoftObjectRef<PrefabAsset> base;
// variant의 기준 대비 차이다(기준 없으면 빈 집합). 추가 노드·추가 중첩 인스턴스는 여기에만 있다.
ROCKS_PROPERTY(ReadOnly) PrefabOverrideSet overrides;
// 본문에 둔 중첩 인스턴스다(instanceGuid = 중첩 NodeGuid — NodeGuid 순). variant는 비어 있다.
ROCKS_PROPERTY(ReadOnly, MaxElements = 4096) Array<PrefabPlacement> nested;
// 본문 노드에서 중첩 노드로 가는 객체 참조 행이다(P6-D7 — 본문 Record는 그 자리 null).
ROCKS_PROPERTY(ReadOnly, MaxElements = 65536) Array<PrefabCrossReference> crossReferences;
```

```cpp
ROCKS_STRUCT()
struct PrefabCrossReference {
    ROCKS_PROPERTY() uint32 referrer = 0;   // 본문 노드 번호(0부터)
    ROCKS_PROPERTY(MaxElements = 17) Array<LevelExpandedReferenceStep> path;  // MaxPropertyPathSteps
    ROCKS_PROPERTY() PrefabNodeAddress target;  // instancePath 비지 않음
};
```

- **모양 규칙**(해석과 저장이 본다 — 로드 쪽은 `CorruptData`·`CorruptPackage`, 저장 입력은 `InvalidArgument`):
  - `base`가 있으면 본문이 비고(`objectCount` 0, `body` 빈 참조, `nodeInfo`·`bodyTypes`·`bodySubobjects`·`nested`·`crossReferences` 빔) `overrides`는 `ValidatePrefabOverrideSet`을 지난다.
  - `base`가 없으면 `overrides`가 빈 집합이고 본문 노드나 `nested`가 하나 이상이다(본문 없이 중첩만 있는 prefab을 허용한다 — 본문이 비면 `body`는 빈 참조, `objectCount` 0).
  - `nested`: instanceGuid 0 아님, NodeGuid 순·중복 없음, 본문 `nodeInfo` NodeGuid와 겹치지 않음(`PrefabDuplicateNodeGuid`), `prefab` 비지 않음, `transform` 유효, 각 `overrides`가 `ValidatePrefabOverrideSet`을 지난다.
  - `crossReferences`: referrer < `objectCount`, 경로 1..`MaxPropertyPathSteps`, 대상 경로 첫 원소가 `nested`의 NodeGuid(경로 길이 ≤ `MaxPrefabNestingDepth`).
- **`PrefabNodeAddress.instancePath`**(13.3절 "PF4에서는 비어 있어야 한다"를 바꾼다): 원형 노드 주소(1..archetypeNodes)는 경로 길이 0..`MaxPrefabNestingDepth`, 원소 0 없음. 추가 노드 주소는 경로가 비어 있다(추가 노드는 그 집합의 층에 속한다 — 펼친 뒤 바깥에서 보면 그 층의 경로가 앞에 붙는다). 주소 중복 판정은 (경로, NodeGuid) 쌍이다.
- **추가 중첩 인스턴스**: `PrefabAddedNodeKind::NestedInstance = 2`, `PrefabAddedNode`에 `ROCKS_PROPERTY() SoftObjectRef<PrefabAsset> prefab;`·`ROCKS_PROPERTY() Transform transform;`을 더한다. 모양: `parent` 0, `type`·`subobject` 0, `name` None, `record` 빔, `prefab` 비지 않음, `transform` 유효. 그 안 노드는 같은 집합의 원형 노드 주소처럼 경로 `[그 추가 노드 NodeGuid, …]`로 가리킨다 — 중첩 override를 재귀 struct로 담지 않는다. Object·DeclaredSubobject는 `prefab` 빈 값·`transform` 기본값이어야 한다.
- **한도**(`PrefabLimits.h`): `MaxPrefabBaseDepth = 16`, `MaxPrefabNestingDepth = 16`, `MaxPrefabNestedInstances = 4096`(`nested` MaxElements와 같다 — 시험이 대조), `MaxPrefabCrossReferences = 65536`.
- **진단**(`AssetDiagnosticCode` 끝 — `StaleAutosave` 뒤, 모두 오류): `PrefabCycle`(편집 InvalidArgument·로드 CorruptPackage), `PrefabDepthExceeded`(CapacityExceeded), `PrefabMissingBase`·`PrefabMissingNested`(MissingDependency), `PrefabCrossReferenceLimit`(CapacityExceeded). 이름 표·AS 4.6절 표에 등록한다.
- **`contentRevision` 형식 v2**(도메인 `"Rocks.Prefab.Content.v2"`): v1 입력 뒤에 `base` AssetId(GuidBytes 16 byte — 없으면 0), `overrides` 해시 입력, `nested` 수(u32 LE)와 원소마다 (instanceGuid, prefab AssetId, baseRevision 32 byte, transform 10 double의 비트(u64 LE — 회전 xyzw·이동 xyz·scale xyz), overrides 해시 입력), `crossReferences` 수와 원소마다 (referrer u32, 단계 수 u32 + 단계마다 field 16·index u32·indexed 1, 대상 경로 수 u32 + Guid들, 대상 NodeGuid). override 집합 해시 입력은 `HashPrefabOverrideSet`(`Prefab/PrefabRevision.h` — 칸 선언 순서, 배열은 수(u32 LE) + 원소, byte 배열은 길이(u64 LE) + byte, Name은 문자열 길이 + UTF-8, Soft 값은 AssetId·경로 문자열)이 정한다. 자기 참조 정규화(11.4절)는 본문만 한다 — `base`·중첩·추가 중첩이 자기 자신이면 순환이라 저장되지 않는다.
- **`DerivePrefabAddressEntity(Span<const Guid> path, const Guid& node) → Guid`**(`Prefab/PrefabSpawn.h` — P6-D3 접기, 뒤에서부터 `DerivePrefabEntityId`를 감싼다). 어느 스레드에서나.

### 15.4 펼친 원형(`PrefabArchetype` 확장)

- 노드 정보에 주소를 더한다: `Span<const uint32> NodePaths()`(노드마다 경로 표 번호 — 0 = 빈 경로)와 `Span<const PrefabArchetypePath> Paths()`(`{Array<Guid> path; Array<Transform> transforms}` — 원소마다 그 중첩 노드의 `transform`, 0번은 빈 경로). `NodeInfo()[k].node`는 그 층의 NodeGuid(안쪽 prefab의 NodeGuid)다. `Guid NodeEntity(k)` = `DerivePrefabAddressEntity(경로, NodeGuid)` — Actor 노드의 펼친 본문 `entityGuid`와 같다.
- `FindNode(const PrefabNodeAddress&) → Result<uint32>`(경로까지 같은 노드 — 색인 키는 주소 Entity)로 바꾼다. 기존 `FindNode(Guid)`는 빈 경로의 뜻으로 남긴다.
- `Roots()`는 펼친 노드 순서(15.6절 3)에서 Outer 없는 노드다. `RootAnchorPath(r)`는 root r의 경로 번호다(P6-D5).
- `ResolveIssues()`: 펼치기의 override 진단(편집기 — 고아·검토·부모 없음·이름 겹침·지운 노드 참조, `PrefabOverrideIssue`에 층 표지(`PrefabArchetypeLayer{asset, path}`)를 더한 것)이다. 해석은 진단이 있으면 종류·코드마다 Warning 한 줄을 남긴다(해석 한 번 — spawn마다 아님). Cooked 구성에서는 고아·검토가 해석 실패(`InvalidArgument` — 13.6.4절과 같다)다.
- 펼친 원형의 `BodyTypes`·`BodySubobjects`는 다시 인코딩한 본문의 표(지금 등록 지문)이고 `Judged()`는 그 표의 판정이다. `ChangedDefaults()`는 안쪽 원형 중 하나라도 Warning과 계속했으면 참이다.
- `Body()`·`NodeInfo()`·`Roots()`로 본문을 해석하는 spawn 길은 그대로다(펼친 본문도 본문 하나다 — P6-D2·P6-D6). 단 `NodeInfo()[k].node`로 Entity를 유도하던 자리는 `NodeEntity(k)`로 바꾼다(15.7절 목록). `MaxNestingHeight()`(가장 긴 경로 길이)와 `NodeCount()`는 걷기 메모가 쓴다(15.5절).

### 15.5 해석 키와 입력 모으기(PF6b)

- **해석 키**(11.5절 형식의 기준 자리·중첩 수를 채운다): 기준 자리 = 있음 1 byte + 기준의 해석 키 32 byte(없으면 0 1 byte), 참조 prefab 수(u32 LE) + 그 해석 키들 — 순서는 `nested` 순서, 그다음 `overrides.added`의 NestedInstance 순서, 그다음 `nested[i].overrides.added`의 NestedInstance 순서(i 순서)다. 그 뒤에 지금 키 형식(objectCount·본문 타입·subobject 행)이 그대로 온다. 그 밖에 `overrides`·`nested`·`crossReferences`는 `contentRevision` v2로 들어간다. 키 계산은 재귀이며(같은 AssetId는 한 번 — 계산 중 표), 걷기 규칙(아래)과 같은 순환·깊이 검사를 한다.
- **걷기**(Game — `CollectPrefabResolveInput(PrefabResolveSources&, AssetId root, PrefabArchetypeCache&, configuration, PrefabResolveInput& out, AssetDiagnostic*)`): `PrefabResolveSources`는 AssetId → `{const Package*, const PrefabAsset*}` 공급(편집기 = `EditorPackageSet` 열기, 게임 = `AssetManager` 상주 대표 객체 — 둘 다 PrefabEditor·Prefab이 만든다, PF5e3의 원형 공급과 같은 꼴). 깊이 우선으로 기준 → 중첩(순서) → 추가 중첩 인스턴스를 걷는다.
  - **순환**: 걷는 경로(방문 중 AssetId 스택)에 다시 나오면 `PrefabCycle`(로드 `CorruptPackage`). 기준·중첩·추가 중첩을 같은 집합으로 본다(A가 B를 품고 B가 A의 variant인 경우도 순환 — 3.8절). 이미 다 걸은 AssetId(다른 가지에서 같은 prefab)는 다시 걷지 않는다(대각선 공유는 순환이 아니다).
  - **깊이**: 기준 사슬 길이 > `MaxPrefabBaseDepth`, 중첩 경로 길이 > `MaxPrefabNestingDepth`(기준을 따라가도 경로는 늘지 않는다 — variant는 같은 층)면 그 순간 `PrefabDepthExceeded`.
  - **노드 수**: 걸으면서 펼침 노드 수 추정(본문 `objectCount` + 추가 Object·DeclaredSubobject 수 + 중첩마다 그 추정, 지우기는 빼지 않는다 — 상한 추정)을 더하다 `MaxPrefabNodes`를 넘는 순간 `PrefabNodeLimit`(P6-D6 — 다 걸은 뒤가 아니다). 정확한 수는 펼치기가 다시 본다.
  - **없음**: 기준 공급 실패 `PrefabMissingBase`, 중첩·추가 중첩 실패 `PrefabMissingNested`(MissingDependency — 진단 `related` = 찾지 못한 AssetId).
  - **입력**: 캐시에 (AssetId, 키) 원형이 있으면 그것을 넘기고 그 아래를 걷지 않는다. 없으면 `PrefabArchetypeInput`(본문 byte·노드 정보·표·`base`·`overrides`·`nested`·`crossReferences` 사본)을 AssetId마다 하나 복사한다. 결과 `PrefabResolveInput{root, 키, Array<{AssetId, 키, SharedPtr<const PrefabArchetype> 또는 PrefabArchetypeInput}>}`는 불변 값이다.
- **조회 길**: `GetPrefabArchetype`이 기준·중첩이 있으면 걷기 → 펼치기 → 결과와 새로 해석한 안쪽 원형을 캐시에 넣는다(안쪽 원형도 따로 spawn할 수 있다). 실패 기억 규칙은 11.5절 그대로다 — 키를 구한 뒤 실패만 기억한다(순환·깊이는 키 계산이 먼저 만나므로 키 전 실패라 기억하지 않는다 — 다른 prefab을 고쳐 풀릴 수 있다).

### 15.6 펼치기(PF6c)

`ResolvePrefabArchetype(Allocator&, TypeRegistry&, NamePool*, ClassDefaultsConfiguration, PrefabResolveInput&&, AssetDiagnostic*)` — 어느 스레드나. 기준·중첩이 없는 prefab은 지금 길(11.5절). 아니면 아래 세 단계다(안쪽 펼친 원형은 입력의 캐시 원형이거나 같은 호출이 먼저 만든 결과 — 같은 AssetId는 한 번).

**worker 계약**: 임시 Registry(정책 없음)를 이 스레드에서 만들고 Begin·Stage·적용·`RemapEntities`·Commit·인코딩을 모두 같은 스레드에서 부른다(WorldBody·`RemapEntities`는 registry 소유 스레드 계약 — `PrefabOverrideApply.h`의 "Game 스레드 전용" 문구를 "registry 소유 스레드"로 고친다). allocator는 스레드 안전이어야 한다(TypeRegistry 계약). `NamePool*`이 null이면 해석마다 자기 NamePool을 만든다(공유 pool은 thread-safe allocator가 있을 때만 넘긴다). construct·prepare hook이 Game 상태를 만지지 않는지는 worker 시험이 Component·이벤트 바인딩·InstancedStruct 노드로 본다.

1. **층 Stage**(모든 층을 먼저 만든다 — 적용 전): 층은 (prefab의 펼친 원형 또는 본문, 경로 접두 P, 그 층에 적용할 집합들)이다. 뿌리부터 깊이 우선으로:
   - variant: 기준의 펼친 원형을 접두 P인 층으로 둔다(집합 = 이 prefab의 `overrides`).
   - 아니면: 본문 층(접두 P), 그다음 `nested` 순서로 중첩마다 그 펼친 원형을 접두 P + [N]인 층으로 둔다(집합 = `nested[i].overrides`).
   - 집합의 NestedInstance 추가 노드마다 그 펼친 원형을 접두 (집합 층의 P) + [추가 NodeGuid]인 층으로 둔다.
   - **집합 나누기**: 집합의 원형 노드 주소 가운데 경로가 추가 중첩 층으로 시작하는 항목(값·key·삭제)은 그 층의 몫으로 떼어 낸다 — 그 층의 plan·`skipNodes`가 받는다(대상 주소는 접두를 뗀 층 안 주소). 나머지는 집합 층의 몫이다. 같은 집합의 한 항목은 정확히 한 층에 간다.
   - 층마다 `skipNodes`(삭제 — 층 몫 항목에서)를 정하고 Stage·StageWorldBodyObjects로 staged를 만든다(같은 transaction). Required 검사는 층마다 하지 않는다 — hooks가 RequiredMissing을 모으기만 한다(3단계에서 한 번 판정). 본문 층은 `skippedFlags` 없이 Stage한다(펼친 본문은 원형 값 전부를 지닌다 — 복제 제외는 spawn이 한다).
   - 노드 수를 층마다 더해 `MaxPrefabNodes`를 넘는 순간 멈춘다(`PrefabNodeLimit` — 적용 전에 안다, 추가 Object 노드도 센다).
   - 주소 표: 층마다 (층 안 경로, NodeGuid) → handle, 전체로 (P + 층 안 경로, NodeGuid) → handle을 만든다.
2. **안쪽부터 적용·다시 매기기**(층의 후위 순서 — 자식 층이 끝난 뒤 부모 층):
   - (a) 그 층 몫 집합 항목을 적용한다: `BuildOverridePlan`(층 원형 대응)·`OverrideApply`를 afterApply가 아니라 직접 부른다(같은 규칙 — 13.6절). 추가 Object·DeclaredSubobject는 이때 만든다. payload 참조 번호는 집합의 주소 표로 푼다 — 층 밖 주소(추가 중첩 층 안 노드)는 전체 주소 표에서 handle을 얻는다(`OverrideApply`에 층 밖 주소 → handle 풀이 콜백을 더한다).
   - (b) `crossReferences` 행(본문 층만)을 staged 경로 쓰기로 채운다(대상은 전체 주소 표 — 지운 대상이면 null과 `PrefabReferenceToRemovedNode`).
   - (c) 그 층이 접두 원소 하나(N — 그 층을 부모 층에 붙인 중첩·추가 중첩 NodeGuid)를 가지면 **그 층 노드만** `RemapEntities`로 한 층 다시 매긴다: 층 안 Actor `entityGuid`와 층 안 값 가운데 층 안 Actor의 Entity a를 가리키는 `SoftEntityId` → `DerivePrefabEntityId(N, a)`. 층에서 지운 Actor의 Entity는 빈 대응(`deriveExpanded`)으로 비우고 진단한다. 대응표에 없는 값(바깥 Actor를 가리키는 값 — P6-D9)은 그대로 둔다(`RemapEntities`가 모르는 값을 바꾸지 않는 규칙). 그래서 다시 매기기는 층 단위로만 부른다 — 여러 층을 한 번에 다시 매기면 이미 바깥 frame인 값이 한 번 더 감싸진다.
   - 적용(a)이 다시 매기기(c)보다 먼저라 추가 Actor의 `entityGuid`(`ApplyAddedRecords`가 NodeGuid로 둔다)와 payload의 `SoftEntityId`(그 집합 층의 frame 값)가 함께 접두를 받는다 — 편집 World 추적 인스턴스(instanceGuid = N)의 추가 Actor Entity `Derive(N, G)`와 같다.
3. **끝 검사·인코딩**:
   - 남은 `SoftEntityId` 가운데 펼친 Actor의 주소 Entity가 아닌 값(지운 노드·중첩 prefab에서 사라진 노드를 가리키는 값)은 비우고 `PrefabReferenceToRemovedNode` 진단이다(`EncodePrefabBody`의 집합 밖 entity 거부에 걸리지 않게 — Cooked 구성도 진단만이다, spawn 13.6.2절과 같다).
   - 모은 RequiredMissing을 판정한다: Required 값이 null이면 해석 실패(`InvalidArgument` — 첫 노드 주소와 필드를 Error 로그로).
   - 임시 Registry에서 Commit한 뒤 펼친 노드를 **펼친 노드 순서**로 `EncodePrefabBody` 공통부(노드 집합을 호출자가 정하는 길 — `EncodeWorldBody` 노드 정책)로 인코딩한다. 펼친 노드 순서 = 층 Stage 순서(뿌리 본문 또는 기준 펼침 → 중첩 순 → 추가 중첩 순)이고 층 안에서는 Stage 노드 순서 다음 그 층에 만든 추가 노드다(주소 순). `Roots()`는 이 순서에서 Outer 없는 노드다(15.4절의 "빈 경로 먼저"를 이 순서로 바꾼다).
   - 노드 정보는 주소 표에서 (경로, NodeGuid)를 낸다(Actor NodeGuid 콜백 없음). 11.5절 3단계(타입 lease·색인·root)로 마무리하고 임시 Registry는 버린다.

- 펼친 본문의 Record는 지금 등록 클래스 레코드 대비 차이다(해석 키에 타입 지문이 있으므로 같은 키 = 같은 byte).
- 펼치기 실패는 아무것도 남기지 않는다(임시 Registry째 버린다).

### 15.7 spawn·수집·조회(PF6d)

- **Entity ID**: root Entity = `DerivePrefabEntityId(I, NodeEntity(root))`(빈 경로면 지금 값과 같다). 다시 매기기 규칙(`IssueInstanceEntity`)은 바뀌지 않는다(P6-D4). `NodeInfo().node`로 Entity를 유도하던 자리를 `NodeEntity(k)`로 바꾼다: 수집 되돌림 표(`PrefabOverrideCollect.cpp` — 파생 ID → 원형 Actor Entity), spawn root Entity(`PrefabSpawn.cpp` `rootGuidOf`·Entity 목록, `OverridePlan::rootGuids`), 레벨 복제 배치 다시 매기기(`PrefabPlacementRemap.cpp` — 지금 `PrefabAsset.nodeInfo`를 직접 읽고 빈 경로 주소만 받는다: variant 배치는 본문이 비어 대응이 없고 중첩 노드가 빠진다. 해석된 원형(Editor 구성)의 노드 Entity 전부로 대응을 만든다).
- **앵커·구움**(P6-D5, 개정 21 — 15.27절 PF6d2가 맞다): 추적 spawn은 root마다 앵커 frame = 경로 행렬 합성(안쪽부터), 앵커 = 인스턴스 Transform이다(실패 없음). `SetPrefabInstanceTransform`은 앵커만 바꾼다. 추적하지 않는 spawn은 `relativeTransform`에 같은 차례로 굽고 shear면 `PrefabTransformShear`.
- **override 대응**: `BuildOverridePlan`이 주소를 `FindNode(주소)`로 푼다. 집합의 NestedInstance 추가 노드는 `Unsupported`·`PrefabOverridePathInvalid`(P6-D8).
- **수집**(PF4e): 원형 노드 주소를 쓸 때 `instancePath`를 펼친 원형의 경로로 채운다. 최상위 root 판정(13.7.1절)은 중첩 root도 포함한다(원형 attachParent가 null인 root component — 앵커 있는 인스턴스에서 그 `relativeTransform`은 override 단위다, PF5d3과 같다).
- **조회**: `FindPrefabNode(prefabs, id, const PrefabNodeAddress&)`를 더한다(기존 Guid 판은 빈 경로).
- **추적 항목**: `PrefabInstanceRecord::nodes`는 펼친 원형 노드 순서 그대로다.

### 15.8 편집기(PF6e)

- **저장 shear 검사**: 중첩 노드 `transform`과 그 안 root의 합성(P6-D5)을 저장 때 계산해 shear면 `Unsupported`·`PrefabTransformShear`로 저장을 거부한다(UE `FTransform::Multiply`는 비균일 scale의 shear를 조용히 버린다 — Rocks는 "저장은 되는데 spawn이 안 되는 prefab"을 만들지 않는다).
- **Required 자리 행 거부**: Admit hook이 중첩 객체를 대상으로 만난 자리가 Required(`info.required`)면 Reject(`PrefabExternalReference` — Error 로그 "required reference into a nested prefab instance")다. 행은 Required가 아닌 자리만 맡는다(펼치기의 끝 검사·열기의 Commit이 null Required를 만나지 않게).
- **저장**(`SavePrefab`): 입력을 `PrefabSaveInput{roots, guids, nested(Span<const PrefabPlacement>), base(AssetId), overrides(const PrefabOverrideSet*)}`로 바꾼다. 순서(11.4절에 더함): 모양 규칙(15.3절 — `InvalidArgument`) → 본문 인코딩(Admit hook이 중첩 인스턴스의 펼친 객체를 대상으로 만나면 그 자리를 null로 쓰고 행을 만든다 — 대상의 추적 인스턴스 Guid가 `nested`에 있고 대상이 그 인스턴스 노드면(노드 대응표 — `FindPrefabNode` 역) 대상 주소 = [중첩 NodeGuid] + 그 노드 주소. 담을 수 없는 자리(Map·Set 항목 안 — 14.8절과 같은 판정, `attachParent`)는 `PrefabExternalReference`. 본문 `SoftEntityId` 허용 집합에 중첩 인스턴스의 Actor Entity(주소 Entity)를 더한다) → 순환 검사(새 내용으로 15.5절 걷기 — 방문 집합에 자기 AssetId를 먼저 넣는다, `InvalidArgument`·`PrefabCycle`. 깊이·노드 수도 같다) → 의존 분류(본문 Soft + `base`·`nested[].prefab`·추가 중첩 prefab을 Hard로) → `contentRevision` v2 → 칸 쓰기 → 저장.
- **열기**(`OpenPrefabForEditing`): 본문을 지금처럼 Placed로 펼친 뒤 `nested`마다 `SpawnPrefabPlacement`(instanceGuid = 중첩 NodeGuid, 배치 원형 공급 — 편집 World의 `PrefabLevelPlacements`)로 추적 인스턴스를 만들고, `crossReferences` 행을 펼친 뒤 로드 복원 쓰기(`PathRestoreWeakReference` — 강한 자리는 새 `PathRestoreReference`가 아니라 같은 함수의 강한 판, 이름은 구현에서 확정)로 채운다. variant 열기는 기준의 펼친 원형을 instanceGuid = `DeriveGuid("Rocks.Prefab.VariantEdit.v1", AssetId)`로 추적 spawn하고(그 `overrides` 적용) 세션에 "variant 인스턴스"로 기억한다. 저장은 그 인스턴스를 `CapturePrefabPlacement`해 `overrides`로 쓴다.
- **추가 중첩 수집**: `PrefabPlacementCaptureInput::addedNested`(`Span<const PrefabInstanceId>` — 편집 중 이 인스턴스 안에 더한 추적 인스턴스)를 더한다. 수집은 그 인스턴스마다 NestedInstance 추가 노드(NodeGuid = 그 instanceGuid, prefab, transform = 바깥 인스턴스 기준 상대)를 더하고 그 인스턴스의 override 항목을 주소 경로 `[그 NodeGuid] + 원래 경로`로 옮겨 합친다(정렬 규칙 13.3절). 그 인스턴스의 수집에는 바깥 인스턴스의 Entity 되돌림 표도 넘긴다 — 안쪽 값이 바깥 인스턴스 노드(파생 ID `Derive(V, X)`)를 가리키면 바깥 frame 값 X로 되돌린다(variant 편집 World의 V 포함). 실행 중 배치의 수집은 addedNested가 있으면 거부한다(P6-D8 — 레벨 배치에는 저장할 수 없다).

### 15.9 단계와 시험

| 단계 | 내용 | 시험 |
|---|---|---|
| PF6a | 형식: `PrefabAsset` 칸 넷·`PrefabCrossReference`·NestedInstance 추가 노드, 모양 규칙 함수 `ValidatePrefabComposition`, `instancePath` 규칙, 한도·진단 다섯, `contentRevision` v2·`HashPrefabOverrideSet`, `DerivePrefabAddressEntity`, ids 등록 | `DeriveGuid_DomainAndLengthPrefixSeparateInputs`(Core — 도메인·길이 접두로 경계가 다른 입력이 다른 값), `PrefabAddress_FoldMatchesNestedInstanceEntity`(접기 = instanceGuid N 인스턴스 Entity, 빈 경로 = NodeGuid, 경로 순서가 값을 바꿈), `PrefabOverrideSet_InstancePathRules`(길이 한도·0 원소·추가 노드 경로 거부·(경로, Guid) 중복·NestedInstance 모양), `PrefabComposition_ShapeRules`(15.3절 모양 규칙 전부, Caller·Loaded 코드), `PrefabAsset_ContentRevisionCoversComposition`(칸마다 바뀌면 값이 바뀜·golden v2), `PrefabAsset_NestedMaxElementsMatchesLimit` |
| PF6b | 해석 키 재귀, 걷기(`CollectPrefabResolveInput`·공급 둘), 캐시 적중 안쪽 원형 | `PrefabRevision_ResolvedChangesWithBaseAndNested`(기준·중첩·추가 중첩 키가 바뀌면 바뀜, 순서), `PrefabChain_CycleRejectedOnSaveLoadCook`의 로드 몫(variant·중첩·override 추가 중첩이 섞인 순환 셋 — CorruptPackage·PrefabCycle, 대각선 공유는 순환 아님), `PrefabChain_LimitsStopIncrementally`(깊이 17에서 멈춤 — 걸은 prefab 수로 확인, 노드 추정이 넘는 순간 멈춤), `PrefabChain_MissingBaseAndNested`, `PrefabChain_DiagonalReuseStillChecksDepthAndNodes`(같은 prefab을 얕은 곳에서 먼저 걷고 깊은 곳에서 다시 만나 깊이·노드 추정 초과, 캐시 적중 원형도 같은 판정), `PrefabRevision_KeyMemoInvalidatedOnSaveAndDiscard` |
| PF6c | 펼치기 | `PrefabVariant_ChainAppliesBaseFirst`(A ← B ← C 사슬에서 같은 필드를 덮은 값의 우선, 덮지 않은 값은 기준을 따름), `PrefabVariant_AddedNodesOnlyInOverrides`(variant 본문 빔·추가 노드·추가 중첩이 펼침에 있음), `PrefabNesting_OuterOverrideBeatsInner`(안쪽 variant 값 < 바깥 중첩 override < 배치 override), `PrefabNesting_CrossReferencesFilled`(강한·weak 행·지운 대상 null 진단), `PrefabResolve_WorkerUsesCopiedBytesOnly`(입력 복사 뒤 패키지를 닫고 다른 스레드에서 펼쳐 Game 해석과 같은 byte·키), `PrefabResolve_NodeLimitAfterExpansion`(P6-D6 오류·로그), `PrefabResolve_IssuesLoggedOncePerResolve`, `PrefabResolve_EntriesInsideAddedNestedInstance`(추가 중첩 안 노드를 겨눈 값·삭제 항목과 그 노드로의 payload 참조), `PrefabResolve_NestedAddedActorAndPayloadEntityPrefixed`(중첩 override의 추가 Actor Entity·payload SoftEntityId가 접두를 받아 편집 World 값과 같음), `PrefabResolve_RemovedNestedNodeSoftEntityCleared`, `PrefabResolve_RequiredMissingAfterExpansion` |
| PF6d | spawn·수집·조회 | `PrefabNesting_SamePrefabTwiceHasDistinctAddresses`(같은 중첩 둘의 주소·Entity가 다름, `FindPrefabNode` 주소), `PrefabNesting_AnchorsComposeNestedTransform`(추적 앵커·구움·shear), `PrefabNesting_InstanceOverrideOnNestedNodeRoundTrips`(경로 있는 수집 → spawn 왕복), `PrefabSpawn_NestedInstanceOverrideRejected`(P6-D8), `PrefabPlacement_DuplicateRemapsVariantAndNestedNodes`(레벨 복제 — variant·중첩 배치의 Entity·SoftEntityId), `PrefabSubsystem_NestedPrefabPlacementInTwoLevelInstances`(PF5e3과 같은 꼴) |
| PF6e | 편집기 저장·열기 | `PrefabChain_CycleRejectedOnSaveLoadCook`의 저장 몫(InvalidArgument·패키지 그대로 — 쿠킹 몫은 PF8 처리기가 생길 때), `PrefabEditing_NestedRoundTrip`(중첩 둘·행·SoftEntityId를 연 채 저장 → 다시 열기 → 같은 본문·칸), `PrefabEditing_VariantRoundTrip`(variant 열기·고치기·저장 → `overrides`만 바뀜), `PrefabEditing_AddedNestedCollected`(variant 편집 World에서 추가 중첩 안 SoftEntityId가 바깥 노드를 가리킴 포함), `PrefabEditing_SaveDependenciesIncludeChain`, `PrefabEditing_SaveRejectsRequiredNestedReference`, `PrefabEditing_SaveRejectsShearedNestedRoot` |

- 단계마다 Debug 빌드·format·policy·바뀐 시험을 돌린다. 새 리플렉션 타입·필드는 `ids add`로 등록한다. 형식이 바뀌므로(contentRevision v2·`PrefabAsset` 칸) TestContent의 prefab이 있으면 다시 저장한다.

### 15.10 앞 장과 달라진 점

- 3.1·3.6·11.4절의 노드 종류 "중첩 인스턴스"(종류 2)와 3.6절 `nodeInfo`의 "중첩 대상"은 두지 않는다 — 중첩은 `nested` 배치 기록이다(P6-D1).
- 3.4절 주소 byte 형식(경로 원소 수 + NodeGuid들)을 접기로 바꾼다(P6-D3) — `DerivePrefabEntityId` 형식은 그대로다.
- 3.3절 6항·3.6절의 "다른 부분 그래프 사이 강한 참조 = import, weak = 행"은 PF6에서 본문 행(강한·weak 모두) + 펼친 본문 하나로 대신한다(P6-D7). 부분 그래프 사이 규칙은 PF8 분할이 쓴다(P6-D6).
- 3.10절 "중첩 앵커도 행렬"은 World 앵커 항목의 앵커 frame(행렬)으로 지킨다(개정 21 — 15.27절 PF6d2).
- 3.8절 "override 노드 추가 항목으로 중첩 인스턴스를 더할 수도 있다"는 원형 저장물에서만이다(P6-D8).
- 3.5절 "원형 밖 World 객체 참조는 둘 수 없다"는 중첩 안 → 바깥 객체 참조에도 그대로다(P6-D9).
- 5.3절 PF6 시험의 `PrefabChain_CycleRejectedOnSaveLoadCook` 쿠킹 몫은 PF8로 옮긴다(쿠킹 처리기는 PF8 전까지 프리팹을 거부한다 — 11.4절).

### 15.11 설계 교차검증 반영(개정 2)

리뷰(필수 6·권장 9·참고)를 반영했다. 위 절에 고쳐 넣은 것 말고 정한 점:

- **Required 강한 자리**(필수 1): 행은 Required가 아닌 자리만 맡는다 — 저장이 Required 자리를 거부한다(15.8절). 펼치기는 층마다 Required를 판정하지 않고 끝에 한 번 판정한다(15.6절 1·3). 그래서 "Required 자리의 대상이 지워짐"은 행으로는 생기지 않고, 본문·override가 만든 Required null은 끝 판정이 해석 실패로 낸다.
- **추가 중첩 층**(필수 2)·**적용과 다시 매기기 순서**(필수 3)·**지운 노드 SoftEntityId**(필수 5): 15.6절 세 단계.
- **걷기 메모**(필수 4 — 15.5절에 더함): 걷기는 '방문 중'(경로 스택 — 순환 판정)과 '완료'(메모)를 나눈다. 완료 메모는 AssetId마다 (그 아래 최대 중첩 높이, 노드 추정, 기준 사슬 길이)를 담는다. 다시 만나면 메모로 깊이(지금 경로 길이 + 높이)·노드 추정·기준 사슬을 그 자리에서 판정한다 — 다시 걷지 않지만 검사는 빠지지 않는다. 캐시 적중 원형은 `MaxNestingHeight()`·`NodeCount()`로 같은 판정을 한다. 키 재귀도 같은 두 표를 쓴다.
- **깊이 정의**(권장 4): 기준 사슬 길이는 층마다 센다(중첩 간선을 지나면 새로 0부터 — 층마다 `MaxPrefabBaseDepth`). 중첩 경로 길이는 중첩 간선마다 1, `overrides.added`의 추가 중첩 1, `nested[i].overrides.added`의 추가 중첩 2(중첩 + 그 안 추가)를 더한다. 그래서 재귀 상한은 대략 (16 + 1) × (16 + 1)이다 — 걷기·키·펼치기는 재귀 대신 명시 스택으로 구현한다.
- **키 비용**(권장 3 — 15.5절 조회 길에 더함): 기준·중첩이 있는 prefab의 키는 재귀라 spawn마다 다시 구하면 3.9절 계약을 깬다. 캐시가 AssetId별 **키 메모**(키와 그것을 정한 AssetId 목록)를 두고, 메모에 든 AssetId의 Discard 통지·편집기 저장(`Forget`)이 그 메모를 지운다. lease spawn(`GetLeasedPrefabArchetype`)은 메모를 쓴다. `GetPrefabArchetype` 서명에 `PrefabResolveSources&`가 들어간다.
- **crossReferences 모양**(권장 6 — 15.3절 모양 규칙에 더함): (referrer, 경로 단계 사전 순)으로 정렬, 같은 (referrer, 경로) 하나, 경로 끝이 참조 자리(강한·weak — 로드 `CorruptPackage`·저장 `InvalidArgument`), 대상이 `nested[i].overrides`의 추가 노드(경로 `[N_i]`, node = 추가 NodeGuid)도 된다 — 추가 노드 주소가 "경로가 빔"인 것은 그 집합 안 표기이고, 바깥 본문에서 보면 그 층 접두 `[N_i]`가 붙는다.
- **contentRevision v2**(참고): `nested[].baseRevision`이 들어가므로 같은 내용이라도 중첩 prefab이 바뀐 뒤 다시 저장하면 값이 바뀐다 — 의도다(PF7 전파가 "언제 저장한 중첩 기준인가"를 dirty 판정에 쓴다). transform 해시는 -0.0을 0.0으로 정규화한 비트다.
- **키 전 실패 로그**(참고): 키 전 실패(`PrefabMissingBase`·`PrefabMissingNested`·순환·깊이)는 기억하지 않으므로 캐시가 (AssetId, 진단 코드)마다 Error 로그를 한 번만 남긴다(다음 같은 실패는 로그 없이 같은 오류).
- **UE 대조**(참고): D6 이월·D8·D9 제한과 순환 검사(UE `CheckForLoop`)는 맞다고 확인됐다.

### 15.12 PF6a 구현 반영(개정 3)

구현하며 정한 점(15.3절 형식을 고치지 않고 빈칸을 채운다):

- **헤더 구조**: `PrefabAsset.h`가 `PrefabPlacement.h`·`PrefabOverride.h`·`World/LevelExpandedReference.h`를 포함하고, `PrefabPlacement.h`·`PrefabOverride.h`는 `PrefabAsset`을 전방 선언해 `SoftObjectRef<PrefabAsset>`만 쓴다(`LevelAsset.h`의 `SoftObjectRef<LevelAsset>`와 같은 꼴 — 생성 코드는 TypeId 리터럴이라 완전 타입이 필요 없다). `PrefabCrossReference`는 `PrefabAsset.h`에 둔다.
- **NestedInstance 추가 노드의 쓰임 제한**(`ValidatePrefabOverrideSet`): 15.3절 모양 칸 말고 `schemaVersion` 0도 본다. 중첩 인스턴스는 노드가 아니므로 값·key 항목의 주소와 추가 Object의 `parent`가 될 수 없다(형식 위반 — 그 안 노드는 경로로 가리킨다). Object·DeclaredSubobject의 "transform 기본값"은 성분 값 비교(회전 (0,0,0,1)·이동 0·scale 1)다. 내용 byte 합에 추가 노드마다 prefab Guid 16 + 경로 byte + transform 80을 더한다.
- **주소 중복**: (instancePath 사전 순, NodeGuid) 정렬 뒤 이웃 비교다. 원형 노드 주소의 경로 원소 0·길이 초과는 형식 위반(`PrefabOverridePathInvalid`), NodeGuid 0·(경로, NodeGuid) 중복은 `PrefabDuplicateNodeGuid`다.
- **`ValidatePrefabComposition(allocator, asset, source, failure)`**(`PrefabAsset.h`): Caller 모양 위반의 진단은 `PrefabUnsaveableNode`(저장할 수 없는 원형 — 편집기 저장 입력 오류), Loaded는 `CorruptPackage`다. nested NodeGuid 0·순서·중복·`nodeInfo`와 겹침은 `PrefabDuplicateNodeGuid`, nested 수 초과는 `CapacityExceeded`·`PrefabNodeLimit`, 행 수 초과는 `PrefabCrossReferenceLimit`, override 집합 오류는 `ValidatePrefabOverrideSet` 그대로다. `base`가 null인데 경로만 있으면 위반이다. 참조 행 단계는 필드 ID 0 없음, indexed가 아니면 index 0이다. 경로 끝이 참조 자리인지는 타입 스키마가 필요해 펼치기(PF6c)가 본다.
- **해시 API**(`PrefabRevision.h`): `HashPrefabOverrideSet(ContentHasher&, NamePool&, set)`(Name 원문을 읽으려고 pool을 받는다 — 읽지 못하면 그 오류), `ComputePrefabContentRevision(NamePool&, body, nodeInfo, PrefabCompositionView)`(`MakePrefabCompositionView(asset)`), 기존 2인자 `ComputePrefabContentRevision(body, nodeInfo)`는 빈 구성의 v2 값(실패 없음 — 빈 override 집합 입력은 u32 0 일곱)이다. Prefab 모듈은 `ContentHasher`가 공개 헤더에 나와 ContentHashing을 공개 의존으로 옮긴다.
- **리뷰 반영**(개정 3 — PF6a 구현 리뷰):
  - spawn·레벨 배치 집합의 NestedInstance 거부(P6-D8, 15.7절)를 PF6a로 앞당겼다 — 검증은 받지만 spawn 경로(`BuildOverridePlan`·`CreateAdded`)가 그 종류를 모르기 때문이다. spawn의 override 검사가 `Unsupported`·`PrefabOverridePathInvalid`와 Error 로그("... make a variant instead")로 거부하고, `BuildOverridePlan`은 DeclaredSubobject가 아닌 비Object를 계약 위반으로 거부한다. 시험 `PrefabSpawn_NestedInstanceOverrideRejected`도 이 단계다.
  - PF6c 전까지 `GetPrefabArchetype`은 구성 칸(base·nested·crossReferences·비지 않은 overrides)이 있는 prefab을 `Unsupported`와 Error 로그로 거부한다(구성을 버리고 본문만 해석하지 않는다). 2인자 `ComputePrefabContentRevision`을 쓰는 세 자리 — `SavePrefab`(`PrefabEditing.cpp`), `ComputePrefabNormalizedRevision`(`PrefabBody.cpp`), 복제 hook(`PrefabAssetHooks.cpp`) — 는 PF6e에서 구성을 넘기도록 바꾼다(그때까지 구성 있는 prefab은 저장되지 않는다).
  - 본문 없는 꼴(objectCount 0)은 본문 칸 전부(body·nodeInfo·bodyTypes·bodySubobjects)가 빈다.
  - 원형 노드 주소의 경로 첫 원소가 같은 집합의 추가 노드 NodeGuid면 그 노드는 NestedInstance여야 한다(추가 Object 안은 경로로 가리킬 수 없다 — 집합만으로 판정).
  - 정해 둔 byte 폭·순서: Name 원문 길이는 u64 LE다. 참조 행 단계 비교는 field(Guid high·low) → indexed(거짓 먼저) → index 순이고 PF6e 저장은 인코더 훑기 순이 아니라 이 순서로 정렬해 쓴다. Soft 값 해시는 추가 노드 `prefab`(override 집합 안 일반 Soft 칸 — AssetId + 경로)과 `base`·`nested[].prefab`(prefab 에셋 자리 — 대표 객체라 AssetId만)을 다르게 둔다(15.3절 그대로).
- **시험**: `DeriveGuid_DomainAndLengthPrefixSeparateInputs`는 기존 `DeriveGuid_DomainOrderAndBoundariesMatter`(Core — 도메인·입력 경계)가 이미 맡아 새로 두지 않는다. 나머지 다섯은 `PrefabCompositionTests.cpp`(접기·모양 규칙 39경우 × 출처 둘·contentRevision golden 셋·MaxElements)와 `PrefabOverrideSetTests.cpp`(`PrefabOverrideSet_InstancePathRules` — 경로 규칙·NestedInstance 모양 13경우·Record 왕복·깊은 사본)에 있다. v1 golden(`PrefabAsset_ContentRevisionDeterministic`)은 v2 값으로 바꿨다.

### 15.13 PF6b 상세(개정 4)

15.5절을 코드 단위로 정한다. 새 헤더 `Prefab/PrefabResolve.h`(Runtime Prefab)에 둔다.

- **공급 `PrefabResolveSources`**: `Result<void> (*with)(AssetId, Visit visit, void* context, AssetDiagnostic*, void* user)` + `user`. `Visit = Result<void> (*)(const Package&, const PrefabAsset&, void* context)`. 공급은 그 AssetId의 대표 `PrefabAsset`과 소속 `Package`를 빌린 동안 `visit`를 한 번 부르고 그 결과를 돌려준다(포인터를 밖으로 내보내지 않는다 — 객체 Borrow 규칙). 찾지 못하면 그 오류(편집기 `Open`·게임 `AcquireResidentLease`의 오류), 대표가 `PrefabAsset`이 아니면 `TypeMismatch`다. Game 스레드(에셋 Registry 소유 스레드) 전용이다.
  - 게임: `MakeResidentPrefabResolveSources(PrefabWorld&)`(Prefab) — `AcquireResidentLease` + `AssetManager::With`. 기준·중첩은 저장이 Hard 의존으로 기록하므로(15.8절) 바깥이 상주면 상주다. 상주가 아니면 `NotReady`(PF5e3 배치 공급과 같은 Error 로그).
  - 편집기: `MakeEditorPrefabResolveSources(PrefabEditorArchetypes&)`(PrefabEditor) — `EditorPackageSet::Find`·`Open`(PF5e2 배치 공급과 같은 꼴).
- **걷기 `CollectPrefabResolveInput(sources, cache, allocator, types, configuration, root, out, failure)`**: 두 단계다.
  1. **머리 걷기**(명시 스택, 깊이 우선 — 기준 → `nested` 순 → `overrides.added` NestedInstance 순 → `nested[i].overrides.added` NestedInstance(i 순, 그 안 순)): 처음 만난 AssetId마다 공급 `with` 안에서 `ValidatePrefabComposition(Loaded)`를 하고 머리(키 입력 표 사본 — contentRevision·objectCount·bodyTypes·bodySubobjects, 자식 목록(AssetId, 간선 종류), 자기 몫 노드 수 = objectCount + `overrides`의 추가 Object·DeclaredSubobject 수 + 각 `nested[i].overrides`의 추가 Object·DeclaredSubobject 수)를 복사한다. 본문 byte는 복사하지 않는다.
     - 간선 종류와 위치: 기준(같은 층 — 사슬 위치 +1, 중첩 깊이 그대로), 중첩·`overrides.added` 추가 중첩(깊이 +1, 사슬 위치 0), `nested[i].overrides.added` 추가 중첩(깊이 +2, 사슬 위치 0).
     - **순환**: 방문 중 스택에 있는 AssetId를 다시 만나면 `CorruptData`·`PrefabCycle`(진단 `related` = 다시 만난 AssetId).
     - **완료 표**(이 걷기 안): AssetId → (키, 높이 = 그 아래 최대 중첩 깊이 증가, 기준 사슬 길이, 노드 추정). 완료된 AssetId를 다시 만나면 내려가지 않고 그 자리의 (깊이 + 높이, 사슬 위치 + 사슬 길이)로 판정하고 노드 추정을 더한다.
     - **키 메모**(캐시 — 걷기 사이): 기준·중첩·추가 중첩이 있는 AssetId마다 (키, 높이, 사슬 길이, 노드 추정, 의존 (AssetId, 키) 목록 — 자기 포함 아래 전부)다. 메모가 있으면 완료 표처럼 쓰고 의존 목록을 완료 표에 옮긴다. 기준·중첩 없는 prefab은 메모하지 않는다(지금처럼 키를 바로 센다 — 본문 byte를 읽지 않으므로 싸다).
     - **한도**: 사슬 위치 > `MaxPrefabBaseDepth`, 깊이 > `MaxPrefabNestingDepth`면 그 순간 `CapacityExceeded`·`PrefabDepthExceeded`(진단 `related` = 그 AssetId). 노드 추정 누계(처음 만남 = 자기 몫, 완료·메모 = 그 추정)가 `MaxPrefabNodes`를 넘는 순간 `CapacityExceeded`·`PrefabNodeLimit`.
     - **없음**: 기준 `with` 실패 `PrefabMissingBase`, 중첩·추가 중첩 실패 `PrefabMissingNested`(오류는 공급의 오류 그대로, 진단 `asset` = 가리킨 쪽, `related` = 찾지 못한 AssetId).
     - **키**: 자식이 모두 끝나면(후위) `ComputePrefabResolvedRevision`으로 센다. `PrefabResolveKeyInput`에 `const ContentHash* baseKey`(null = 기준 없음)·`Span<const ContentHash> referencedKeys`를 더하고 11.5절의 기준 자리(0 1 byte 또는 1 + 32 byte)·참조 수와 키들을 채운다(15.5절 순서).
  2. **입력 모으기**: 뿌리부터 위에서 아래로, (AssetId, 키) 원형이 캐시에 있으면 그것을 담고 그 아래로 내려가지 않는다. 없으면 `with` 안에서 `CopyPrefabArchetypeInput`(이제 `base`·`overrides`·`nested`·`crossReferences`도 복사)을 하고 자식으로 내려간다. AssetId마다 항목 하나다(대각선 공유는 한 번).
  - 결과 `PrefabResolveInput{root, rootKey, Array<PrefabResolveEntry{asset, key, SharedPtr<const PrefabArchetype> archetype, UniquePtr<PrefabArchetypeInput> input}>}`(둘 중 하나). 첫 항목이 뿌리다. 걷기가 끝나면 패키지와 무관한 값이다.
  - 실패는 키 전 실패다(기억하지 않는다). 캐시가 (AssetId, 진단 코드)마다 Error 로그를 한 번만 남긴다(`Forget(asset)`이 그 AssetId의 기록을 지운다).
- **캐시**: `PrefabArchetypeCache`에 키 메모 표와 로그 기록 표를 더한다. `Forget(asset)`은 asset 항목·asset의 메모·의존 목록에 asset이 든 메모·asset 로그 기록을 지운다. `Clear()`는 전부. 메모는 지금 타입 등록의 지문으로 센 키라 타입 등록 해제 전 `Clear` 규칙(11.5절)이 메모에도 걸린다. 편집기 저장은 저장한 AssetId를 `Forget`한다(지금 규칙 그대로 — PF6e가 확인).
- **조회 길은 PF6c**: `GetPrefabArchetype`·lease spawn은 PF6b에서 바꾸지 않는다(기준·중첩 있는 prefab의 펼치기는 PF6c). 그때 서명에 `PrefabResolveSources&`가 들어간다.
- **시험**(PrefabEditor/Tests — 편집기 공급으로 `EditorPackageSet`에 만든 prefab의 칸을 바꿔 쓴다): 15.9절 PF6b 여섯. 걸은 prefab 수는 시험 공급 감싸개가 센다.

### 15.14 PF6b 구현·리뷰 반영(개정 5)

15.13절 상세 리뷰(필수 2·권장 6)와 구현에서 정한 점이다. 15.13절과 다르면 이 절이 맞다.

- **키 메모는 구성을 담는다**(필수 1): 키에 구성 byte와 그 구성의 클래스 기본값 지문이 들어가므로 메모가 `configuration`을 기록하고, `FindKeyMemo(asset, configuration)`은 구성이 다르면 null이다. "캐시 하나 = 구성 하나" 계약(11.5절)은 그대로이고 메모는 어겨도 틀린 키를 주지 않는다.
- **메모 의존은 판정 자료를 담는다**(필수 2): 의존 항목 `PrefabKeyMemoDependency`는 (AssetId, 키, contentRevision, 높이, 사슬 길이, 노드 추정)이고 자기 자신을 포함한다(`RememberKeyMemo`는 자기가 없으면 `InvalidArgument`). 메모를 쓰면 의존 전부가 각자 판정 자료와 함께 완료 표로 옮겨지므로, 같은 걷기의 다른 가지에서 다시 만나도 (깊이 + 높이, 사슬 위치 + 사슬 길이)·노드 판정을 한다. 높이는 간선 깊이 증가(중첩 +1, 중첩 안 추가 중첩 +2) 합의 최댓값, 사슬 길이는 기준 간선 수다.
- **의존 목록은 넓을 수 있다**: 메모에서 옮긴 기준·중첩 있는 의존의 의존 목록은 옮긴 메모 전체로 센다(잎은 자기 하나). 그 위에서 처음 끝난 prefab의 메모가 실제보다 넓어지지만 `Forget`이 더 지울 뿐 틀리지 않는다 — 넓게 든 AssetId도 그 자신의 판정 자료는 맞다.
- **메모 대조**(권장 1 — Forget이 빠진 길의 방어): 메모를 쓸 때 아직 끝나지 않은 의존마다 공급 `with`로 지금 contentRevision만 읽어 대조한다(키 재계산·머리 복사 없음 — 의존 수만큼 `with`). 다르면 그 의존과 메모 주인을 `Forget`하고 처음 만남으로 걷는다(정상 경로라 로그 없음). 그래서 편집기 저장(지금 `Forget`이 없다)·되돌리기·외부 변경 다시 읽기도 맞는 키를 준다 — 15.13절 "편집기 저장은 `Forget`한다"는 필요 없다. 의존이 지금 스택에 있거나 이미 끝난 의존의 키가 다르면(있어선 안 되는 어긋남) Warning 로그를 남기고 메모를 버린다. 입력 모으기도 복사한 contentRevision을 대조해 다르면 그 prefab을 `Forget`하고 처음부터 한 번 더 걷고, 또 어긋나면 `Busy`·Error 로그다.
- **캐시 적중 원형의 판정 자리**(권장 4): 머리 걷기는 키를 알기 전이라 캐시 원형을 찾을 수 없다 — 판정은 완료 표와 키 메모가 맡고, 캐시 원형은 2단계에서만 본다. 15.11절 "캐시 적중 원형은 `MaxNestingHeight()`·`NodeCount()`로 같은 판정"과 15.9절 시험 문구 "캐시 적중 원형도 같은 판정"은 "키 메모 경로도 같은 판정"으로 읽는다.
- **2단계 자식**(권장 5): 입력 모으기는 너비 우선이고 자식은 복사한 입력(base·nested·overrides)에서, 자식 키는 완료 표에서 얻는다.
- **공급 실패 분류**(권장 6): visit가 불리기 전 실패만 분류한다. `TypeMismatch`·`CorruptData`는 그 진단(공급이 준 코드 — 편집기 공급은 `TypeMismatch` — 없으면 `CorruptPackage`, asset = 그 prefab, related = 가리킨 쪽), 그 밖은 `PrefabMissingBase`·`PrefabMissingNested`(asset = 가리킨 쪽, related = 그 AssetId — 공급 진단 코드를 덮는다). visit 안 실패(`ValidatePrefabComposition(Loaded)`)와 뿌리 공급 실패는 진단 그대로다.
- **로그 기록**(권장 1 참고): 기록 열쇠는 (뿌리, 코드, related)이고 `Forget(x)`은 뿌리나 related가 x인 기록을 지운다 — 없던 중첩이 생겼다 다시 사라지면(닫기 → `Forget`) 다시 로그가 남는다. PF6a 구성 칸 거부 로그도 이 기록으로 한 번만 남긴다.
- **PF6a 남은 권장**: `PathHeadsAreNestedInstances`는 정렬한 주소에서 빈 경로 구간을 이진 탐색한다(이중 루프 제거). `GetPrefabArchetype` 가드는 새 공개 함수 `IsEmptyPrefabOverrideSet`(일곱 칸)으로 판정한다. `ResolvePrefabArchetype`도 PF6c 전까지 구성 칸이 있는 입력을 `Unsupported`·Error 로그로 거부한다(이중 방어).
- **공급 구현**: 편집기 `MakeEditorPrefabResolveSources`는 PF5e2 배치 공급과 열기·대표 판정 몸체(`WithEditor`)를 함께 쓴다(배치 공급은 그 visit에서 `GetPrefabArchetype`). 게임 공급은 15.13절 그대로다 — 상주가 아닐 때의 `NotReady` 시험은 게임 조회 길을 바꾸는 PF6c에 둔다.
- **시험**(`PrefabEditor/Tests/PrefabResolveTests.cpp`, 일곱): `PrefabRevision_ResolvedChangesWithBaseAndNested`(잎 다시 저장·기준 바꾸기·중첩 더하기, 새 캐시와 같은 키), `PrefabChain_CycleRejected`(15.9절 로드 몫 — 중첩 둘·자기 기준·+2 간선 순환), `PrefabChain_LimitsStopIncrementally`(사슬·중첩 16 통과·17 실패·넘는 잎을 열지 않음, +2 간선 16·17, 층마다 사슬), `PrefabChain_MissingBaseAndNested`(없음 셋·타입·형식 위반·뿌리·빈 인자), `PrefabChain_DiagonalReuseStillChecksDepthAndNodes`(배가 사슬 노드 한도 — 완료 표·메모 경로, 메모로 건너뛴 16단을 감싸 깊이 초과, 메모에서 옮긴 의존을 같은 걷기 더 깊은 자리에서 다시 만남), `PrefabRevision_KeyMemoInvalidatedOnSaveAndDiscard`(구성 둘, contentRevision만 바뀐 저장, 의존·자기 Forget, 로그 기록), `PrefabResolve_CollectsEachInputOnce`(마름모 항목 하나씩, 중첩만 prefab 입력 깊은 사본, PF6c 전 거부 둘, 캐시 적중 잎, 기억한 실패).

### 15.15 PF6b 구현 리뷰 반영(개정 6)

PF6b 구현 리뷰(필수 없음·권장 넷)를 반영했다. 15.14절과 다르면 이 절이 맞다.

- **메모 어긋남은 모두 조용하다**: 15.14절의 "있어선 안 되는 어긋남"은 정상 흐름에서 생긴다 — 메모 없는 잎을 다시 저장하고 그 잎을 먼저 중첩한 prefab을 걸면 끝난 잎의 키가 메모와 다르고, 넓게 센 의존을 사용자가 위쪽으로 옮기면 의존이 스택에 있다. 둘 다 Warning 없이 그 메모를 버리고 처음 만남으로 걷는다(정말 순환이면 처음 만남이 판정한다). 메모는 캐시에서 지역 배열로 복사한 뒤 대조·채택한다 — 대조 중 공급 `with`가 캐시를 바꿔도 매달린 참조가 없다.
- **대조는 공급이 정한다**: `PrefabResolveSources::memoRevisionsMayChange`(기본 참)가 거짓이면 메모 대조를 건너뛴다. 게임 공급은 거짓이다 — 게임에서 prefab 내용은 패키지 Discard로만 바뀌고 그것이 캐시 `Forget`을 부르므로 대조는 spawn마다 의존 수만큼의 `with`일 뿐이다. 거짓이어도 2단계 복사의 contentRevision 대조가 낡은 메모를 잡아 한 번 더 걷는다. 편집기 공급은 참(저장이 `Forget`을 부르지 않는다).
- **성공은 실패 로그 기록을 지운다**: 걷기가 성공하면 뿌리의 기록(`ForgetFailureLog(root)`)을 지운다 — 고친 뒤 다시 깨지면 다시 Error 로그가 남는다. 15.14절 "닫기 → `Forget`"은 틀렸다(편집기 닫기는 `Forget`을 부르지 않는다) — 이 규칙이 그 몫을 한다.
- **visit 실패의 asset**: 검증 함수는 진단의 asset을 채우지 않으므로 visit 안 실패면 asset이 빈 경우 그 prefab으로 채운다.
- **시험**(둘 더해 아홉): `PrefabRevision_KeyMemoDroppedWhenWalkOrderDisagrees`(끝난 잎 키가 메모와 다름 — 새 캐시 키와 같고 메모는 지금 잎으로 다시 남음), `PrefabResolve_StaleMemoWalksAgainOnce`(대조 끈 공급의 2단계 다시 걷기·with 수, 걷는 사이 한 번 바뀌면 성공, 매번 바뀌면 `Busy`). `PrefabChain_MissingBaseAndNested`에 형식 위반 asset과 성공 뒤 로그 기록 지움을 더했다.

### 15.16 PF6c 상세(개정 7)

15.4·15.6절을 코드 단위로 정한다. 15.6절과 다르면 이 절이 맞다. 근거 코드에서 확인한 제약 셋이 15.6절 순서를 바꾼다:

- `RemapEntities`는 게시된(Commit한, 편입하지 않은) 객체를 `PathRestoreValue`로 고친다 — staged 객체에는 부를 수 없다. 그래서 다시 매기기는 Commit 뒤 층 묶음 후위로 한다(아래 4). 적용은 모두 Commit 전이다. 층 묶음끼리 겨누는 노드가 겹치지 않으므로(아래 "층 묶음") "모두 적용 → 모두 다시 매기기"는 15.6절의 층마다 번갈아 하기와 같은 결과다.
- 임시 Registry의 Name 토큰 pool은 입력의 pool이어야 한다(override 집합의 `Name`과 본문 복원 intern — 다른 pool이면 `WrongContext`). 15.6절 "`NamePool*`이 null이면 자기 pool"은 틀렸다.
- 펼친 본문은 층마다 같은 NodeGuid를 가질 수 있다(같은 prefab 두 번 중첩) — `EncodePrefabBody`의 NodeGuid 유일 검사·`ValidatePrefabNodeInfo`를 쓸 수 없다. 유일한 것은 주소(경로, NodeGuid)다.

**층 묶음**(15.6절 "집합 나누기"를 대신한다): 집합 하나가 겨누는 층 전부를 한 묶음으로 둔다 — 주 층(variant면 기준 펼침, 아니면 `nested[i]` 펼침) 다음 그 집합의 NestedInstance 추가 노드마다 추가 중첩 층(붙인 NodeGuid G). 묶음의 plan은 하나다: 실효 노드 번호 = 주 층 노드, 추가 중첩 층 노드(추가 노드 순), 그다음 집합의 추가 노드(주소 순). 주소 풀이는 경로 첫 원소가 그 집합의 추가 중첩 노드 G면 그 층에서 (G를 뗀 주소)로, 아니면 주 층에서 `FindNode(주소)`로 한다. 그래서 payload 참조 번호를 고쳐 쓸 일이 없고(집합을 쪼개지 않는다) 묶음 밖을 겨누는 항목도 없다. 본문 층(기준 없는 prefab의 본문)은 집합 없는 묶음이다.

**PF6c1 — 기반**(펼치기가 쓰는 부품, 동작은 그대로):

- **원형 주소 모델**(15.4절): `PrefabArchetype`에 `NodePaths()`(노드마다 경로 표 번호, 0 = 빈 경로)·`Paths()`(`PrefabArchetypePath{Array<Guid> path; Array<Transform> transforms}` — 0번은 빈 경로)·`NodeEntity(k)`·`FindNode(const PrefabNodeAddress&)`·`RootAnchorPath(r)`·`MaxNestingHeight()`·`NodeCount()`·`ResolveIssues()`를 더한다. 색인은 `NodeEntity` 키다(`FindNode(Guid)`는 빈 경로 뜻 — 평범한 원형은 지금과 같다). 해석 3단계(타입 lease·색인·root)를 내부 함수(`FinishPrefabArchetype`)로 떼어 평범한 해석과 펼치기가 함께 쓴다. `ChangedDefaults()`는 표 판정 또는 펼친 층 하나라도 참이면 참이다. 펼친 원형에는 NodeGuid 유일 검사 대신 `NodeEntity` 유일 검사를 한다(어기면 내부 오류 `InvalidArgument`).
- **명시 노드 인코딩**(Private `PrefabBodyNodes.h` — `EncodePrefabNodes(allocator, objects, types, access, configuration, nodes, nodeInfo, out, failure)`): 노드 집합·순서와 노드 정보를 호출자가 준다(Outer가 앞 — 어기면 graph 오류). `EncodePrefabBody` 본체의 저장 가능 검사·집합 밖 참조 거부(`PrefabExternalReference`)·집합 밖 Entity의 `SoftEntityId` 거부·노드 수 한도·NodeTable 대조(수·종류·SubobjectGuid가 nodeInfo와 같음)를 같이 쓰고 NodeGuid 계산·유일 검사는 하지 않는다. 인코딩 구성은 인자다(펼친 본문의 Record는 해석 구성의 클래스 기본값 대비 차이 — Cooked 해석이 Editor 기본값 대비 본문을 내면 spawn이 틀린 값을 만든다). Required null은 graph 저장 오류(`InvalidArgument`)이고 첫 노드 번호·필드를 Error 로그로 남긴다. `EncodePrefabBody`는 노드 집합·NodeGuid를 정한 뒤 이 함수를 부르게 바꾼다(byte 그대로 — 기존 golden이 확인).
- **World `EntityRemapCallbacks::clearUnmatched`**(bool, 기본 거짓): 참이면 대응표에 없는 빈 아닌 `SoftEntityId` 값을 빈 Guid로 쓰고 `cleared`를 부른다(펼치기 끝 검사 — 아래 5). 대응이 from = to인 항목은 이미 허용된다(겹침 검사는 from끼리·to끼리).
- **층 묶음 plan**(`PrefabOverrideApply.h`): `BuildOverridePlan(Span<const OverridePlanLayer> layers, types, set, cooked, out, rejection)` — `OverridePlanLayer{const PrefabArchetype* archetype; Guid attach}`(0번이 주 층, attach 빈 Guid). 기존 한 원형 판은 층 하나로 감싼다. `OverridePlan`에 층마다 실효 노드 시작 번호(`layerStarts`)를 더하고 `skip`은 묶음 전체 원형 노드 수 byte다(층마다 `skipNodes`로 잘라 준다). 실효 루트는 층마다 그 원형 `Roots()`(삭제 뺌) 다음 추가 루트다. `OverrideApply`는 노드 정보를 묶음 전체로 받고 `ReportBodyReferences(stage, layer)`가 층 시작 번호를 더한다. `Run`을 afterApply 밖에서 부를 공개 진입(`ApplyStaged(transaction, nodes)`)을 둔다 — 묶음의 층이 모두 staged인 뒤 부른다. 추가 노드 Required 검사 hooks는 null로 둔다(펼치기는 끝 인코딩이 판정).
- **공급의 Name pool**: `PrefabResolveSources::names`(`NamePool*` — 게임은 AssetManager Registry의 pool, 편집기는 EditorPackageSet Registry의 pool)와 `PrefabResolveInput::names`(걷기가 옮긴다)를 더한다.
- 시험: `PrefabArchetype_PlainAddressModel`(평범한 원형의 경로 0·`NodeEntity` = NodeGuid·`FindNode(주소)`·빈 경로 밖 주소 NotFound·높이 0), `PrefabBody_EncodeNodesExplicitOrder`(같은 노드를 다른 순서·노드 정보로 인코딩, 집합 밖 참조·Entity 거부, `EncodePrefabBody` byte 그대로), `EntityRemap_ClearUnmatchedSoftEntityIds`(World — 대응표 밖 값만 비움·`cleared` 통지·거짓이면 그대로).

**PF6c2 — 펼치기** `ResolvePrefabResolveInput(allocator, types, configuration, PrefabResolveInput&& input, PrefabResolveOutput& out, failure)`(`PrefabResolve.h` — 어느 스레드나, 15.6절 worker 계약). `out = {SharedPtr<const PrefabArchetype> root; Array<{AssetId, ContentHash key, SharedPtr<const PrefabArchetype>}> resolved}` — `resolved`는 새로 해석한 원형 전부(뿌리 포함 — 캐시에 넣을 몫). 항목을 의존 후위(자식 먼저)로 해석한다: 캐시 원형 항목은 그대로 쓰고(구성이 다르면 계약 위반 `InvalidArgument`·Error 로그), 구성 칸 없는 입력은 `ResolvePrefabArchetype`, 있으면 아래 단계다. 한 항목이라도 실패하면 전체 실패다(진단 asset = 그 항목).

1. **층과 한도**: 기준이 있으면 묶음 하나(주 층 = 기준 펼침, 집합 = `overrides`). 없으면 본문 층(본문이 있으면 — 본문만 담은 입력을 `ResolvePrefabArchetype`으로 해석한 원형, 캐시하지 않는다)과 `nested` 순서의 묶음(주 층 = `nested[i].prefab` 펼침, attach = `instanceGuid`, 집합 = `nested[i].overrides`). 층 순서 = 본문 층, 묶음 순서(묶음 안은 주 층 → 추가 중첩 층). 경로 표: 주 층 접두 `[N_i]`(variant는 빈 경로), 추가 중첩 층 접두 = 주 층 접두 + `[G]`, transforms = 그 중첩 노드 `transform`(nested 또는 추가 노드) — 층 원형의 `Paths()`를 접두 뒤에 붙인다. 층 원형 노드 수 + 집합의 추가 Object·DeclaredSubobject 수를 더하다 `MaxPrefabNodes`를 넘으면 Stage 전에 `CapacityExceeded`·`PrefabNodeLimit`와 P6-D6 Error 로그다.
2. **frame 겹침 검사**(15.6절 2(c)가 놓친 경우): 집합의 값·key·추가 항목은 한 frame이 아니다 — 안쪽을 가리키는 `SoftEntityId`는 집합 frame, 바깥(P6-D9)을 가리키는 값은 바깥 frame 값이다. 다시 매기는 층의 원형 노드 Entity가 그 바깥 값과 같으면 바깥 값이 한 번 더 감싸져 틀린 곳을 가리킨다(복제한 prefab은 NodeGuid를 그대로 지닌다 — 11.4절 복제 hook). 값·key·추가가 있는 묶음마다 다시 매기는 층 X의 `NodeEntity` 집합이 X 바깥 frame 집합과 겹치면 `Unsupported`·`PrefabDuplicateNodeGuid`와 Error 로그(`... nested prefab {Nested} shares node ids with the prefab that overrides it`)로 실패한다. X 바깥 frame 집합: 추가 중첩 층이면 주 층 `NodeEntity`·집합의 추가 노드 NodeGuid·본문 층 `NodeEntity`, 주 층(`nested[i]`)이면 본문 층 `NodeEntity`. 저장 쪽 거부와 복제 hook의 NodeGuid 새로 매기기는 PF6e·PF7 후속으로 기록한다.
3. **Stage·적용**: 임시 Registry(정책 없음, `names` = 입력 pool, 이 스레드)에 transaction 하나. plan을 모두 먼저 만든다(`BuildOverridePlan` — 원형만 본다). 층마다 `BeginWorldBody`(층 원형 본문·표·`judged`, 구성, `skippedFlags` 0, `skipNodes` = plan 몫, hooks 없음 — Required는 5에서)·`ValidateWorldBody`·`StageWorldBodyObjects`. 모든 층이 staged가 되면 묶음마다 `OverrideApply::ApplyStaged`(묶음 층 노드 이어 붙인 것), 삭제가 있으면 층마다 `ReportBodyReferences`. 그다음 본문 층의 `crossReferences` 행: 대상 주소 Entity(`DerivePrefabAddressEntity`)를 전체 주소 표(아래)에서 찾아 staged 경로 쓰기(`PathWrite(PathTarget::Staged)` — 강한은 staged 간선)로 채운다. 대상이 없으면(지움·중첩에서 사라짐) 그 자리는 저장 그대로 null이고 `PrefabReferenceToRemovedNode` 진단, 경로 끝이 참조 자리가 아니면 `CorruptData`·`CorruptPackage`(15.12절이 미룬 판정)다. weak 자리를 staged로 쓸 수 없으면 Commit 뒤 `PathRestoreWeakReference`로 쓴다(구현이 확인). 그 뒤 Commit(roots = 펼친 root)과 층마다 `FinishWorldBodyCommit`.
4. **다시 매기기**(Commit 뒤, 묶음 안 후위): 추가 중첩 층마다 그 층 노드만 `RemapEntities`(issue = `DerivePrefabEntityId(G, old)`, deriveExpanded = 그 층에서 지운 Actor Entity → 빈 값, cleared = 진단), 그다음 주 층이 attach N을 가지면 묶음 실효 노드 전부(추가 중첩 층·추가 노드 포함)를 N으로 다시 매긴다(지운 Actor는 주 층 몫). variant 주 층·본문 층은 다시 매기지 않는다. 추가 Actor의 `entityGuid`(추가 NodeGuid)와 집합 frame payload 값이 이때 함께 접두를 받는다(15.6절 2 끝 문단 그대로).
5. **끝 검사·인코딩**: 펼친 노드 전부에 identity issue·`clearUnmatched`로 `RemapEntities` — 펼친 Actor의 주소 Entity가 아닌 `SoftEntityId`를 비우고 `PrefabReferenceToRemovedNode` 진단(Cooked도 진단만). 펼친 노드 순서 = 층 순서대로 본문 층 노드, 묶음마다 실효 노드(주 층 → 추가 중첩 층 → 추가 노드 주소 순, 만들지 않은 노드 뺌)다. 노드 정보 = 주소 표의 (경로 번호, 층 NodeGuid) — 추가 노드는 그 집합 주소의 NodeGuid, 선언 subobject는 소유 노드의 층 NodeGuid로 판 파생 식이다. `EncodePrefabNodes`(해석 구성 — Required null은 여기서 해석 실패)로 인코딩하고 `FinishPrefabArchetype`로 마무리한 뒤 임시 Registry를 닫는다(held 놓기 → `Shutdown`). 실패는 아무것도 남기지 않는다.

- **주소 표**: 층마다 (층 안 노드 → 전체 주소 Entity) = 층 원형 `NodeEntity(k)`를 층 접두로 감싼 값(`DerivePrefabEntityId`를 접두 뒤에서부터 — P6-D3 접기), 집합 추가 노드는 집합 층 접두로 감싼 그 NodeGuid다. 전체 표(주소 Entity → handle)는 행 대상 풀이와 끝 `NodeEntity` 유일 검사가 쓴다.
- **진단**(`ResolveIssues()` — `PrefabArchetypeIssue{PrefabArchetypeLayer layer; PrefabOverrideIssue issue}`, layer = {집합을 가진 prefab AssetId, 그 묶음 주 층 경로 번호}): `OverrideApply` 진단, 행 대상 없음, 지운 노드 `SoftEntityId`(13.6.2절 본문 진단 모양). 해석은 자기 진단을 (종류, 코드)마다 Warning 한 줄로 남긴다(`LogPrefabOverrideIssues` — 해석 한 번). 안쪽 원형의 진단은 그 원형에 있고 다시 담지 않는다. Cooked는 고아·검토가 `InvalidArgument`(13.6.4절).
- 시험(15.9절 PF6c 표의 펼치기 몫): `PrefabVariant_ChainAppliesBaseFirst`, `PrefabVariant_AddedNodesOnlyInOverrides`, `PrefabNesting_OuterOverrideBeatsInner`(배치 override 몫은 PF6d spawn 시험), `PrefabNesting_CrossReferencesFilled`, `PrefabResolve_NodeLimitAfterExpansion`, `PrefabResolve_EntriesInsideAddedNestedInstance`, `PrefabResolve_NestedAddedActorAndPayloadEntityPrefixed`, `PrefabResolve_RemovedNestedNodeSoftEntityCleared`, `PrefabResolve_RequiredMissingAfterExpansion`, `PrefabResolve_FrameCollisionRejected`(복제해 NodeGuid가 같은 prefab을 중첩하고 값 override — 실패·로그, override 없으면 성공).

**PF6c3 — 조회 길**:

- `GetPrefabArchetype(cache, const PrefabResolveSources& sources, allocator, types, configuration, package, asset, id, failure)`: 구성 칸이 없으면 지금 길. 있으면 `CollectPrefabResolveInput` → 뿌리가 캐시 원형이면 그것 → 아니면 `ResolvePrefabResolveInput` → `resolved` 전부를 (AssetId, 키)로 캐시에 넣는다(안쪽 원형도 따로 spawn한다). 키 뒤 실패는 뿌리 (AssetId, 키)로 기억한다(11.5절 — 뿌리 키가 안쪽 키를 담으므로 안쪽이 바뀌면 풀린다). PF6a 가드(구성 칸 거부)와 `ResolvePrefabArchetype` 0단계 거부는 지운다 — `ResolvePrefabArchetype`은 구성 칸 있는 입력을 계약 위반 `InvalidArgument`로 거부한다(펼치기는 `ResolvePrefabResolveInput`).
- 편집기 `VisitArchetype`은 `MakeEditorPrefabResolveSources`를, 게임 `GetLeasedPrefabArchetype`은 `MakeResidentPrefabResolveSources`를 넘긴다.
- 시험: `PrefabResolve_WorkerUsesCopiedBytesOnly`(입력을 모은 뒤 패키지를 닫고 다른 스레드에서 펼쳐 Game 해석과 같은 byte·키 — thread-safe allocator), `PrefabResolve_IssuesLoggedOncePerResolve`(같은 원형을 여러 번 조회·spawn해도 Warning 한 번 — 캐시 적중), `PrefabResolve_GameSourceNotResident`(15.14절이 미룬 게임 공급 `NotReady`·Error 로그, 대표가 prefab이 아님 `TypeMismatch`), 기존 PF6b 시험의 "PF6c 전 거부" 단언을 펼친 결과 단언으로 바꾼다.

### 15.17 PF6c 상세 교차검증 반영(개정 8)

리뷰(필수 3·권장 8)를 반영했다. 15.16절과 다르면 이 절이 맞다.

- **다시 매기기는 staged에서**(필수 2 — 정공법): World에 `RemapStagedEntities(ConstructionContext&, TypeRegistry&, nodes, callbacks, issued)`를 더한다. `RemapEntities`와 같은 규칙(대응표·겹침 검사·`deriveExpanded`·`cleared`·`clearUnmatched`)이고, Actor는 트랜잭션 `GetForWrite`, 값 읽기·쓰기는 `PathRead`·`PathWrite(PathTarget::Staged)`(ReadOnly를 막지 않고 통지 없음)다. 배치 원소 hook은 받지 않는다(Level 노드가 있으면 `InvalidArgument`). 두 함수는 훑기 본체를 함께 쓴다. 그래서 15.16절 3·4단계의 순서를 15.6절로 되돌린다 — 묶음마다(묶음 순서대로): 추가 중첩 층을 각각 G로 다시 매김(그 층 원형 내용만 — 순수 G frame) → 집합 적용(`ApplyStaged`) → 주 층 attach N이 있으면 묶음 실효 노드 전부를 N으로 다시 매김. 끝 검사(identity·`clearUnmatched`)도 Commit 전에 staged로 하고 그 뒤 Commit이다. G 다시 매기기가 집합 payload를 건드리지 않으므로 추가 중첩 층의 frame 겹침은 없다.
- **frame 겹침 검사는 N 다시 매기기만**(필수 2 (b)·권장 5): 묶음의 N 대응표 from 집합 F_N(주 층 원형 Actor Entity, G 다시 매긴 뒤의 `Derive(G, a)`, 추가 Actor NodeGuid, 지운 Actor Entity)과 바깥 집합 O(본문 층 `NodeEntity`, 다른 묶음의 펼친 주소 Entity)의 교집합 A가 비지 않고, 집합 항목 가운데 대상 노드 타입이 `MayHoldSoftEntityIds`인 값·key 항목 또는 그런 타입의 추가 노드가 있으면 실패한다(`Unsupported`·`PrefabDuplicateNodeGuid`, Error 로그는 A의 첫 값과 중첩 prefab). 색 하나 바꾼 override처럼 SoftEntityId를 담을 수 없는 항목만 있으면 통과한다. 15.16절 2단계의 검사를 이것으로 바꾼다.
- **주소 모호성**(필수 2 (c)·권장 6): 층 묶음 plan은 집합의 추가 노드 NodeGuid가 주 층의 빈 경로 NodeGuid 또는 주 층 `NodePaths` 경로 머리와 같으면 `InvalidArgument`·`PrefabDuplicateNodeGuid`와 Error 로그다(주소가 어느 층인지 갈리지 않는다). 끝 `NodeEntity` 유일 위반도 내부 오류가 아니라 `PrefabDuplicateNodeGuid`·Error 로그다.
- **추가 Object의 선언 subobject**(필수 1): `CreateAdded`가 만든 선언 subobject는 `set.added`에 DeclaredSubobject 항목이 없어도 노드다. 펼친 노드 순서에서 추가 Object 바로 뒤에 그 선언 subobject를 선언 표 순서로 둔다(항목이 있으면 그 handle). 노드 정보는 `PrefabSubobjectNodeGuid(추가 NodeGuid, SubobjectGuid)`·ClassSubobject·집합 층 경로다. 다시 매기기·끝 검사 노드 목록에도 넣는다. 안전장치로 펼친 root들의 `CollectInners(DepthFirst)` 합이 노드 집합과 같은지 대조한다(다르면 내부 오류 `InvalidArgument`·Error 로그).
- **crossReferences 쓰기**(필수 3): 행을 쓰기 전에 경로 해석으로 분류한다 — 강한 단일 자리(최상위·struct 멤버)는 staged `PathWrite`, 강한 Registry 컨테이너 원소(ObjectRefArray·ObjectRefMap·StructRefArray 원소)는 준비 사본(`WithReferences`)을 거친 staged 쓰기, weak 자리는 늘 Commit 뒤 `PathRestoreWeakReference`(staged weak 대상은 게시된 객체만 된다), 참조 자리가 아니면 `CorruptData`·`CorruptPackage`다. 컨테이너 원소 길이 동작이 문서와 다르면 구현이 이 절을 고친다.
- **지운 Actor 귀속**(권장 4): N 다시 매기기의 `deriveExpanded`는 주 층과 추가 중첩 층에서 지운 Actor 모두(`a_del` 또는 `Derive(G, a_del)` → 빈 값)를 담는다 — 진단 layer는 그 묶음이다. 끝 검사는 묶음 밖에서 가리킨 값만 맡는다.
- **판정 칸**(권장 7): 펼친 원형의 `Judged()`는 다시 인코딩한 표의 판정(changedDefaults 빔)이고, 층에서 온 기본값 변경은 따로 bool(`layerChangedDefaults_`)이다. `ChangedDefaults()` = 둘의 합.
- **이벤트 바인딩**(권장 8): 층 `BeginWorldBody`의 `keepUnresolvedEventBindings`는 Editor 해석이면 참(못 찾은 바인딩을 원형에 남겨 편집기 저장이 잃지 않게), Cooked면 거짓이다.
- **Name pool 병행**(권장 9): `sources.names` pool은 해석이 끝날 때까지 살아야 하고, worker 해석이면 그 pool의 allocator도 thread-safe여야 한다(Game 스레드가 같은 pool에 intern한다 — `NamePool.h` 계약). 15.6절 worker 계약에 더한다.
- **조회 길**(권장 10):
  - `FinishPrefabArchetype`이 원형의 `Asset()`·`ResolvedRevision()`을 그 항목의 (AssetId, 키)로 채운다 — `out.resolved`는 `Array<SharedPtr<const PrefabArchetype>>`이고 캐시는 `Insert(archetype)` 그대로다.
  - 넣기: 안쪽 원형 넣기 실패는 Warning과 계속, 뿌리 넣기 실패는 지금처럼 조회 실패. OutOfMemory 실패는 기억하지 않는다(3.11절).
  - 재진입: 게임 `ArchetypeOf`·편집기 `VisitArchetype`은 공급 borrow(`AssetManager::With`·visit) 안에서 원형을 구한다. 걷기·펼치기를 그 안에서 돌리지 않는다 — 새 `GetPrefabArchetypeById(cache, sources, allocator, types, configuration, id, failure)`가 공급 `with` 안에서는 구성 칸 여부와 평범한 경로(키 → 캐시 → 입력 복사)만 하고, 구성 칸이 있으면 `with`를 나온 뒤 `CollectPrefabResolveInput`·`ResolvePrefabResolveInput`을 부른다. 두 호출자는 이 함수로 바꾼다. 기존 `GetPrefabArchetype(package, asset)`은 평범한 prefab만 받고 구성 칸이 있으면 계약 위반 `InvalidArgument`·Error 로그다.
  - 본문 층 입력은 base·overrides·nested·crossReferences를 비운 사본이다.
- **시험 더함**(권장 11 — PF6c2·3에 나눠 둔다): 선언 subobject를 가진 클래스의 추가 노드를 펼쳐 왕복 spawn, 형제 묶음·추가 중첩 층과의 겹침(SoftEntityId 없는 값 override는 성공), 추가 NestedInstance G = 주 층 경로 머리 거부, weak 행·강한 배열 원소 행·weak 배열 원소 행, Cooked 펼치기(Cooked 기본값 대비 Record·EditorOnly 없음·judged 구성), 추가 중첩 층에서 지운 Actor를 주 층·payload가 가리킴(비움·진단 귀속), 추가 Component의 parent가 추가 중첩 층 노드, ChangedDefaults 전파와 빈 `Judged()`, 안쪽 원형 캐시 넣기 뒤 다른 뿌리 적중, 안쪽 실패가 뿌리 키로 기억되고 고치면 풀림, `ResolveIssues` layer 귀속. PF6c1에 `EntityRemap_StagedMatchesPublished`(World — staged와 게시 판이 같은 결과, Level 노드 거부)를 더한다.

### 15.18 PF6c1 구현 반영(개정 9)

15.16·15.17절 PF6c1을 구현하며 정한 것이다. 앞 절과 다르면 이 절이 맞다.

- **World**: `RemapEntities`·`RemapStagedEntities`가 훑기 본체(`RemapImpl`)와 객체 자리(`RemapSite` — 게시는 `PathRestoreValue`·Resolve, staged는 `PathWrite(PathTarget::Staged)`·트랜잭션 `Get`/`GetForWrite`)를 함께 쓴다. staged 판의 Level 노드 거부는 트랜잭션 `AcquireType`이 `Level`이면 `InvalidArgument`와 Error 로그다. staged에서는 편입 여부를 보지 않는다(공개 전 객체는 편입될 수 없다).
- **override 진단 헤더**: `PrefabOverrideEntryKind`·`PrefabOverrideBodyEntry`·`PrefabOverrideIssue`·`LogPrefabOverrideIssues`를 `Prefab/PrefabSpawn.h`에서 새 `Prefab/PrefabOverrideIssue.h`로 옮기고 `PrefabArchetypeLayer{asset, path}`·`PrefabArchetypeIssue`를 같이 둔다(원형 헤더가 spawn 헤더를 품지 않게 — `PrefabSpawn.h`가 그 헤더를 품는다).
- **원형**: `FindNode(Span<const Guid> path, const Guid& node)`를 공개한다(층 묶음 plan이 경로 머리를 떼어 찾는다). `FindNode`는 색인(주소 Entity) 적중 뒤 경로·NodeGuid가 정말 같은지 대조한다. `RootAnchorPath(r)`의 r은 `Roots()` 번호다. `NodeEntity`·`RootAnchorPath`의 범위 밖 번호는 fatal(계약 위반)이다.
- **`FinishPrefabArchetype`**(Private `PrefabArchetypeFinish.h` — `PrefabArchetypeParts`를 옮겨 받고 NodeTable을 따로 받는다): 경로 칸이 비면 평범한 원형(빈 경로 하나·모두 0)이다. 부품 계약(NodeTable·노드 경로 길이, 경로 번호 범위, 0번 빈 경로, 경로·transforms 길이, `MaxPrefabNestingDepth`)은 `InvalidArgument`와 Error 로그, 주소 겹침은 `InvalidArgument`·`PrefabDuplicateNodeGuid`와 Error 로그다. `ResolvePrefabArchetype` 3단계가 이것을 부른다(0단계 구성 칸 거부는 PF6c3까지 둔다).
- **`EncodePrefabNodes`**(Private `PrefabBodyNodes.h`): `EncodePrefabBody`와 공통 본체(노드 수 한도·저장 가능 검사·`EncodeWorldBody`·집합 밖 참조·Entity 거부·NodeTable 읽기)를 함께 쓴다. `EncodePrefabBody`는 선언 subobject 종류·SubobjectGuid를 인코딩한 NodeTable에서 읽어야 하므로 이 함수를 부르지 않고 공통 본체 뒤에 노드 정보를 만든다(15.16절 "정한 뒤 부른다"를 고친다 — byte는 그대로). Required null은 인코딩 hook이 처음 `RequiredMissing`(노드 번호·필드)을 기억해 Error 로그로 남긴다(`EncodePrefabBody`도 같다).
- **층 묶음 plan**: `AddedNodePlan::layer`(NestedInstance가 묶인 층 번호)를 더하고 그 노드는 객체를 만들지 않는다(`CreateAdded`가 건너뛴다 — 그 층이 노드다). 층 없는 NestedInstance는 지금처럼 `Unsupported`다. 원형 주소는 이제 늘 `FindNode(경로, NodeGuid)`로 푼다(15.7절 PF6d 항목을 앞당겼다 — 평범한 원형의 빈 경로 주소는 같은 결과). 실효 루트 Entity(`rootGuids`)는 주 층이면 원형 `NodeEntity`, 추가 중첩 층이면 `DerivePrefabEntityId(G, NodeEntity)`다. 층 계약 위반(층 없음·주 층 null 또는 attach·층 원형 null·attach 빔·attach가 NestedInstance 추가 노드가 아님·같은 attach 둘)은 `InvalidArgument`와 Error 로그다. 주소 모호성은 모든 추가 노드(Object·DeclaredSubobject·NestedInstance)의 NodeGuid를 본다. `ApplyStaged`는 staged 노드 수·노드 정보 수가 `archetypeCount`와 다르면 `InvalidArgument`와 Error 로그다. `ReportBodyReferences(stage, layer)`의 layer 기본값은 0이다(spawn 그대로).
- **공급 Name pool**: 게임 공급은 `PrefabWorld::Assets()`의 `AssetManager::Registry().Names()`(AssetManager 없으면 null), 편집기 공급은 `EditorPackageSet::Registry().Names()`(set 없으면 null)다. 걷기는 들어올 때 `out.names = sources.names`다. 시험의 감싼 공급은 원 공급을 통째로 복사한 뒤 `with`·`user`만 바꾼다.
- 시험이 직접 부르는 Private 함수(`FinishPrefabArchetype`·`EncodePrefabNodes`·층 묶음 `BuildOverridePlan`)는 `ROCKS_PREFAB_API`로 내보낸다(공개 헤더에는 없다 — `<Prefab/Private/...>`로 품는다).
- **시험**(World 둘·Prefab 여섯): `EntityRemap_StagedMatchesPublished`·`EntityRemap_ClearUnmatchedSoftEntityIds`, `PrefabArchetype_PlainAddressModel`, `PrefabArchetype_FinishNestedAddresses`(경로 표·주소 Entity·다른 경로 같은 NodeGuid·root 앵커 경로·진단·층 기본값 변경), `PrefabArchetype_FinishRejectsMalformedParts`(부품 계약 일곱 경우), `PrefabBody_EncodeNodesExplicitOrder`(같은 byte·다른 순서·겹친 NodeGuid·종류·SubobjectGuid 대조·집합 밖 참조·Entity·Required·한도·Cooked), `PrefabOverridePlan_LayeredAddresses`(층 주소 풀이·삭제 조각·실효 루트·한 원형 판), `PrefabOverridePlan_LayerContractAndAmbiguity`. `PrefabResolve_CollectsEachInputOnce`에 입력 Name pool 단언을 더했다.

### 15.19 PF6c1 리뷰 반영(개정 10)

15.18절 구현 리뷰에서 고친 것이다. 앞 절과 다르면 이 절이 맞다.

- **`FinishPrefabArchetype` 부품 계약 추가**: 0번 뒤 경로가 비거나, 경로에 0 인스턴스 ID가 있거나, 같은 경로 행이 둘이면 `InvalidArgument`와 Error 로그다(빈 경로가 둘이면 같은 주소가 두 경로 번호로 갈리고, 0 ID는 실효 Entity 파생이 정의되지 않는다).
- **`EncodePrefabNodes`의 주소 Entity 인자**: `nodeEntities`(노드마다 원형 `NodeEntity` — PF6c2는 그 주소 Entity를 넘긴다)를 받는다. 길이가 노드 수와 다르거나, Actor 노드의 인코딩 Entity ID가 그 칸과 다르면 `InvalidArgument`와 Error 로그다(본체의 Actor Entity가 주소 모형에서 벗어나지 않게 — Actor 아닌 칸은 보지 않는다).
- **층 묶음 plan의 층 없는 NestedInstance**: 층을 둘 이상 넘겼는데 층에 묶이지 않은 NestedInstance 추가 노드가 있으면 계약 위반이다(`InvalidArgument`와 Error 로그 — 한 층 판은 지금처럼 `Unsupported`).
- **주소 모호성 검사의 범위**: 추가 노드 NodeGuid와 원형 노드(빈 경로 NodeGuid·경로 머리)가 겹치면 거부하는 검사는 층 묶음 plan만이 아니라 한 원형 판(spawn·레벨 배치)에도 적용된다. 전에는 추가 노드가 원형 노드 NodeGuid를 써도 spawn이 됐으나 이제 `InvalidArgument`·`PrefabDuplicateNodeGuid`로 실패한다(행동 변경 — 그런 집합은 저장 주소가 어느 노드인지 갈리지 않는다).
- **PF6c2 규칙(진단 층 번호)**: 추가 중첩 층 노드의 진단 `PrefabArchetypeIssue.layer.path`는 그 노드를 품은 층의 경로 번호(펼친 원형의 경로 표 번호)다. 층 asset은 그 층 원형 asset이다.
- **시험 보강**: `PrefabArchetype_FinishRejectsMalformedParts`에 세 경우(뒤 경로 빔·0 인스턴스·같은 경로 행), `PrefabBody_EncodeNodesExplicitOrder`에 주소 Entity 불일치·Actor 아닌 칸 무시·Outer가 Inner 뒤·Cooked가 Editor보다 짧음, `PrefabOverridePlan_LayeredAddresses`에 주 층 삭제·중첩 선언 subobject 삭제(`PrefabRemoveNotAllowed`), `PrefabOverridePlan_LayerContractAndAmbiguity`에 층 없는 NestedInstance·DeclaredSubobject 모호성, 새 `PrefabOverride_AddedNodeGuidClashRejected`(평범한 원형 spawn의 NodeGuid 겹침 실패).

### 15.20 PF6c2 상세(개정 11)

15.16·15.17절 PF6c2를 둘로 나누고 PF6c1 재확인 리뷰(권장 1·참고 1)를 반영한다. 앞 절과 다르면 이 절이 맞다.

- **나누기**: PF6c2a(펼치기 뼈대 — 항목 후위 해석, 기준 묶음·본문 층·`nested` 묶음, 경로 표, 노드 한도, frame 겹침, 임시 Registry·Stage·적용·N 다시 매기기·끝 검사·인코딩·마무리, 추가 Object의 선언 subobject 노드, 진단 귀속) → PF6c2b(추가 중첩 층과 G 다시 매기기, `crossReferences` 행, weak 행 Commit 뒤 쓰기, Cooked 시험 보강). PF6c2a는 추가 NestedInstance나 `crossReferences`가 있는 입력을 `Unsupported`와 Error 로그로 거부한다(조용히 버리지 않는다 — PF6c2b가 이 거부를 지운다). PF6c2b는 묶음 층 수가 "집합의 NestedInstance 수 + 1"인지 단언한다(계약 위반 `InvalidArgument` — 주 층만 넘기는 실수가 spawn의 `Unsupported`로 보이지 않게).
- **진단 귀속**(재확인 권장 A — 15.19절 "층 asset은 그 층 원형 asset"을 고친다): `PrefabArchetypeLayer.asset`은 진단을 낸 저장 값의 prefab이다. 펼친 원형의 진단은 늘 펼친 prefab 자신의 집합·본문에서 나므로 그 원형의 `Asset()`이다(안쪽 prefab의 진단은 안쪽 원형에 있고 다시 담지 않는다). `path`는 진단 노드를 품은 층의 경로 번호다. 노드가 있으면 그 노드의 펼친 경로 번호이고, 대상 노드가 없으면(사라진 노드·고아·만들지 않은 추가 노드) 그 묶음 주 층 접두의 경로 번호다. 항목 진단의 집합은 path 머리로 가린다(기준 묶음·본문 층은 빈 경로, `nested[i]` 묶음은 [N_i]로 시작). 그래서 경로 표는 쓰는 노드가 없어도 층 접두 행과 층 원형 경로 행을 모두 둔다. `OverrideApply`는 진단마다 실효 노드 번호(없으면 표지 `MissingNode`)를 따로 기억해 펼치기가 경로 번호를 정한다(`IssueNodes()` — 진단 수신 목록에 이 적용이 더한 진단과 같은 순서).
- **Finish 같은 경로 행 검사**(재확인 참고): 경로 행 수는 노드 수보다 많을 수 있다(지운 층의 접두 행). 그래서 두 겹 훑기 대신 행 키 해시(`DerivePrefabAddressEntity(path, 빈 Guid)`)로 찾고, 적중하면 실제 경로를 대조한다. 키가 우연히 같고 경로가 다르면 그 행만 앞 행과 선형으로 대조한다.
- **항목 후위 해석**: 항목을 AssetId 색인으로 두고 뿌리부터 명시 스택으로 깊이 우선 걷는다. 자식은 기준, `nested[i].prefab`, 집합들의 NestedInstance prefab이다. 자식 항목이 없으면 계약 위반(`InvalidArgument`와 Error 로그)이다. 걷기가 순환을 이미 거부했으므로 스택은 사슬 길이 이하다. 캐시 원형 항목의 구성이 다르면 계약 위반이다. 새로 해석한 원형의 `Asset()`·`ResolvedRevision()`은 그 항목의 (AssetId, 키)이고, `out.resolved`에 해석 순서로 담긴다(뿌리가 마지막, `out.root`도 뿌리).
- **본문 층 원형**: 입력의 본문 칸(body·nodeInfo·표·objectCount)을 옮긴 입력을 `ResolvePrefabArchetype`으로 해석한다(asset은 그 prefab, 키는 빈 값 — 캐시하지 않는다).
- **임시 Registry**: 문맥 ID는 `{PrefabExpandContextHigh, 프로세스 원자 순번}`이고, `RegistryOptions::names`는 입력 pool이다(null이면 계약 위반 `InvalidArgument` — Name 값을 담은 집합을 쓸 수 없다). 정책은 없다. transaction은 Registry보다 먼저 끝내고, Commit 뒤 쥔 root를 놓은 뒤 `Shutdown`한다. `Shutdown` 실패는 해석 실패다(Error 로그).
- **적용 문맥**: `OverrideApply`의 skippedFlags는 spawn과 같은 `PrefabSpawnSkippedFlags`다(같은 집합을 spawn과 같이 판정). Required hooks는 null이다(끝 인코딩이 판정). Stage의 `skippedFlags`는 0이다.
- **추가 Object의 선언 subobject 노드**(15.17절 필수 1): `OverrideApply::AddedSubobjects(index)`가 추가 Object index가 만든 선언 subobject handle을 소유 타입 선언 표 순서로 준다(만들지 않은 Object는 빈 목록). 펼친 노드 순서에서 그 Object 바로 뒤에 둔다(DeclaredSubobject 항목이 있으면 그 항목은 같은 handle이라 따로 두지 않는다).
- **frame 겹침**: 15.17절대로 N 다시 매기기 묶음마다 본다. O는 본문 층 `NodeEntity`와 다른 묶음의 펼친 주소 Entity다. SoftEntityId를 담을 수 있는 항목은 대상 노드 타입이 `MayHoldSoftEntityIds`인 값·key 항목과 그런 타입의 추가 노드다.
- **spawn의 주소 Entity**(PF6c2a 구현에서 확인 — 15.7절 목록 이행): 집합 없는 spawn의 root Entity(`rootGuidOf`)는 원형 `NodeEntity(root)`다(같은 안쪽 prefab을 두 번 중첩하면 NodeGuid가 같아 Entity가 겹친다). spawn 집합의 지우기 대응(`AddRemovedEntities`)도 원형 노드는 `NodeEntity`, 추가 노드는 그 NodeGuid다(펼친 원형에서 지운 중첩 노드를 가리키는 값은 `Derive(N, NodeGuid)`다). 평범한 원형은 `NodeEntity` = NodeGuid라 결과가 같다.
- **시험(PF6c2a)**:
  - `PrefabVariant_ChainAppliesBaseFirst`, `PrefabVariant_AddedNodesOnlyInOverrides`(선언 subobject를 가진 추가 Object 펼쳐 spawn 왕복), `PrefabNesting_OuterOverrideBeatsInner`(같은 prefab 중첩 둘 spawn)
  - `PrefabResolve_NodeLimitAfterExpansion`, `PrefabResolve_NestedAddedActorAndPayloadEntityPrefixed`(spawn 집합으로 중첩 노드 지우기 포함), `PrefabResolve_RemovedNestedNodeSoftEntityCleared`(`ResolveIssues` 귀속 asset·path), `PrefabResolve_RequiredMissingAfterExpansion`, `PrefabResolve_FrameCollisionRejected`
  - `PrefabResolve_ChangedDefaultsPropagate`(전파와 빈 `Judged()`), `PrefabResolve_ExpansionContractAndLaterStage`(항목 0개·자식 항목 없음·캐시 원형 구성 다름·이름 pool 없음, PF6c2b 몫 입력 거부)
- **시험(PF6c2b)**: `PrefabResolve_EntriesInsideAddedNestedInstance`, `PrefabNesting_CrossReferencesFilled`, weak 행·강한 배열 원소 행·weak 배열 원소 행, Cooked 펼치기, 추가 중첩 층에서 지운 Actor를 주 층·payload가 가리킴, 추가 Component의 parent가 추가 중첩 층 노드, 형제 묶음·추가 중첩 층과의 겹침.

### 15.21 PF6c2a 리뷰 반영(개정 13)

구현 리뷰(치명 0·중요 2·권장 4)를 반영한다. 앞 절과 다르면 이 절이 맞다.

- **노드 한도는 plan 뒤에 센다**(권장 1): 층 원형 노드 수 + 만드는 추가 노드 수(NestedInstance 제외) + 아는 타입 추가 Object마다 그 선언 subobject 수다. 그래서 검사는 `BuildOverridePlan` 뒤, Stage 전이다(넘치면 지금처럼 `CapacityExceeded`·`PrefabNodeLimit`와 Error 로그 — 끝 인코딩까지 가지 않는다).
- **선언 subobject 노드 Guid**(권장 2): 추가 Object의 선언 subobject 자리에 DeclaredSubobject 항목이 있으면 펼친 노드 Guid는 그 항목의 주소 NodeGuid다(항목 진단의 `issue.node`와 같게). 항목이 없으면 `PrefabSubobjectNodeGuid(Object NodeGuid, SubobjectGuid)`다.
- **입력 모양 계약**(권장 3): 기준이 있는데 본문 칸(body·objectCount)이나 `nested`가 있거나, 기준이 없는데 `overrides`가 비지 않았으면 계약 위반 `InvalidArgument`와 Error 로그다(손으로 만든 입력의 칸을 조용히 버리지 않는다 — 걷기는 `ValidatePrefabComposition`이 이미 막는다).
- **경로 transform이 있는 원형의 spawn 거부**(권장 4): 중첩 transform은 PF6d 앵커·구움이 적용한다. 그 전에는 경로 표에 항등이 아닌 transform이 있는 원형을 spawn하면 `Unsupported`와 Error 로그다(중첩 Actor를 원점에 조용히 두지 않는다). PF6d가 이 거부를 지운다.
- **시험 보강**(중요 1·2와 참고): `PrefabResolve_FinalCheckClearsUnmatched`(바깥 본문을 가리키는 중첩 값은 남고 없는 Entity를 가리키는 값은 끝 검사가 비움, 진단 path는 그 노드 경로 — 묶음 둘의 path 구분), `PrefabNesting_TwoLevelsAndVariantOfNested`(두 단 중첩 `[N, M]` 주소 Entity·`FindNode`·높이 2, 중첩을 가진 prefab을 기준으로 둔 variant의 `instancePath` 주소), `PrefabResolve_NestedTransformsAndSpawnGuard`(경로 transform 잇기, spawn 거부), 추가 노드 frame 겹침, 원형도 입력도 없는 항목, 캐시 자식으로 성공, 추가 Object 선언 subobject handle spawn 확인.

### 15.22 PF6c2b1 상세(개정 14)

15.20절 PF6c2b를 둘로 나눈다. PF6c2b1은 추가 중첩 층과 G 다시 매기기, 층 수 단언, Cooked 시험이다. PF6c2b2는 `crossReferences` 행(강한 단일·컨테이너 원소는 staged 쓰기, weak는 Commit 뒤 쓰기)이고 쓰기 API 조사가 필요해 착수 때 세부를 쓴다. PF6c2b1은 `crossReferences`가 있는 입력을 지금처럼 `Unsupported`로 거부하고, 추가 NestedInstance 거부는 지운다. 앞 절과 다르면 이 절이 맞다.

- **추가 중첩 층**: 묶음의 주 층 뒤에 집합의 NestedInstance 추가 노드마다(추가 노드 순서) 층 하나를 둔다. 원형은 그 `prefab`의 해석 원형이고, attach G는 그 추가 노드의 주소 NodeGuid다. 접두는 주 층 접두 + `[G]`, transforms는 주 층 접두 transforms + 그 추가 노드 `transform`이다. 층 묶음 plan에는 `{원형, G}` 층으로 넘긴다(주 층은 `{원형, 빈 Guid}`).
- **층 수 단언**: plan을 만들기 전에 묶음 층 수가 "집합의 NestedInstance 수 + 1"인지 본다. 다르면 계약 위반 `InvalidArgument`와 Error 로그다.
- **G 다시 매기기**(15.17절 순서): 모든 층 Stage 뒤, 묶음 적용 전에 추가 중첩 층마다 그 층 staged 노드만 `RemapStagedEntities`로 다시 매긴다. issue는 `Derive(G, old)`이다. `deriveExpanded`는 그 층에서 만들지 않은 노드(null 자리)의 `NodeEntity` → `Derive(G, NodeEntity)`다. 지운 Actor를 가리키는 층 안 값도 G frame으로 옮겨 두면, 뒤의 N 다시 매기기 `deriveExpanded`(`Derive(G, a_del)` → 빈 값)가 묶음 진단으로 비운다. variant 묶음은 N 다시 매기기가 없어 끝 검사가 비운다. 집합 payload는 건드리지 않는다(순수 G frame).
- **N 다시 매기기의 지운 노드**: 추가 중첩 층에서 만들지 않은 원형 노드의 from은 `Derive(G, NodeEntity)`다(주 층은 지금처럼 `NodeEntity`, 추가 노드는 그 NodeGuid).
- **frame 겹침**: F_N에 추가 중첩 층 노드의 `Derive(G, NodeEntity)`를 더한다. O에서는 자기 묶음의 층(주 층과 추가 중첩 층)을 모두 뺀다.
- **출력·귀속**: 묶음 실효 노드 순서는 주 층 → 추가 중첩 층(추가 노드 순서) → 추가 노드 주소 순이다(plan 실효 번호 순서와 같다). 추가 중첩 층 노드의 경로는 그 층 접두를 이은 경로이고, 진단 path도 그 노드의 펼친 경로다. 집합 추가 Object·선언 subobject의 경로는 부모가 추가 중첩 층 노드여도 묶음 주 층 접두다(추가 노드는 그 집합의 층에 속한다 — 15.3절).
- **시험**:
  - `PrefabResolve_EntriesInsideAddedNestedInstance`: variant와 nested 집합의 추가 중첩 층, 그 안 노드 값 항목의 `[G]` 주소, 주소 Entity `Derive(N, Derive(G, g))`, 같은 prefab이 주 층과 추가 층에 있어도 frame 겹침 아님, parent가 추가 중첩 층 노드인 추가 Component(경로는 주 층 접두).
  - `PrefabResolve_AddedNestedRemovedActorCleared`: 추가 중첩 층에서 지운 Actor를 층 안 값과 payload가 가리킴. 둘 다 비고 진단 path가 갈린다.
  - `PrefabResolve_CookedExpansion`: Cooked 해석 입력, spawn 값, Cooked 고아 항목 `InvalidArgument`.
  - `PrefabResolve_NestedTransformsAndSpawnGuard`에 추가 중첩 층 transform을 더했다.
  - `PrefabResolve_ExpansionContractAndLaterStage`의 추가 NestedInstance 거부를 성공 단언으로 바꿨다.

### 15.23 PF6c2b1 리뷰 반영(개정 15)

구현 리뷰는 치명 0·중요 1·권장 2이고 코드는 15.22절과 맞다. 시험만 보강한다.

- **G frame 옮기기를 가려내는 시험**(중요 1): 같은 prefab이 주 층과 추가 중첩 층에 함께 있고 G 사본의 Actor를 지울 때, G 층의 남은 Actor 값이 주 층의 같은 Actor로 잘못 묶이지 않고 빈다. nested 묶음(N 다시 매기기가 비움)과 variant 묶음(끝 검사가 비움) 둘 다 본다 — `PrefabResolve_SamePrefabMainAndAddedLayerRemoval`. 같은 시험에서 추가 중첩 층 안 객체 참조가 지운 노드를 가리키면 `ReportBodyReferences`(층 번호 1 이상)의 진단 path가 그 노드의 펼친 경로인지 본다.
- **경로를 가진 원형의 추가 중첩**(권장 1): `PrefabResolve_AddedNestedLayerWithInnerPath` — 주소 `[N, G, M]`, Entity `Derive(N, Derive(G, Derive(M, g)))`, 그 안 값 항목, `[G, 없는 노드]` 고아 항목은 묶음 주 층 접두 경로로 귀속.
- **작은 빈틈**(권장 2): Cooked 고아 실패의 `failure.code`. G 층을 거친 frame 겹침 양성 경우는 본문 Actor Entity를 `Derive(G, x)`로 저장할 길이 복사·붙여넣기(PF7) 뿐이라 그때 시험한다.

### 15.24 PF6c2b2 상세(개정 16)

`crossReferences` 행을 펼치기에 넣고 15.22절의 `Unsupported` 거부를 지운다. 15.16·15.17절의 행 규칙을 쓰기 API(2026-12-10 Core `PropertyPath.h`·`PathTarget.h`·`PreparedReferences.h`)에 맞춰 고친다. 앞 절과 다르면 이 절이 맞다.

- **입력 계약**(어기면 `InvalidArgument`와 Error 로그 — 손으로 만든 입력): variant 입력(`base` 있음)에 행이 있음, 본문 층 없이 행이 있음, referrer ≥ 본문 노드 수, 경로 단계 0개·`MaxPropertyPathSteps` 초과·정규형 아님(indexed가 아닌데 index ≠ 0), 대상 경로 0개·`MaxPrefabNestingDepth` 초과. 본문 층은 삭제가 없어 referrer 번호가 곧 staged 노드 번호이고 펼친 노드 번호다(본문 층이 맨 앞).
- **대상 찾기**: 펼친 노드 표(주소 Entity → 펼친 노드 번호 — `CollectOutput`이 만든 주소 Entity로 만든다)에서 `DerivePrefabAddressEntity(target.instancePath, target.node)`를 찾는다. 같은 주소 Entity가 둘이면 계약 위반 `InvalidArgument`다. 중첩 집합의 추가 노드(`[N]` + 추가 NodeGuid)·추가 중첩 층 노드(`[N, G, ...]`)도 같은 표에서 찾는다.
- **분류**(`ResolvePathFields` — referrer의 staged 시작 위치): 중간 단계는 struct 필드(index 없음)나 원소가 struct인 Array의 원소(index 있음)만 된다. 끝은 셋이다.
  - 강한 단일: `ObjectReference`, index 없음(최상위·struct 멤버·struct 배열 원소의 멤버). staged `PathWrite`(트랜잭션 staged 간선)로 쓴다.
  - 강한 배열 원소: 원소가 `ObjectReference`인 Array(ObjectRefArray), index 있음. 이웃한 행이 같은 referrer·같은 컨테이너(마지막 단계 index만 다름)면 `PreparedReferences` 하나로 모아 `PathWrite(PathTarget::Staged(...).WithReferences(stage))`로 쓴 뒤 `PreparePublish`·`Publish()`(트랜잭션 `AssignReferences`)로 한 번에 바꾼다.
  - weak: `WeakObjectReference`(index 없음)나 원소가 `WeakObjectReference`인 Array의 원소(index 있음). staged weak 대상은 게시된 객체만 되므로 Commit·`FinishWorldBodyCommit` 뒤, 노드 집합 검사 전에 `PathRestoreWeakReference`로 쓴다.
- **진단**(새 항목 종류 `PrefabOverrideEntryKind::CrossReference`, entry = 행 번호, node = referrer NodeGuid, path = referrer의 펼친 경로 — 본문 층이라 0): 대상이 펼침에 없으면 그 자리는 null 그대로이고 `PrefabReferenceToRemovedNode`(Cooked도 진단만). 경로 필드가 없으면(`ResolvePathFields` `NotFound` — 클래스가 바뀜) `PrefabOverrideOrphaned`, 모양이 다르거나(`TypeMismatch`) 끝이 위 셋이 아니면(Map 값·Set·Optional·InstancedStruct 안·정적 배열·참조가 아닌 값) `PrefabOverrideTypeMismatch`, 대상 타입이 자리 기대 타입과 다르면(쓰기의 `TypeMismatch`) null 그대로와 `PrefabOverrideTypeMismatch`다. Cooked는 고아·타입 진단을 override 항목처럼 해석 실패 `InvalidArgument`로 바꾼다(13.6.4절 — `failure.code`가 그 코드). 15.16절의 "참조 자리가 아니면 `CorruptData`"는 이 진단으로 바꾼다(클래스 변경은 손상이 아니다). 배열 index가 길이를 넘으면(본문과 행이 어긋남) `CorruptData`와 Error 로그, 그 밖의 쓰기 오류는 그 오류와 Error 로그다.
- **Required**: 행은 따로 막지 않는다. 대상이 있으면 쓰고, 없어서 Required가 비면 끝 인코딩이 해석 실패로 낸다(15.11절 — 저장이 Required 자리 행을 거부하므로 정상 자료에서는 생기지 않는다).
- **fixture**: `WorldTestFixtures/PrefabFixture.h`에 `PrefabLinkActor`(Actor — `ObjectRef<Actor> strong`, `ObjectRef<SaveActor> typed`, `ObjectRefArray<Actor> crew`, `WeakObjectRef<Object> weak`, `Array<WeakObjectRef<Object>> weakList`, `int32 plain`)를 둔다.
- **시험**:
  - `PrefabNesting_CrossReferencesFilled`: 강한 단일·ObjectRefArray 원소 둘(한 묶음)·weak 단일·weak 배열 원소가 중첩 노드, 중첩 집합의 추가 Actor, 추가 중첩 층 노드를 가리킴. 펼친 원형을 spawn한 값이 그 노드의 spawn handle이다.
  - `PrefabNesting_CrossReferenceIssues`: 지운 대상(null·진단·Cooked 진단만), 없는 필드(고아), 참조가 아닌 끝·대상 타입 다름(타입 진단), Cooked 고아·타입 실패 `failure.code`, 입력 계약(variant 행·referrer 범위), 배열 index 범위 `CorruptData`.
  - `PrefabResolve_ExpansionContractAndLaterStage`의 crossReferences 거부 단언을 지운다.

### 15.25 PF6c2b2 리뷰 반영(개정 17)

구현 리뷰는 치명 0·중요 2·권장 3이다. 15.24절을 아래처럼 고친다.

- **EditorOnly 자리**(중요 1 — override key 항목과 같은 13.6.4절 규칙): Cooked 해석에서 경로 사슬 필드 플래그의 합에 EditorOnly가 있으면 그 행은 진단 없이 건너뛴다. 에디터 데이터를 뺀 빌드에서 `ResolvePathFields`가 `NotFound`이고 없는 단계가 EditorOnly 필드 ID면(referrer 클래스 스키마를 최상위 → struct 멤버·struct 원소 순서로 따라감) 역시 건너뛴다. 없는 단계가 그 밖의 필드면 고아, 그 앞 단계가 struct가 아니면(비어 있는 InstancedStruct 등) 타입 진단이다. 사슬에 Transient 필드가 있으면 타입 진단이다(저장하지 않는 자리 — 클래스가 바뀜). spawn이 건너뛰는 플래그(복제 제외)는 따로 막지 않는다(펼친 본문은 원형 값 전부를 지닌다 — 15.6절 1).
- **오류 분류는 `PropertyPathFailure::reason`으로**(권장 1): 쓰기(`PathWrite`·`PathRestoreWeakReference`)의 `TypeMismatch`와 `Unsupported`(`NoPathAccess`·`AggregateValue`)는 타입 진단, `InvalidArgument`(`IndexOutOfRange`)만 `CorruptData`, 그 밖은 그 오류와 Error 로그다. `ResolvePathFields`(failure 인자가 없다)의 `TypeMismatch`·`Unsupported`는 타입 진단, `NotFound`는 위 스키마 따라가기로 가른다.
- **준비 사본 게시 실패**(권장 2): 원소마다 검증을 마친 뒤의 `Publish()` 실패는 묶음 전체가 빠지므로 해석 실패(그 오류와 Error 로그)다.
- **그 밖**(권장 3): 입력 계약에 "대상 경로 첫 원소가 `nested` instanceGuid"를 더한다. Cooked 거부 로그는 진단 이름(`AssetDiagnosticName`)을 쓴다. 행 진단은 행 번호 순으로 담는다(분류·강한 쓰기·weak 단계 순서와 무관).
- **fixture**: `PrefabLinkActor`에 struct 멤버 `slot`(`PrefabLinkSlot{ObjectRef<Actor> target; WeakObjectRef<Object> weak}`), `StructRefArray<PrefabLinkSlot> slots`, Registry 컨테이너를 담은 struct `group`(`PrefabLinkGroup{ObjectRefArray<Actor> members}`), `ObjectRefArray<PrefabCacheActor> typedCrew`, `WeakObjectRef<PrefabCacheActor> typedWeak`, `Optional<int32> maybe`, `OrderedMap<int32, WeakObjectRef<Object>> keyed`, `InstancedStruct<> payload`, EditorOnly `editorWeak`를 더한다.
- **시험**:
  - `PrefabNesting_CrossReferenceNestedPaths`: struct 멤버 강한·weak, StructRefArray 원소 멤버 강한·weak, struct 안 ObjectRefArray 원소 둘(여러 단계 접두 묶음).
  - `PrefabNesting_CrossReferenceLateFailures`: 한 묶음 안 원소 하나만 대상 타입 다름(나머지는 써짐), Commit 뒤 weak 대상 타입 다름(Editor 진단·Cooked 실패), weak 배열 index 범위 `CorruptData`, 끝이 Optional·Map·빈 InstancedStruct 뒤 단계(타입 진단), EditorOnly 자리(Editor는 씀, Cooked는 진단 없이 건너뜀).
  - `PrefabNesting_CrossReferenceContract`에 대상 경로 첫 원소가 중첩이 아닌 경우를 더한다.
- **재확인 뒤 남긴 범위**(권장 둘 — key 항목 선례 `MissingEditorOnlyStep`과 같은 한계): `NotFound` 분류의 스키마 따라가기는 정적 스키마만 본다 — 비어 있지 않은 InstancedStruct 안에서 담긴 struct에 없는 멤버는 고아가 아니라 타입 진단이고, 에디터 데이터를 뺀 빌드에서 담긴 struct의 EditorOnly 멤버로 가는 행은 건너뛰지 않고 타입 진단(Cooked 실패)이다. 담긴 형식을 따라가는 분류는 key 항목과 함께 고친다(PF8 쿠킹 평탄화 전). `NotFound`의 EditorOnly 건너뛰기 갈래와 중첩 단계의 없는 필드(고아) 갈래는 에디터 데이터를 뺀 빌드에서만 타므로 그 빌드의 시험 대상이 생길 때 더한다.

### 15.26 PF6c3 상세(개정 18)

15.16절 PF6c3과 15.17절 "조회 길"(권장 10)을 코드 단위로 정한다. 앞 절과 다르면 이 절이 맞다.

- **`GetPrefabArchetypeById(cache, const PrefabResolveSources& sources, allocator, types, configuration, AssetId id, AssetDiagnostic* failure)`**(`PrefabResolve.h` — Game 스레드): 들어올 때 failure를 비운다. `sources.with` null·id 빔은 `InvalidArgument`다.
  1. 공급 `with(id)` 안에서 구성 칸(base·nested·crossReferences·비지 않은 overrides — 공개 `HasPrefabComposition(const PrefabAsset&)`·`HasPrefabComposition(const PrefabArchetypeInput&)`, 펼치기·지금 길·`ResolvePrefabArchetype` 판정도 이것으로 바꾼다)을 본다. 없으면 그 자리에서 지금 길 `GetPrefabArchetype(package, asset)`(키 → 캐시 → 기억한 실패 → 입력 복사 → 해석 → 넣기)을 하고 그 결과다. 있으면 표지만 남기고 나온다(borrow 안에서 걷기·펼치기를 하지 않는다 — 공급 재진입).
  2. 구성 칸이 있으면 `with` 밖에서 `CollectPrefabResolveInput`. 첫 항목이 캐시 원형이면 그것이다(뿌리 키 적중). 뿌리의 기억한 실패는 걷기가 그 오류로 돌려준다.
  3. 아니면 `ResolvePrefabResolveInput`. 실패는 뿌리 (id, rootKey)로 기억한다(`RememberFailure` — 할당 실패는 기억하지 않는다, 기억 할당 실패는 Warning과 해석 오류 그대로). 뿌리 키가 안쪽 키를 담으므로 안쪽을 고치면 뿌리 키가 바뀌어 풀린다. 안쪽 항목의 실패도 뿌리 키로만 기억한다(안쪽 prefab 따로 조회는 따로 해석한다). 기억한 실패를 다시 돌려줄 때는 로그를 남기지 않는다(첫 해석이 남겼다 — 평범한 길과 같다, 걷기의 모으기 실패 로그도 건너뛴다). 그 진단은 (오류, 기억한 코드, asset = 뿌리)다 — 첫 실패의 asset(실패한 안쪽 항목)·related는 기억하지 않는다.
  4. 성공이면 `resolved`의 안쪽 원형(뿌리 앞 전부)을 먼저 `Insert`한다 — 실패는 Warning(`Prefab {Prefab} nested archetype {Nested} was not cached ({Error}); the next lookup resolves it again`)과 계속. 뿌리 넣기 실패는 조회 실패(진단 비움 — 지금 길과 같다). 결과는 `out.root`다.
  - 해석 진단 Warning(`LogPrefabOverrideIssues`)은 해석 한 번에 한 번이다 — 다음 조회는 캐시 적중이라 다시 남지 않는다.
- **지금 길의 계약**: `GetPrefabArchetype(package, asset)`은 평범한 prefab만 받는다. 구성 칸이 있으면 계약 위반 `InvalidArgument`와 Error 로그(`Prefab {Prefab} is a variant or holds nested prefabs; look it up with GetPrefabArchetypeById`)이고 기억하지 않는다(PF6a 가드와 그 `NoteFirstFailure` 기록을 지운다). `ResolvePrefabArchetype`의 0단계도 계약 위반 `InvalidArgument`·Error 로그(`... expand it with ResolvePrefabResolveInput`)다.
- **호출자**:
  - 편집기 배치 공급(`MakePrefabPlacementArchetypes`의 resolve)은 `GetPrefabArchetypeById(cache, MakeEditorPrefabResolveSources(source), …, Editor, asset)`로 바꾼다(`VisitArchetype` 지움 — 대표 판정·열기는 `WithEditor`가 그대로 한다).
  - 게임 `ArchetypeOf`(lease spawn·`GetLeasedPrefabArchetype`)는 lease 검사(`AssetManager::With(lease)` 안에서 대표가 `PrefabAsset`인지 — 빈 lease·다른 AssetManager `StaleHandle`, 타입 `TypeMismatch`, 지금 오류 그대로)만 하고 나와서 `GetPrefabArchetypeById(prefabs.Cache(), MakeResidentPrefabResolveSources(prefabs), …, lease.Asset())`를 부른다. 호출자가 lease를 쥐고 있으므로 공급의 `AcquireResidentLease`는 성공한다.
- **spawn**: 펼친 원형의 경로 transform이 항등이 아니면 PF6d 전까지 spawn이 `Unsupported`다(15.21절 가드 그대로 — PF6d가 지운다). 항등 transform 중첩은 지금 spawn된다.
- **시험**:
  - `PrefabResolve_CollectsEachInputOnce`: "PF6c 전 거부" 둘을 계약 위반 `InvalidArgument`로 바꾸고, `GetPrefabArchetypeById(DiamondRoot)`가 노드 둘의 원형을 내고 캐시에 네 항목(뿌리·왼·오·잎)이 들어감을 더한다.
  - `PrefabResolve_LookupCachesInnerArchetypes`: 뿌리 조회 뒤 안쪽 조회가 캐시에 든 그 원형과 같은 포인터(캐시 적중 — 다시 해석하면 새 포인터)이고, 배치 공급도 같은 뿌리 원형을 준다.
  - `PrefabResolve_InnerFailureRememberedUnderRootKey`: 안쪽 holder(본문 `PrefabLinkActor` + 잎 중첩 + 범위 밖 `crew` index 행 — `CorruptData`, asset = holder)를 중첩한 뿌리 조회가 실패하고 `FindFailure(뿌리, rootKey)`가 그 오류다. 다시 조회하면 기억한 실패(asset = 뿌리 — 해석하지 않았다)이고 모으기 실패 Error 로그가 없다. 행을 지워 고치면(contentRevision 바뀜) 뿌리 조회가 성공한다.
  - `PrefabResolve_GameSourceExpandsNested`(`PrefabSpawnLeaseTests.cpp` — 리뷰 권장 2): 중첩만 prefab의 쿠킹 패키지를 상주시켜 lease 조회가 게임 공급으로 펼치고(경로 [N]의 노드 하나), 안쪽 원형도 캐시에 들며, 추적 spawn Actor Entity가 `Derive(I, NodeEntity)`다.
  - `PrefabResolve_IssuesLoggedOncePerResolve`: 지운 대상 행 진단을 가진 holder를 세 번 조회(ById 둘·배치 공급 하나)해도 Warning 한 줄(로그 sink로 센다), 원형 `ResolveIssues()` 하나.
  - `PrefabResolve_WorkerUsesCopiedBytesOnly`: 입력을 모은 뒤 잎 패키지를 닫고 다른 스레드(`platform::Thread` — join으로 끝을 기다린다, 시간 의존 없음)에서 `ResolvePrefabResolveInput`을 돌린다(시험 allocator는 `SystemAllocator` — thread-safe). 결과가 새 캐시의 Game 스레드 `GetPrefabArchetypeById`와 본문 byte·노드 정보·키·노드 수가 같다.
  - `PrefabResolve_GameSourceNotResident`(`PrefabSpawnLeaseTests.cpp`): 게임 공급의 `with`가 상주가 아닌 prefab에 `NotReady`와 Error 로그(`PrefabPlacementNotResident` — sink로 확인), prefab이 아닌 대표에 `TypeMismatch`이고, 상주 prefab의 `GetPrefabArchetypeById`는 `GetLeasedPrefabArchetype`과 같은 원형(같은 캐시)이다.

### 15.27 PF6d 상세(개정 19)

15.7절을 코드 단위로 정하고 셋으로 나눈다. 15.7절과 다르면 이 절이 맞다.

**PF6d1 — 주소·Entity 유도 자리**:

- **수집 되돌림 표**(`PrefabOverrideCollect.cpp` `BuildTables`): 원형 Actor 노드 k마다 `Derive(I, NodeEntity(k))` → 그 노드 주소다(지금은 `NodeInfo()[k].node` — 빈 경로만 맞다). 표의 값이 NodeGuid 하나가 아니라 노드 번호가 되고, `SoftEntityId` 값을 되돌릴 때는 그 노드의 원형 frame 값 `NodeEntity(k)`를 쓴다(펼친 본문 값과 같은 frame — 원형 값과 비교하는 수집 규칙 13.7절이 그대로 맞다). 추가 Actor(빈 경로)는 지금 그대로다.
- **되돌리기**(`PrefabOverrideRevert.cpp`): 원형 값의 `SoftEntityId`(펼친 본문의 주소 Entity e)를 인스턴스 값으로 바꾸는 자리는 `nodeIndex_`(NodeGuid → 노드)를 주소 Entity → 노드 색인(`FindNode`가 쓰는 색인 — `NodeEntity`)으로 바꾸고 `Derive(I, e)`로 쓴다.
- **지운 Actor 집합**(`removedActors_` — `RemovedTargetCleared`가 원형 `SoftEntityId` 값과 비교): `NodeEntity(k)`로 채운다(펼친 본문 값과 같은 frame — NodeGuid로 두면 지운 중첩 Actor를 가리키던 값마다 빈 Guid 항목이 거짓으로 생긴다).
- **수집 주소의 경로**(PF6d3에서 앞당김 — 같은 잎을 두 번 중첩하면 빈 경로 주소 둘이 같아진다): 원형 노드 주소 표는 `instancePath = Paths()[NodePaths()[k]].path`다. 추가 노드 NodeGuid 겹침 검사는 적용의 15.17절 판정과 같게 빈 경로 원형 NodeGuid·경로 머리·다른 추가 노드만 본다(중첩 층 NodeGuid와 같아도 주소가 갈린다).
- **조회**: `FindPrefabNode(prefabs, instance, const PrefabNodeAddress&)`를 더한다(원형 `FindNode(주소)` → 기록 `nodes[k]`, 추가 노드는 빈 경로에서만). 기존 Guid 판은 빈 경로 주소다.
- **레벨 복제 배치 다시 매기기**(`PrefabPlacementRemap.cpp`): hook은 `EntityRemapAssets`(열린 패키지 찾기)만 받으므로 원형을 해석하지 않고 **구성 걷기**로 노드 Entity 상위 집합을 만든다 — 배치 prefab P에서 시작해, P가 variant면 기준을 같은 접두로, 아니면 본문 Object 노드 NodeGuid를 접두 주소 Entity로, `nested[i]`마다 접두 + [N_i]로, 집합(`overrides`·`nested[i].overrides`)의 추가 Object는 그 집합 접두의 주소 Entity로, 추가 NestedInstance G는 접두 + [G]로 내려간다. 지운 노드도 넣는다(대응이 남아도 그 값이 없으면 바뀌지 않는다 — 지금 규칙). override 주소는 **그 집합의 접두**를 붙여 `DerivePrefabAddressEntity(집합 접두 + 경로, node)`로 더한다(`nested[i].overrides`·variant 기준 층 집합의 주소는 그 prefab 기준이다). 열리지 않은 prefab·깊이 `MaxPrefabNestingDepth` 초과·기준 사슬 `MaxPrefabBaseDepth` 초과(순환 포함)·항목 수 `2 × MaxPrefabNodes` 초과는 그 가지(항목 수는 그 배치의 나머지)만 Warning(`PrefabPlacementRemapNoPrefab` 문구에 까닭)과 건너뜀이다(복제 자체는 계속 — 지금 규칙). 꺼낸 일 수도 `2 × MaxPrefabNodes`에서 멈춘다(본문 없는 prefab의 분기 순환은 결과가 늘지 않는다 — 개정 22). 한도 Warning은 배치마다 한 번이다. 기준·중첩 가지의 NotFound가 아닌 조회 오류(찾기 오류·null handle·PrefabAsset 아님)도 그 가지만 Warning 뒤 건너뛴다(해석의 `PrefabMissingNested`와 같은 범위 — 배치 prefab 자신의 오류만 복제 실패, 개정 22). 상위 집합인 까닭: 대응은 값이 그 from과 같을 때만 쓰이고 from은 `Derive(옛 I, 주소 Entity)`라 배치 사이 겹치지 않는다(같은 instanceGuid 배치는 이미 거부). 배치 안 중복은 주소 Entity 값으로 정렬해 지운다.
- 시험: `PrefabNesting_SamePrefabTwiceHasDistinctAddresses`(같은 잎을 두 번 중첩한 원형을 추적 spawn — 두 Actor Entity가 다르고 `Derive(I, NodeEntity)`이며 `FindPrefabNode(주소)`가 각 Actor, 빈 경로 Guid 판은 NotFound), `PrefabNesting_CollectRevertOnNestedNode`(중첩 노드 Actor의 `SoftEntityId`가 다른 중첩 노드를 가리킨 값을 수집하면 원형 값과 같아 항목 없음, 값을 바꾸면 경로 있는 그 노드 주소 항목, 되돌리면 `Derive(I, e)`로 돌아옴, 지운 중첩 Actor를 가리키던 값은 항목 없음), `PrefabPlacementRemap_DeriveWalksVariantAndNestedNodes`(hook 단위 — 시험 배치 장면은 평범한 prefab만 저장하므로 PrefabAsset을 메모리에 두고 찾기로 넘긴다: variant 기준 + 추가 중첩 G, 같은 잎 두 번 중첩, 경로 있는 `nested[i].overrides` 주소에 집합 접두, 사라진 노드·원형에 없는 경로 주소, 배치 주소와 걷기의 겹침 제거, ClassSubobject 제외. 잎 prefab이 열리지 않으면 그 본문 몫만 빠지고, 자기 중첩 순환은 깊이 한도에서 멈춘다. 대응 적용은 바뀌지 않아 기존 `PrefabPlacement_DuplicateReissuesInstanceAndDerivedIds`가 맡는다), 리뷰 반영(개정 22) `PrefabPlacementRemap_DeriveWalkLimitsAndBranchErrors`(기준 사슬 순환·본문 없는 분기 순환·가지 조회 오류 건너뜀·뿌리 조회 오류 실패), `PrefabNesting_AddedNodeGuidAgainstNestedNodes`(중첩 층 NodeGuid와 같은 추가 Actor는 수집·spawn, 경로 머리·빈 경로 원형 NodeGuid와 같으면 `PrefabDuplicateNodeGuid`).
- **PF6d1 뒤 남은 범위**: 명시 override(`PrefabExplicitOverrides`)는 PF6d3 전까지 NodeGuid 열쇠라 같은 잎 두 사본에 함께 걸린다(PF6d3 명시 override 주소 열쇠가 고친다).

**PF6d2 — 앵커·구움**(P6-D5):

- **World 앵커 frame**(개정 21 — 교차검증 필수 1): 앵커 항목이 앵커 Transform과 함께 **앵커 frame**(`Mat4d` — 없으면 항등)을 지닌다. 월드 행렬 = 상대 × frame × 앵커 × 부모 frame(행렬 곱 — shear를 그대로 지니고 실패하지 않는다, 3.10절 "중첩 앵커도 행렬"). `SetComponentAnchor(s)`는 앵커만 바꾸고 frame은 둔다. `SetComponentAnchor(component, anchor, const Mat4d& frame)` 판과 `GetComponentAnchorFrame(component)`(앵커 없음 NotFound)를 더한다. `ClearComponentAnchor`·AttachTo·부모 있는 Detach는 frame도 지운다. `GetComponentAnchor`는 계속 인스턴스 앵커 하나다 — 그래서 `MoveInstance`의 단일 앵커 `SetComponentAnchors`, 수집·되돌리기의 앵커 있음 판정, PF5d3 "편집기가 뗄 때 인스턴스 앵커를 둔다" 규칙이 그대로 맞다(뗄 때 frame은 `GetComponentAnchorFrame`으로 옮긴다).
- **frame 값**(개정 23): `ComponentAnchorFrame{matrix, components, identity}` — `MakeComponentAnchorFrame(chain)`(먼저 적용하는 것부터 — 가장 안쪽 경로 transform부터)이 행렬 곱 matrix와 성분별 합성 components(UE `FTransform::Multiply` — `Transform3d::MultiplyDiscardShear`)를 함께 만든다. 월드 행렬은 matrix, `WorldScale3D`·`WorldQuaternion`(UE 성분별 값 — 부모 사슬도 성분별이다)은 components를 쓴다. World는 항등이 아닌 frame만 별도 표(`componentAnchorFrames_`)에 둔다. 아래 `Span<const Mat4d>`는 `Span<const ComponentAnchorFrame>`이다. None 구간에 항등이 아닌 frame은 `InvalidArgument`(쓸 곳 없는 frame을 버리지 않는다)이고, 편집 열기(`PlacePrefabArchetype` — None)는 경로 transform이 있으면 계속 `Unsupported`(편집기 중첩 열기는 PF6e)다.
- **World 편입**: `ActorAdoptOptions::rootFrames`(`Span<const Mat4d>` — 비면 지금 그대로, 아니면 편입 Actor마다 하나 — 길이가 다르면 `InvalidArgument`)를 더한다. 앵커 모드는 최상위 root에 앵커 = `group.transform`, frame = 그 Actor의 frame이다(실패 없음). 구움 모드는 relative = `Transform::TryFromMatrix(M(relative) × frame × M(transform))`다(`TryMultiply`와 같은 분해 — shear면 지금처럼 `Unsupported`·`BakeNotRepresentable`).
- **spawn frame의 대상**: 편입 Actor마다 그 Actor 노드의 경로 합성(`Paths()[NodePaths()[k]].transforms` — 마지막 원소가 가장 안쪽: frame = M(t_k) × … × M(t_1))이고 추가 노드는 항등이다. World는 최상위 root(부착 부모가 묶음 밖)에만 쓴다 — override로 부착을 뗀 중첩 Actor도 자기 노드 경로 frame을 받는다. 경로 transform이 모두 항등이면 `rootFrames`를 비운다(지금 byte 그대로). `PrefabPathsHoldTransforms` 가드를 지운다. 추적 기록에는 frame을 두지 않는다(World가 지닌다). 저장 shear 검사(15.6절 P6-D5 저장 검사)는 추적하지 않는 spawn의 구움을 위해 남긴다.
- **옮기기**(`SetPrefabInstanceTransform`): 지금 그대로 단일 앵커 `SetComponentAnchors`다(frame은 World가 지닌다).
- 시험: `PrefabNesting_AnchorsComposeNestedTransform`(이동·회전·균일 scale을 가진 중첩 둘 — 추적 spawn의 root 월드 행렬 = 상대 × frame × 인스턴스, 옮기기 뒤도 같은 식, 비균일 scale 인스턴스 아래 회전 중첩 root도 추적 spawn 성공·행렬 일치, 추적 않는 spawn은 relative에 구움, 구움이 shear면 `Unsupported`·`PrefabTransformShear`), World `World_AdoptActorsRootFrames`(앵커 frame·구움·길이 위반·구움 shear), World `World_ComponentAnchorFrame`(frame 유지·지우기·AttachTo가 지움·NotFound). override로 뗀 중첩 Actor의 월드 행렬은 PF6d3 왕복 시험으로 옮긴다(개정 23 — 뗀 override는 수집이 만들어야 자연스럽다).
- **PF6d2 구현 반영**(개정 23): 공개 API는 `World/World.h`의 `ComponentAnchorFrame`·`MakeComponentAnchorFrame(Span<const Transform>)`(항등 단계는 건너뛰고, 유효하지 않은 단계는 `InvalidArgument`), `SetComponentAnchor(component, anchor, const ComponentAnchorFrame&)`(frame을 먼저 넣고 `SetComponentAnchors` 실패면 되돌림), `GetComponentAnchorFrame`, `ActorAdoptOptions::rootFrames`다. 앵커 지우기는 모두 한 내부 함수(`EraseComponentAnchor` — 앵커와 frame을 함께)를 거친다(Clear·AttachTo·Detach·GC·레벨 편입 되돌리기·편입 실패 되돌리기). 위 "`PrefabPathsHoldTransforms` 가드를 지운다"는 추적 spawn·추적 않는 spawn 몫이고, 편집 열기(`placed`)에 경로 transform이 있으면 `Unsupported`(로그에 PF6e)로 남는다. `PrefabResolve_NestedTransformsAndSpawnGuard`는 경로 transform 원형 spawn이 성공함을 본다. 실제 World 시험 이름은 `ComponentAnchor_FrameMatrixAndLifetime`이다(`World_ComponentAnchorFrame` 대신).
- **PF6d2 리뷰 반영**(개정 24): frame 판 `SetComponentAnchor`는 앵커 설정이 실패할 검사(무효 앵커·레코드·SceneComponent·Mobility — `CheckComponentAnchorTarget`, `SetComponentAnchors` 1단계와 공유)를 frame을 건드리기 전에 한다. 그래서 항등 frame으로 바꿀 때 먼저 지운 frame을 되살릴 일이 없다(frame이 있으면 앵커도 있어 앵커 설정은 덮어쓰기다). frame은 앵커 통지 전에 바뀌어 있어야 한다(통지가 월드 행렬을 읽는다). `ComponentAnchorFrame` 주석에 shear frame 아래 성분 값(`WorldScale3D`·`WorldQuaternion`)이 월드 행렬 분해가 아니라는 정책(부모 사슬과 같다)을 적었다. 시험 `ComponentAnchor_FrameRollbackAndSlotReuse`(무효 앵커 실패 뒤 있던 frame 그대로, 게임 World Static 거부 뒤 NotFound, 파괴·전체 수집 뒤 같은 slot을 다시 쓴 component에 frame 없음)와 `SpawnPrefabBatch_RootFramesPerInstanceAndRoot`(같은 프리팹 두 번 중첩 — 회전·비균일 scale 경로와 항등 경로 — 을 인스턴스 둘로 한 묶음 추적 spawn, root마다 월드 행렬 = 상대 × 자기 경로 frame × 인스턴스)를 더했다.

**PF6d3 — 수집 경로·배치**:

- **수집 root 판정**: 최상위 root 판정(13.7.1절)은 중첩 root를 포함한다(원형 attachParent가 null인 root component — 앵커 frame 아래의 `relativeTransform`은 override 단위). 주소 정렬은 13.3절 규칙 그대로((instancePath 사전 순, NodeGuid)). (주소 경로 채우기는 PF6d1로 옮겼다.)
- **명시 override 열쇠**(교차검증 필수 3): `PrefabExplicitOverrides`의 `Add/AddKeys/Units/Keys`는 NodeGuid 대신 `PrefabNodeAddress`(경로 + NodeGuid, 추가 노드는 빈 경로)를 받는다. 함께 바꾸는 곳: 수집이 찾는 자리, `RecordPrefabKeyChanges`, 되돌리기 성공 뒤 명시 항목 정리, 편집기 호출자. 같은 prefab을 두 번 중첩해도 한 사본의 명시 단위가 다른 사본에 걸리지 않는다.
- **진단의 노드**: 수집 진단(`issue.node`)은 NodeGuid와 함께 경로를 담는다(`PrefabCollectIssue::instancePath` — 같은 prefab 두 사본을 가른다).
- 시험: `PrefabNesting_InstanceOverrideOnNestedNodeRoundTrips`(**항등이 아닌** 중첩 transform 아래에서 중첩 노드 값을 고쳐 수집 → 경로 있는 주소 → 그 집합으로 spawn한 인스턴스가 같은 값, 중첩 root relativeTransform override 왕복이 안쪽 공간 값으로 남음, 수집한 부착 떼기 override로 spawn한 중첩 Actor의 월드 행렬 = 상대 × 자기 경로 frame × 인스턴스 — 개정 23에 PF6d2에서 옮김), `PrefabNesting_ExplicitOverrideOnOneCopy`(같은 잎 두 번 — 명시 단위가 한 사본에만), `PrefabSubsystem_NestedPrefabPlacementInTwoLevelInstances`(PF5e3과 같은 꼴 — 중첩 prefab 배치를 두 Level 인스턴스에서 펼쳐 Entity가 겹치지 않음).
- `PrefabSpawn_NestedInstanceOverrideRejected`는 PF6a에 이미 있다(15.12절).

**PF6d3 상세**(개정 25):

- **root 판정은 이미 맞다**: `FindTopRoots`는 원형의 살아 있는 Actor 노드를 모두 돈다(펼친 원형의 중첩 Actor 포함). 그래서 중첩 root(원형 attachParent null)도 최상위 root이고, 앵커가 있으면 `relativeTransform`(안쪽 공간 값 — 월드 = 상대 × frame × 앵커)을 비교한다. 바꾸지 않고 시험으로 지킨다. 원형에서 붙어 있던 중첩 root를 뗀 경우도 지금 규칙과 같다. 앵커가 없으면 진단하고, 편집기가 뗄 때 인스턴스 앵커와 **그 노드 경로 frame**(`SetComponentAnchor(root, anchor, frame)`)을 두면 부착과 relative를 기록한다. 다시 spawn하면 그 Actor가 최상위 root가 되어 자기 노드 경로 frame을 받으므로 월드 행렬이 같다.
- **명시 override 열쇠**: `PrefabNodeRef{Span<const Guid> instancePath; Guid node;}`(PrefabExplicitOverrides.h)를 받는다.
  - 만드는 법: `PrefabNodeAddress`에서는 암시 변환이다. `explicit PrefabNodeRef(const Guid&)`는 빈 경로(본문·추가 노드)이고, `(Span<const Guid>, const Guid&)`도 있다. 호출 동안만 배열을 본다.
  - 함께 바꾸는 함수: `Add/Remove/AddKey/AddKeys/RemoveKey/Forget/Units/Keys`와 `RecordPrefabKeyChanges`의 node 인자.
  - 내부 열쇠는 주소 Entity `DerivePrefabAddressEntity(instancePath, node)`다(빈 경로면 NodeGuid라 지금 열쇠와 같다). 명시 항목은 열거하지 않고 찾기만 하므로, 주소를 되살릴 필요가 없다. 추가 노드 NodeGuid와 중첩 주소 Entity가 겹치는 것은 spawn Entity 도메인과 같은 해시 가정이다.
  - 검사: node 0, 경로 길이 `MaxPrefabNestingDepth` 초과, 경로 원소 0은 바꾸는 연산(`Add/AddKey/AddKeys`)에서 `InvalidArgument`다. 찾기·지우기(`Remove/RemoveKey/Forget/Units/Keys`)에서는 없는 항목과 같다(`Remove`는 정규화 오류만 돌려준다).
  - 수집 `CollectNode(k)`와 되돌리기 6단계는 `PrefabNodeRef(Paths()[NodePaths()[k]].path, NodeInfo()[k].node)`로 찾는다.
- **진단 경로 번호**: `PrefabOverrideIssue`에 `uint32 path = 0`을 더한다. 진단 노드 주소를 품은 원형 경로 번호(`PrefabArchetype::Paths()` 번호 — 0은 빈 경로·추가 노드)다.
  - 수집 진단: 원형 노드면 `NodePaths()[k]`, 추가 노드는 0이다.
  - spawn 적용 진단: `OverrideApply`가 받은 `nodePaths`(spawn은 `archetype.NodePaths()`)로 실효 노드 번호에서 정한다. `MissingNode`와 추가 노드는 0이다.
  - 펼치기 해석 진단은 0이고 `PrefabArchetypeLayer.path`가 그 자리를 맡는다.
  - `LogPrefabOverrideIssues`는 바꾸지 않는다.
  - (위 "`PrefabCollectIssue::instancePath`"를 이것으로 바꾼다. 배열 대신 번호라 POD가 그대로이고, 펼친 원형의 경로 표가 주소를 준다.)
- 시험(PrefabEditor):
  - `PrefabNesting_InstanceOverrideOnNestedNodeRoundTrips`: 위 내용에 더해, 중첩 노드 진단의 `path`가 그 경로 번호인지 본다.
  - `PrefabNesting_ExplicitOverrideOnOneCopy`: 같은 잎을 두 번 중첩한다. 한 사본 주소의 명시 단위는 원형과 같은 값이어도 그 사본만 기록되고, 다른 사본은 항목이 없다. 되돌리면 그 사본의 명시 단위만 지운다.
  - `PrefabNesting_DetachedNestedRootKeepsWorldMatrix`: 원형에서 붙어 있던 중첩 root를 앵커와 경로 frame을 두고 떼어 수집하면 attachParent와 relative가 기록된다. 그 집합으로 spawn한 Actor의 월드 행렬 = 상대 × 자기 경로 frame × 인스턴스다. 앵커 없이 떼면 진단이고 `path`가 그 경로 번호다.
  - `PrefabExplicitOverrides_AddressValidation`: 경로 길이 초과·원소 0은 `InvalidArgument`, 빈 경로 판은 NodeGuid 열쇠와 같다.
  - `PrefabSubsystem_NestedPrefabPlacementInTwoLevelInstances`는 PF8(프리팹 쿠킹)로 옮긴다.
    - 까닭: 지금 subsystem 시험은 쿠킹 prefab 패키지를 손으로 쓴다(PF8 전까지 prefab 쿠킹은 Unsupported). 중첩 prefab은 편집기 저장과 손으로 쓴 쿠킹 패키지가 둘 더 필요해 PF8 쿠킹과 겹친다.
    - 지금 이미 지키는 것: 같은 prefab 두 사본의 Entity 파생(`PrefabNesting_SamePrefabTwiceHasDistinctAddresses`), 게임 공급 중첩 펼치기(`PrefabResolve_GameSourceExpandsNested`), 레벨 복제의 구성 걷기(`PrefabPlacementRemap_*`).
- **PF6d3 구현 반영**:
  - 진단 경로 번호(`PrefabOverrideIssue::path`)는 수집이 `AddBodyIssue`·EditScope 진단에서 `NodePaths()[k]`로 채운다.
  - spawn은 `OverrideApply::SetNodePaths(archetype.NodePaths())`로 채운다(`PushIssue`가 실효 노드 번호에서 정한다).
  - `PrefabNesting_ExplicitOverrideOnOneCopy`는 없는 필드 항목의 spawn 진단 `path`도 본다.
  - 테스트 호출의 노드 인자는 `PrefabNodeRef(guid)`로 감쌌다(빈 경로 — 뜻은 같다).
- **PF6d3 리뷰 반영**(개정 26):
  - 고아 진단의 경로 번호: 원형에 없는 주소(`MissingNode`)는 0이 아니라 `PrefabIssueNoPath`(u32 최대 — `PrefabOverrideIssue.h`)다. 0(빈 경로·추가 노드)과 갈리고, 그 주소의 `instancePath`는 `entry`로 집합에서 찾는다. 번호 표가 없는 펼치기 적용은 그대로 0이다.
  - 경로 frame 공용 함수 `MakePrefabPathAnchorFrame(archetype, path)`(`Prefab/PrefabSpawn.h`)를 둔다. 추적 spawn의 root frame과 편집기의 root 떼기가 같은 함수를 쓴다. 편집기 떼기 절차: 원형에서 붙어 있던 root는 앵커가 없어 `GetComponentAnchorFrame`으로 읽을 frame이 없으므로, frame = 그 노드 경로 frame, relative = 월드 행렬 × (frame × 인스턴스 앵커)의 역으로 두고 `SetComponentAnchor(root, 인스턴스 앵커, frame)`을 부른다.
  - 수집은 앵커 있는 원형 root(최상위 root와 앵커 두고 뗀 root)의 frame이 그 노드 경로 frame과 다르면(비트 비교 — 같은 함수·같은 입력) 값은 기록하되 Warning 한 줄(개수·첫 노드)을 남긴다(조용히 넘기지 않는다 — 다시 spawn하면 다른 자리에 놓인다). 추가 root component의 frame은 보지 않는다(추가 노드는 빈 경로라 항등 — 편집기가 frame을 둘 까닭이 없다).
  - 수집 EditScope 진단의 주소가 원형 노드가 아니면 Fatal(계약 위반 — 값·key 항목은 원형 노드 주소다).
  - 시험: `PrefabNesting_ExplicitOverrideOnOneCopy`에 [N1] 고아 주소 진단 `path == PrefabIssueNoPath`, `PrefabNesting_DetachedNestedRootKeepsWorldMatrix`에 공용 함수 frame(손 사슬과 같음·빈 경로 항등·없는 행 InvalidArgument)과 틀린 frame의 Warning, 새 `PrefabNesting_LevelInstanceDomainsKeepCopiesApart`(쿠킹 없이 같은 빈 Level을 레벨 인스턴스 둘로 편입하고 중첩 둘 펼친 원형을 L1에 둘·L2에 하나 추적 spawn — World 안 Entity = `DeriveGuid(LevelInstanceEntityDomain, L, DerivePrefabEntityId(I, 주소 Entity))`로 찾아지고 여섯이 모두 다름, 추적 열쇠도 갈림 — PF8 subsystem 시험 전 도메인 합성 축).

### 15.28 개정 기록

- 개정 30(2026-12-11): PF6e1a 리뷰 반영(15.29.8절).
- 개정 31(2026-12-11): PF6e1b 구현(15.29.9절).
- 개정 32(2026-12-11): PF6e2 상세(15.29.10절).
- 개정 33(2026-12-11): PF6e1b 리뷰 반영(15.29.11절).
- 개정 34(2026-12-11): PF6e2a 구현(15.29.12절).
- 개정 35(2026-12-11): PF6e2a 리뷰 반영·PF6e2b 구현(15.29.13절).
- 개정 36(2026-12-11): PF6e2b 리뷰 반영(15.29.14절).
- 개정 37(2026-12-11): PF6e3 상세(15.29.15절).
- 개정 38(2026-12-11): PF6e3 상세 교차검증 반영(15.29.16절).
- 개정 39(2026-12-11): PF6e3a 구현(15.29.17절).
- 개정 40(2026-12-11): PF6e3b 상세(15.29.18절 — [14-Pf6e3AddedNested](14-Pf6e3AddedNested.ko.md)).
- 개정 41(2026-12-11): PF6e3a 리뷰 반영(15.29.19절).
- 개정 42(2026-12-11): PF6e3b 상세 교차검증 반영(15.29.20절).
- 개정 43(2026-12-11): PF6e3b 구현(15.29.21절).
- 개정 44(2026-12-11): PF6e3b 리뷰 반영(15.29.22절).
- 개정 29(2026-12-11): PF6e1a 구현(15.29.7절 — PF6e1을 1a·1b로 나눔, 뿌리 머리 값 걷기, 모양 규칙 view).
- 개정 28(2026-12-11): PF6e 상세 교차검증 반영(15.29.6절).
- 개정 27(2026-12-11): PF6e 상세(15.29절 — [13-Pf6eEditor](13-Pf6eEditor.ko.md), 15.8절과 달라진 점 셋).
- 개정 26(2026-12-11): PF6d3 리뷰 반영(15.27절 — 고아 진단 `PrefabIssueNoPath`, 경로 frame 공용 함수·편집기 떼기 절차, 수집 frame 불일치 Warning, EditScope 주소 계약, 레벨 인스턴스 도메인 시험).

- 개정 25(2026-12-11): PF6d3 상세·구현(15.27절 — root 판정 확인, `PrefabNodeRef` 명시 열쇠·주소 Entity 내부 열쇠, `PrefabOverrideIssue::path` 경로 번호(수집·spawn), 시험 넷, subsystem 중첩 배치 시험은 PF8로).
- 개정 24(2026-12-11): PF6d2 리뷰 반영(15.27절 — frame 판 앵커 설정의 검사 먼저, shear 아래 성분 값 정책 주석, 시험 둘).
- 개정 23(2026-12-10): PF6d2 구현 반영(15.27절 — `ComponentAnchorFrame` 값(행렬과 성분별 합성), 앵커 지우기 한 곳, 편집 열기 경로 transform 거부 유지, 실제 시험 이름, 뗀 중첩 Actor 시험을 PF6d3으로).
- 개정 22(2026-12-10): PF6d1 리뷰 반영(15.27절 — 복제 걷기 일 수 상한·Warning 한 번, 가지 조회 오류 건너뜀, 시험 둘, 남은 범위).

- 개정 21(2026-12-10): PF6d 상세 교차검증 반영(15.27절 — World 앵커 frame(행렬)으로 바꿔 추적 spawn의 shear 실패를 없앰, `removedActors_`·수집 주소 경로를 PF6d1로, 복제 걷기의 집합 접두·한도, 명시 override 주소 열쇠, 진단 경로, 시험 보강).

- 개정 20(2026-12-10): PF6c3 리뷰 반영(15.26절 — 기억한 실패의 로그·진단 asset 규칙, 시험 문구, 게임 공급 펼치기 시험).

- 개정 19(2026-12-10): PF6d 상세(15.27절 — PF6d1–3 나누기, 구성 걷기 복제 대응, World root frame).

- 개정 18(2026-12-10): PF6c3 상세(15.26절), PF6c2b2 재확인 뒤 남긴 범위(15.25절).

- 개정 17(2026-12-10): PF6c2b2 리뷰 반영(15.25절).

- 개정 16(2026-12-10): PF6c2b2 상세(15.24절).

- 개정 15(2026-12-10): PF6c2b1 리뷰 반영(15.23절).

- 개정 14(2026-12-10): PF6c2b1 상세(15.22절).

- 개정 13(2026-12-10): PF6c2a 리뷰 반영(15.21절).

- 개정 12(2026-12-10): PF6c2a 구현 반영 — spawn의 주소 Entity·시험 목록(15.20절).

- 개정 11(2026-12-10): PF6c2 상세(15.20절).

- 개정 10(2026-12-10): PF6c1 리뷰 반영(15.19절).

- 개정 9(2026-12-10): PF6c1 구현 반영(15.18절).

- 개정 8(2026-12-10): PF6c 상세 교차검증 반영(15.17절).

- 개정 7(2026-12-10): PF6c 상세(15.16절).

- 개정 6(2026-12-10): PF6b 구현 리뷰 반영(15.15절).

- 개정 5(2026-12-10): PF6b 구현·리뷰 반영(15.14절).

- 개정 4(2026-12-10): PF6b 상세(15.13절).

- 개정 3(2026-12-10): PF6a 구현 반영(15.12절).

- 개정 2(2026-12-10): 설계 교차검증 반영(15.11절).

- 개정 1(2026-12-10): 첫 작성 — 결정 P6-D1–D10, 형식·펼친 원형·키·걷기·펼치기·spawn·편집기, PF6a–PF6e 나누기와 시험.
