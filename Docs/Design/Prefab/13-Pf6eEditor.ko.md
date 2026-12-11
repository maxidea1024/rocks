# prefab 설계 — PF6e 편집기 저장·열기 구현 명세

[목차](README.ko.md)

15장(PF6 — [12-Pf6NestingVariant](12-Pf6NestingVariant.ko.md))의 계속이다. 15.8절(편집기 개요)을 구현 단위로 내리고, 다르면 이 절이 정본이다. 근거 코드는 2026-12-11 `feature/engine-runtime`(a2c8e3d55)이다. 개정 기록은 15.28절에 이어 쓴다.

### 15.29 PF6e 상세(개정 27, 교차검증 반영 개정 28, PF6e1a 구현 개정 29·리뷰 반영 개정 30, PF6e1b 구현 개정 31, PF6e2 상세 개정 32, PF6e1b 리뷰 반영 개정 33, PF6e2a 구현 개정 34, PF6e2a 리뷰 반영·PF6e2b 구현 개정 35, PF6e2b 리뷰 반영 개정 36, PF6e3 상세 개정 37·교차검증 반영 개정 38, PF6e3a 구현 개정 39)

#### 15.29.1 15.8절과 달라진 점

- **저장 입력은 추적 인스턴스 id다**: 15.8절의 `nested(Span<const PrefabPlacement>)` 대신 편집 World의 추적 인스턴스 id를 받아 저장이 안에서 `CapturePrefabPlacement`한다. 본문 → 중첩 참조 행을 만들려면 저장이 그 인스턴스의 handle → 수집 주소 번호 대응을 알아야 하기 때문이다(수집이 내는 대응 — 15.29.3 4).
- **variant 편집 인스턴스는 평범한 추적 spawn이다**: instanceGuid V = `DeriveGuid("Rocks.Prefab.VariantEdit.v1", AssetId)`. 수집·되돌리기·instanceGuid 다시 매기기는 그대로다. 개정 27의 "원형 Entity frame" 모드는 뺐다(개정 28 — 추가 중첩을 층 인스턴스로 두면 층 Entity가 `Derive(V, Derive(G, X))`라 V 되돌림 표가 그대로 원형 frame으로 되돌린다. 원형 frame 모드는 되돌리기·remap·spawn 다시 매기기 단계(지운 노드 Entity 비우기·진단)까지 바꿔야 해 얻는 것이 없다).
- **추가 중첩 인스턴스는 층 인스턴스다(PF6e3)**: 추가 중첩 G를 따로 추적 spawn하고 수집 뒤 집합을 합치면 G 집합의 주소 번호를 바깥 집합 표로 옮겨야 하고, payload 안 참조(주소 번호 U32)까지 다시 써야 한다. 그래서 편집기는 G를 바깥 인스턴스의 **층**으로 함께 spawn하고(펼치기의 층 plan — 15.6절 `BuildOverridePlan(layers)`를 spawn이 쓴다) 수집도 층째 주소 표 하나로 번호를 매긴다. 다시 번호 매기기가 없다. PF6e3에서 세부를 쓴다.

#### 15.29.2 나누기

| 단계 | 내용 | 시험 |
|---|---|---|
| PF6e1 | 저장: 입력 `PrefabSaveInput`, 중첩 인스턴스 수집(주소 번호 대응 출력), 본문 → 중첩 참조 행, 모양·순환·깊이·노드 수 검사(머리 걷기), shear 검사, 의존(Hard), `contentRevision` v2(정규화·복제 hook 포함), 칸 쓰기 | 15.29.3 끝 목록 |
| PF6e2 | 열기: `OpenPrefabAssetForEditing`(중첩 추적 spawn 뒤 본문 원형 배치 + 행 채우기), variant 열기·저장 | 15.29.4 끝 목록 |
| PF6e3 | 추가 중첩: 층 원형 추적 spawn(편집기 추적 spawn만 P6-D8 해제), 층 수집, 세션 — 개정 37 15.29.15가 정본 | 15.29.15 목록 |

#### 15.29.3 PF6e1 저장

**입력**(`PrefabEditor/PrefabEditing.h` — `SavePrefab`의 roots·guids 인자를 바꾼다, 하위호환 없음):

```cpp
struct PrefabSaveInput {
    // 본문 Actor(같은 Level). 중첩만 있는 prefab이면 빈다.
    Span<const ObjectHandle> roots;
    // 본문 추가 노드의 NodeGuid 콜백이다(EncodePrefabBody).
    PrefabNodeGuids guids;
    // 편집 World의 PrefabWorld다(nested·variant가 있으면 필수).
    PrefabWorld* prefabs = nullptr;
    // 본문에 둘 중첩 인스턴스다(추적 인스턴스 — 저장 순서는 instanceGuid 순).
    Span<const PrefabInstanceId> nested;
    // 유효하면 variant 저장이다(roots·nested는 빈다 — PF6e2).
    PrefabInstanceId variant;
    // 인스턴스마다 수집 입력을 채운다(addedRoots·guids·명시 override — PrefabPlacementInputs).
    PrefabPlacementInputs inputs;
};
```

`PrefabEditSession`은 `SaveInput(PrefabWorld&) → PrefabSaveInput`(연 Actor·자기 guids·중첩·variant)을 준다.

**순서**(지금 순서에 끼운다 — 칸 쓰기 전 실패는 패키지 객체를 바꾸지 않는다):

1. 색인·hook → 패키지 열기 → 대표 타입 → 읽기 전용 → 안전 지점 → 입력 모양(variant·빈 입력) → roots Level 소속 → 중첩 입력(아래 나머지 모양).
   - 입력 모양(`InvalidArgument`·`PrefabUnsaveableNode`, Error 로그): variant가 유효하면 roots·nested가 빔, 아니면 roots나 nested가 하나 이상, nested·variant가 있으면 prefabs 있음, nested id 중복 없음, 각 id가 살아 있는 추적 인스턴스(낡은 id `StaleHandle`), 부착 부모 없음(`CapturePrefabPlacement`와 같은 규칙), 중첩 인스턴스의 Level이 roots의 Level과 같음(roots가 비면 중첩끼리 같음), variant 인스턴스의 instanceGuid가 VariantEdit 열쇠.
   - Name pool: 편집 World Registry와 패키지 집합 Registry의 `Names()`가 같아야 한다(수집한 override 집합의 Name 토큰을 패키지 객체에 그대로 쓴다 — 다르면 `InvalidArgument`와 Error 로그).
2. **중첩 수집**: 중첩 인스턴스마다 `inputs.fill`로 입력을 채워 `CapturePrefabPlacement` → `PrefabPlacement`(instanceGuid = 중첩 NodeGuid, prefab, baseRevision = 추적 항목 `resolvedRevision`, transform, overrides). instanceGuid 순으로 정렬한다.
   - 수집은 선택 출력 **주소 번호 대응**(`PrefabCollectInput::numbers` — `HashMap<ObjectHandle, uint32>*`, 성공하면 살아 있는 원형 노드·추가 노드 handle → 수집 집합 주소 번호, 수집기 `numbers_` 그대로)을 낸다. `PrefabPlacementCaptureInput`도 같은 칸을 넘긴다. 추적 항목 순번(`added[i]`)은 수집 번호와 다르므로(죽은 추가 노드 건너뜀·추가 Actor 아래 새 Component·세션 addedRoots) 쓰지 않는다.
   - 중첩 객체가 본문 객체(또는 다른 중첩 인스턴스)를 강한·weak로 가리키면 수집이 지금처럼 거부한다(P6-D9 — `InvalidArgument`·`PrefabExternalReference`). 저장은 그 오류·진단을 그대로 돌려주고 패키지는 그대로다. `SoftEntityId`는 된다.
   - 수집 진단은 `PrefabSaveResult::issues`(수)와 Warning 로그다(수집이 issues를 받지 않으면 지금처럼 로그).
3. **shear 검사**: 중첩 인스턴스의 앵커 있는 root마다(원형 최상위 root·앵커 두고 뗀 root·중첩 집합의 추가 루트) `M(rel) × frame × M(중첩 transform)`이 Transform으로 표현되는지 **World 편입 구움과 같은 함수**(편입 구움의 행렬 → Transform 판정을 공용으로 뽑는다)로 본다. 편집 World에서 본문은 원점이므로 이 곱은 펼친 원형의 그 root를 인스턴스 Transform 항등으로 구울 때의 곱(`M(rel) × 경로 행 frame`)과 같다. 아니면 `Unsupported`·`PrefabTransformShear`와 Error 로그(`... nested prefab {Nested} root is sheared by its placement; a baked spawn could not place it`). 인스턴스 Transform(spawn 인자)까지 곱한 shear는 spawn 몫이다.
4. **본문 인코딩**(roots가 있을 때): `EncodePrefabBody`에 **중첩 대상 표**를 넘긴다(`Prefab/PrefabBody.h`):

   ```cpp
   // 본문 밖이지만 저장할 수 있는 대상(중첩 인스턴스 객체)이다 — 인코딩이 그 자리를 null로 쓰고
   // crossReferences 행을 만든다(Docs/Design/Prefab 15.29.3절).
   class PrefabNestedTargets {
   public:
       explicit PrefabNestedTargets(Allocator& allocator) noexcept;
       // object의 펼친 원형 기준 주소(path 비지 않음 — 첫 원소 = 중첩 NodeGuid)를 둔다.
       Result<void> AddObject(ObjectHandle object, Span<const Guid> path, const Guid& node) noexcept;
       // 본문 SoftEntityId가 가리켜도 되는 중첩 Actor Entity(주소 Entity)를 둔다.
       Result<void> AddEntity(const Guid& entity) noexcept;
   };
   ```

   - 표는 2의 대응으로 만든다: handle h → 번호 a → 수집 집합 `addresses[a - 1]`(원형 노드 주소는 경로를 지니고 추가 노드 주소는 빈 경로) → 표 주소 `[N] + instancePath`·`node`. h가 Actor면 그 `entityGuid` 필드 값(레벨 지역 값)을 Entity 집합에 넣는다. 그 값은 `Derive(N, DerivePrefabAddressEntity(instancePath, node))`와 같아야 한다(다르면 계약 위반 Fatal — spawn 다시 매기기 규칙).
   - 인코딩 hook(`PrefabEncodeHooks`): 표에 있는 대상이 Required 자리(`info.required` — 강한 참조만)면 `Reject`하고 까닭 "required"와 위치를 남긴다(그대로 지금 거부 갈래가 `PrefabExternalReference`를 낸다 — `Null`이면 graph가 Required null로 먼저 실패한다). 나머지 표 대상은 `Null`로 받고 위치(노드 번호·경로 사본·weak·유효 플래그·대상)를 모은다(`Null`은 같은 대상도 출현마다 다시 묻는다 — 행이 빠지지 않는다). 표에 없는 대상은 지금처럼 `Reject`다. hook 안에서는 Registry를 만지지 않는다(표 조회만 — `FieldCodecHooks` 계약).
   - 경로 옮기기: hook 경로 단계의 selector가 None·Index가 아니면(Map 키·Set 원소) 행 단계(`LevelExpandedReferenceStep` — selector 없음)로 담을 수 없어 까닭 "slot"으로 거부한다.
   - 인코딩 뒤 모은 위치마다 판정한다. 하나라도 걸리면 `InvalidArgument`·`PrefabExternalReference`와 Error 로그(노드 번호·맨 위 필드·까닭)다.
     - 맨 위 필드가 `attachParent`: World 부착 구조라 행으로 되살리지 않는다(레벨 행 14.8절과 같다). 까닭 "attachment".
     - 자리 모양: 경로를 풀어(`ResolvePathFields` — 게시된 노드) 펼치기와 같은 분류(`ExpandClassifyRow` — Private 공용 헤더로 옮긴다)가 강한 단일·`ObjectRefArray` 원소·weak가 아니거나 사슬에 Transient가 있으면 거부다. 까닭 "slot".
     - 되읽기: `PathRead`가 그 자리에서 같은 대상을 돌려주고 weak 자리는 `PathCheckRestoreWeakReference`도 지나야 한다(14.8절 `ReadsBackWeak`와 같다). 까닭 "slot".
     - 대상 경로 길이(`[N] + instancePath`)가 `MaxPrefabNestingDepth`를 넘으면 `CapacityExceeded`·`PrefabDepthExceeded`(뒤 걷기가 낼 코드와 같게 — 모양 검사의 행 경로 길이 거부보다 먼저 본다).
   - 행은 `{referrer = 노드 번호, path = 단계(field·index·indexed), target = 표의 주소}`이고 (referrer, path) 순(15.12절 단계 비교)으로 정렬한다. 행 수가 `MaxPrefabCrossReferences`를 넘으면 `CapacityExceeded`·`PrefabCrossReferenceLimit`이다. 결과는 `PrefabBodyEncodeResult::crossReferences`다.
   - 본문 `SoftEntityId` 허용 집합은 본문 Actor Entity ∪ 표의 Entity 집합이다(지운 중첩 노드·표 밖 Entity는 지금처럼 거부).
   - roots가 비면 인코딩하지 않는다(본문 빈 참조·노드 정보 빔·`objectCount` 0).
5. 노드 정보 자기 검사(지금 그대로 — 본문이 있을 때).
6. **모양 규칙**: 새 칸(base·overrides·nested·crossReferences)과 본문 칸을 담은 임시 `PrefabAsset` 값을 `ValidatePrefabComposition(Caller)`로 본다(중첩 NodeGuid와 본문 NodeGuid 겹침 `PrefabDuplicateNodeGuid` 포함).
7. **순환·깊이·노드 수**: **머리 걷기** `CheckPrefabResolveChain(sources, allocator, types, configuration, root, failure)`(`Prefab/PrefabResolve.h` — `CollectPrefabResolveInput` 1단계만: 머리 복사·순환·깊이·노드 추정·키 계산, 입력 복사(2단계 — 패키지 bulk 읽기) 없음, 캐시 없음 — 키 메모를 남기지 않는다). sources는 편집기 공급(`MakeEditorPrefabResolveSources`)을 감싸 자기 AssetId의 `with`만 6의 임시 값(contentRevision 자리 0 — 머리 복사와 키 계산이 같은 값을 본다)을 visit하게 한다. 1단계는 Package를 읽지 않으므로 새 본문 bulk가 아직 없어도 된다(bulk는 10에서 만든다 — 앞당기면 "칸 쓰기 전 실패는 패키지를 바꾸지 않는다"와 부딪친다). `PrefabCycle`(CorruptData)은 저장에서 `InvalidArgument`·`PrefabCycle`로 바꾼다(패키지 그대로). 깊이·노드 수·없는 기준/중첩은 걷기의 코드 그대로다.
8. **의존**: 본문 Soft 쓰임에 `base`·`nested[].prefab`·`overrides`와 `nested[i].overrides`의 NestedInstance `prefab`을 plain 쓰임으로 더해 `ClassifyWorldBodyDependencies`로 분류한다(Hard — 프리팹은 Soft 대표 타입이 없다). override payload 안 Soft 값은 지금 한계 그대로다(14.7절 — PF7·PF8).
9. **`contentRevision` v2**: `ComputePrefabContentRevision(names, body, nodeInfo, composition)`. 본문 자기 참조가 있으면 `ComputePrefabNormalizedRevision`이 구성 view와 Name pool을 받아 같은 v2로 센다(15.12절의 세 자리 중 둘 — 복제 hook은 아래). 구성의 자기 참조는 7이 순환으로 막았다.
10. 본문 bulk(있을 때) → 칸 쓰기(`WritePrefabSaveFields`가 구성 칸 넷도 사본을 먼저 만들고 넣는다 — 할당 실패면 아무것도 바꾸지 않는다) → 저장.

- `PrefabSaveResult`에 `nested`·`crossReferences`(수)와 `issues`(수집 진단 수)를 더한다.
- **복제 hook**(`PrefabAssetHooks.cpp`): 구성 칸을 그대로 옮기고(본문 노드 NodeGuid 새로 매기기는 PF7 — 15.16절), 원본 revision 대조와 사본 revision을 v2(구성 view)로 센다. crossReferences의 referrer·대상 주소는 본문 노드 번호·중첩 NodeGuid라 그대로 맞다.
- **편집 열기 가드**: `PlacePrefabArchetype`은 펼친(경로 행이 둘 이상인) 원형을 받지 않는다(`Unsupported` — 로그 문구 "open composed prefabs with OpenPrefabAssetForEditing"). 지금의 "항등이 아닌 중첩 transform만 거부"를 넓힌다 — 항등 중첩도 펼친 원형을 본문처럼 놓으면 저장이 중첩을 본문으로 굳힌다.

**시험**(PrefabEditor — 중첩 인스턴스는 편집 World에 `SpawnPrefabArchetype`(추적, instanceGuid = 중첩 NodeGuid)으로 둔다. 실패 시험은 모두 패키지 객체 칸·contentRevision이 그대로인지 본다):

- `PrefabChain_CycleRejectedOnSaveLoadCook` 저장 몫: 간접 순환(A ⊃ B, B를 A 중첩으로)·자기 자신 중첩·variant 기준이 자기를 품음 — `InvalidArgument`·`PrefabCycle`. 행 없는 깊이 초과는 `PrefabDepthExceeded`.
- `PrefabEditing_SaveDependenciesIncludeChain`: variant의 base, 중첩 prefab, 중첩 override의 NestedInstance prefab이 `assetReferences`(Hard)에 있음.
- `PrefabEditing_SaveRejectsRequiredNestedReference`: 본문 Required 강한 참조가 중첩 Actor → `PrefabExternalReference`.
- `PrefabEditing_SaveRejectsShearedNestedRoot`: 회전 + 비균일 scale 중첩 transform 아래 회전한 root, 같은 중첩 아래 회전한 추가 루트 → `PrefabTransformShear`. 균일 scale은 성공.
- `PrefabEditing_SaveNestedReferenceRows`: 강한 단일·`ObjectRefArray` 원소·weak 단일·struct 멤버·struct 배열 원소 안 자리가 중첩 Actor·Component·중첩 추가 노드를 가리킴 → 행 정렬·대상 주소(같은 prefab 두 번 중첩 — 경로로 갈림, 깊이 2 대상 `[N, M]`), 본문 그 자리 null, 본문 `SoftEntityId`가 중첩 Actor·중첩 추가 Actor(`Derive(N, G)`)를 가리켜도 저장, 저장 뒤 `GetPrefabArchetype`이 펼친 원형에서 그 자리가 같은 객체(PF6c 행 채우기와 왕복). 앞쪽 추가 노드를 지운 뒤 뒤쪽 추가 노드를 가리키는 행, 세션에서 새로 더한 중첩 안 Actor를 가리키는 행도 맞는 NodeGuid다.
- `PrefabEditing_SaveRejectsUnstorableNestedReference`: `attachParent`, Map 값·Set 원소 자리, 중첩 인스턴스 밖 객체(표에 없음), 지운 중첩 노드를 가리키는 본문 `SoftEntityId`는 거부.
- `PrefabEditing_SaveRejectsNestedToBodyReference`: 중첩 객체가 본문 Actor를 강한 참조로 가리킴 → 수집 거부 그대로(`PrefabExternalReference`).
- `PrefabEditing_SaveInputShape`: 낡은 id·nested 중복·다른 Level·variant와 roots 함께·Name pool 다름 → 각 오류.
- `PrefabEditing_SaveNestedOnlyPrefab`: roots 없이 중첩 둘 → 본문 빈 참조·`objectCount` 0, 펼친 원형 노드 = 중첩 둘의 노드.
- `PrefabAssetHooks_DuplicateComposedPrefab`: 중첩·행·본문 자기 참조가 있는 prefab 저장 → 정규화 v2 revision이 저장·재계산과 같음 → 복제 → 사본 칸 같음·사본 revision v2가 재계산과 같음.

#### 15.29.4 PF6e2 열기

**`OpenPrefabAssetForEditing`**(`PrefabEditor/PrefabEditSession.h`):

```cpp
struct PrefabEditOpenInput {
    EditorPackageSet* set = nullptr;
    // 편집 World의 배치 서비스다(중첩·variant 원형 공급과 추적 spawn).
    PrefabLevelPlacements* placements = nullptr;
    AssetId asset{};
    ObjectHandle level;
    // spawn·행 진단을 받는다(null이면 Warning 로그).
    Array<PrefabOverrideIssue>* issues = nullptr;
};
```

1. out을 비우고 패키지의 `PrefabAsset`을 빌려 `ValidatePrefabComposition(Loaded)` 뒤 본문 입력(`CopyPrefabArchetypeInput`)과 구성 칸 사본을 만든다.
2. `nested[i].overrides`나 `overrides`에 NestedInstance 추가 노드가 있으면 PF6e3 전까지 `Unsupported`와 Error 로그(`... added nested prefab instances open with PF6e3`). PF6e1 저장은 그런 집합을 만들지 않는다(수집이 다른 인스턴스 노드를 추가 노드로 받지 않는다).
3. **variant**(base 있음): 기준의 펼친 원형을 `placements.Archetypes()`로 얻어 `SpawnPrefabArchetype`(추적, instanceGuid = VariantEdit 열쇠, overrides = 이 prefab의 `overrides`, 원점·부착 없음). 세션에 variant 인스턴스와 base를 기억한다.
4. **본문·중첩**:
   - 중첩마다 `SpawnPrefabPlacement(placements, level, nested[i], issues)`(instanceGuid = 중첩 NodeGuid → Actor Entity = 주소 Entity, 앵커 = 중첩 transform). 세션 중첩 목록에 넣는다.
   - 본문이 있으면: 본문 입력의 구성 칸을 비우고 본문 키를 센 뒤(`ComputePrefabResolvedRevision`) `ResolvePrefabArchetype`(Editor — 캐시에 넣지 않는다)으로 본문 원형을 얻어 `PlacePrefabArchetype(…, references)`로 놓는다. `references = {rows = crossReferences, resolve}` — resolve는 대상 주소 첫 원소로 중첩 추적 항목을 찾고(`FindInstanceByGuid(PrefabInstanceKey(level 인스턴스 Guid, N))`), 나머지 경로가 비고 NodeGuid가 그 항목 추가 노드(`overrides.addresses[archetypeNodes + i].node` ↔ `added[i]` — spawn 결과는 집합 순서다)면 그 handle, 아니면 그 원형 `FindNode(나머지, node)`의 `nodes[k]`(null = 지운 노드)다.
   - `PlacePrefabArchetype`의 행 채우기: 펼치기 행 쓰기(`rowSlots_`·`rowTargets_`·`WriteRowElements`·분류·진단 — 대상이 같은 트랜잭션 staged 노드라는 가정이 없다)를 `Private` 공용 부품으로 뽑아 펼치기와 열기가 함께 쓴다(구성 인자를 넘긴다 — Cooked EditorOnly 건너뛰기 규칙 그대로). 강한 자리는 placed spawn의 Stage 뒤·Commit 전(override `ApplyStaged` 자리)에 staged 쓰기로 쓴다 — `SetReference`·컨테이너 쓰기는 null·살아 있는 객체·이 트랜잭션 Reserved를 받으므로(ConstructionContext) 이미 게시된 중첩 객체(중첩 spawn 직후라 Alive)를 가리킬 수 있다. weak는 편입 뒤 `PathRestoreWeakReference`. 대상 없음은 null과 `PrefabReferenceToRemovedNode`, 없는 필드·모양 다름은 펼치기와 같은 진단(종류 `CrossReference`), 원소 index 범위 밖은 `CorruptData`(펼치기와 같다)다.
   - 본문 놓기가 실패하면 이미 spawn한 중첩 인스턴스의 Actor를 파괴 요청하고 out을 비운다. 파괴 대기 Actor와 추적 항목은 안전 지점까지 남으므로 **같은 World에서 다시 열기는 Settle 뒤**다(그 전에는 `AlreadyExists` — 계약으로 적는다).
5. 세션: 본문 Actor·노드 대응표(지금 규칙), 중첩 id, variant id·base, AssetId.

- 기존 `OpenPrefabForEditing(prefabs, archetype, …)`은 구성 없는 원형만 받는 놓기 부품으로 남긴다(구성 원형은 위 가드가 거부).
- **variant 저장**: `PrefabSaveInput::variant`이면 그 인스턴스를 `CapturePrefabPlacement` → `overrides`, `base` = 항목 asset이다. 본문·nested·crossReferences는 빈다. 나머지 순서(모양·걷기·의존·revision)는 15.29.3 그대로다.

**시험**:

- `PrefabEditing_NestedRoundTrip`: 본문 + 같은 prefab 중첩 둘(하나는 항등이 아닌 transform) + 행(강한·weak) + 본문 `SoftEntityId` → 저장 → 새 편집 World에 열기 → 본문 Actor·중첩 인스턴스 월드 행렬·행 자리 대상·`SoftEntityId` 대상이 같음 → 그대로 다시 저장하면 같은 칸·같은 contentRevision.
- `PrefabEditing_NestedOnlyRoundTrip`: 중첩만 있는 prefab 열기·저장 왕복.
- `PrefabEditing_OpenRowTargetRemoved`: 중첩 prefab에서 행 대상 노드를 지워 다시 저장한 뒤 바깥 열기 → 그 자리 null·`CrossReference` `PrefabReferenceToRemovedNode` 진단, 다시 저장하면 행이 빠짐.
- `PrefabEditing_OpenFailureCleansUp`: 본문 놓기 실패(같은 Entity 미리 둠) → out 빔·중첩 Actor 파괴 대기, Settle 전 다시 열기 `AlreadyExists`, 막던 것을 치우고 Settle 뒤 다시 열기 성공.
- `PrefabEditing_VariantRoundTrip`: 기준 저장 → variant(기준 + 값 하나) 저장 → 열기 → 값 하나 더 고치고 저장 → `overrides`만 바뀜(base·본문 빈 채), 다시 열면 두 값. 기준이 중첩을 품으면 기준 중첩 경로 노드 값을 고친 왕복(경로 주소), variant 추가 Actor와 그것을 가리키는 `SoftEntityId` 왕복, 지운 기준 노드를 가리키던 `SoftEntityId`가 비워지고 진단.
- `PrefabEditing_OpenRejectsUnsupportedComposition`: NestedInstance 추가 노드가 있는 prefab 열기 `Unsupported`(PF6e3 전), `PlacePrefabArchetype`에 펼친 원형 `Unsupported`.

#### 15.29.5 PF6e3 추가 중첩(개요 — 착수 때 세부)

개정 37: 아래 개요의 "spawn이 층으로 함께 Stage"는 "편집기가 만든 층 원형을 평범한 추적 spawn"으로 바뀌었다(15.29.15절이 정본).

- 편집기 추적 spawn은 NestedInstance 추가 노드를 받는다(P6-D8은 게임 spawn·레벨 배치 몫으로 남는다): spawn이 추가 중첩 G마다 그 펼친 원형을 원형 공급으로 얻어 층(접두 `[G]`)으로 함께 Stage하고 펼치기와 같은 층 plan으로 적용한다. 층 Entity는 적용이 `Derive(G, ·)`로 만들고 spawn이 instanceGuid로 한 번 더 유도한다(`Derive(I, Derive(G, X))` — 수집 되돌림 표가 그대로 원형 frame으로 되돌린다). 추적 항목은 층 표(원형·접두·노드 범위)를 지닌다.
- 수집은 층째 주소 표 하나(주 원형 노드 → 층마다 `[G]` 접두 노드)로 번호를 매겨 payload 참조가 바로 그 표 번호다. 층 노드는 그 층 원형 값과 비교한다. 층 안 추가 노드·층 안 추가 중첩은 형식이 담지 못하므로(추가 노드 주소는 그 집합 층 — 15.3절) 수집 거부다.
- 착수 때 추적 항목 소비자 전부(노드 조회 `FindPrefabNode`·되돌리기·명시 override·레벨 복제 remap·`DuplicatePrefabPlacement`·수집)의 층 표 대응 목록을 먼저 쓴다.
- 세션은 variant·중첩 인스턴스 아래 추가 중첩 G를 더하고 빼는 편집(추가 중첩 인스턴스 transform = 바깥 인스턴스 공간)을 준다. `nested[i].overrides`의 추가 중첩도 같은 층 인스턴스로 연다.

#### 15.29.6 설계 교차검증 반영(개정 28)

- 필수 넷: 가상 뿌리 걷기가 2단계에서 패키지 bulk를 읽음 → 머리 걷기 `CheckPrefabResolveChain`(1단계만), Required 표 대상은 hook이 `Reject`(Null이면 graph Required 검사가 먼저 실패해 진단 코드가 비었다), 중첩 대상 표의 추가 노드 번호는 수집 주소 번호 대응에서(추적 항목 순번은 수집 번호와 다르다), variant 원형 Entity frame 모드 뺌(층 인스턴스에서는 근거가 없고 되돌리기·remap·spawn 다시 매기기 단계까지 바꿔야 했다).
- 권장 다섯: 중첩 → 본문 참조는 수집 거부 그대로(시험), 열기 강한 행 staged 쓰기의 위치·Alive 조건과 공용 부품, shear는 편입 구움 함수를 공용으로(추가 루트 시험), 시험 보강, 열기 실패 뒤 다시 열기는 Settle 뒤.
- 사소 다섯: Entity 집합은 `entityGuid` 필드 값(레벨 지역 값)과 계약 대조, 행 단계 옮기기의 selector 규칙, 행 대상 경로 깊이 초과는 `PrefabDepthExceeded`를 먼저, PF6e3 착수 때 추적 항목 소비자 목록, 행 쓰기 공용 부품에 구성 인자.

#### 15.29.7 PF6e1a 구현 기록(개정 29)

PF6e1을 1a(구성 칸 저장)·1b(본문 → 중첩 참조 행·shear)로 나눈다. 1a에서 달라진 점:

- **뿌리 머리는 값이다**: `CheckPrefabResolveChain(sources, allocator, types, configuration, PrefabChainRoot, failure)` — 뿌리 머리(키 입력 표·base·overrides·nested)를 값으로 받고 자식만 공급으로 읽는다. 자식이 뿌리 AssetId에 닿으면 뿌리가 스택에 있어 순환이다. 공급 감싸개·임시 `PrefabAsset`이 필요 없다. 걷기 상태는 지역 캐시라 호출자 캐시는 그대로고, 실패는 Error 로그를 남긴다.
- **모양 규칙 view**: `ValidatePrefabComposition(allocator, PrefabCompositionShape, source, failure)`를 더하고 `PrefabAsset` 판이 이를 부른다(저장은 패키지 객체를 바꾸기 전 새 칸을 본다).
- **Name pool 대조는 nested가 있을 때만**이다(본문만 저장은 집합 Name을 쓰지 않는다 — 기존 시험 장면의 World는 pool이 다르다).
- **의존 쓰임**: 구성 대상은 plain·Required 쓰임이고, 본문에 같은 값(경로 없음)이 있으면 그 쓰임에 표지만 더한다.
- **본문만 입력 도우미** `MakePrefabBodySaveInput(roots, guids)`. 세션 `SaveInput`은 세션이 중첩·variant를 기억하는 PF6e2에서 더한다.
- 1a에서 본문이 중첩 객체를 가리키면 인코더가 지금처럼 `PrefabExternalReference`로 거부한다(행은 1b). variant 저장은 PF6e2 전까지 `Unsupported`다.
- `ComputePrefabNormalizedRevision`이 구성 view를 받는다(Name은 `objects.Names()`, 빈 구성이면 v1 2인자 판과 같은 값). 복제 hook은 구성 칸 사본으로 v2를 대조한다.
- `PlacePrefabArchetype` 가드는 경로 행 둘 이상이면 `Unsupported`다.
- 시험: `PrefabSaveCompositionTests.cpp`(장면은 배치 장면 + 편집 World pool = 패키지 집합 pool — `PlacementScene::worldNames`) — `PrefabEditing_SaveNestedOnlyPrefab`(놓기 가드 포함)·`PrefabEditing_SaveDependenciesIncludeChain`·`PrefabChain_CycleRejectedOnSave`·`PrefabChain_DepthRejectedOnSave`·`PrefabEditing_SaveInputShape`·`PrefabEditing_SaveRejectsNestedToBodyReference`·`PrefabAssetHooks_DuplicateComposedPrefab`. 1b 시험은 15.29.3절 목록의 나머지 넷이다.

#### 15.29.8 PF6e1a 리뷰 반영(개정 30)

- **순환 코드**: 걷기의 `PrefabCycle`을 `InvalidArgument`로 바꾸는 것은 다시 만난 prefab(`failure.related`)이 저장할 prefab일 때만이다(저장할 칸이 만든 순환). 뿌리를 거치지 않는 디스크의 순환(B ⊃ C ⊃ B)은 패키지 손상 그대로 `CorruptData`다.
- **수집 진단 로그**: 중첩 인스턴스마다 그 중첩 prefab 이름으로 `LogPrefabOverrideIssues`를 남기고 수를 `issues`에 더한다(바깥 prefab 이름으로 한 줄에 묶지 않는다). 수집 실패 로그에도 중첩 prefab을 넣는다.
- **무로그 실패 없앰**: 빈 입력(roots·nested 모두 빔)과 낡은 중첩 id `StaleHandle`도 Error 로그를 남긴다.
- **칸 쓰기 실패**: `WriteSaveFields`가 실패하면 둔 본문 bulk를 `UnstageBulk`로 뗀다.
- 시험 보강:
  - `PrefabEditing_SaveNestedOnlyPrefab`에 항등 transform 중첩 하나만 있는 prefab의 놓기 가드를 넣는다(옛 조건으로는 통과하던 자리).
  - 새 `PrefabEditing_ResaveSwapsBodyAndNested`: 본문 + 중첩 → 중첩만 다시 저장(본문 칸·본문 Soft 의존 빠짐, v2 재계산 일치) → 패키지 닫고 디스크에서 다시 열어 Loaded 모양 규칙·펼친 원형 → 본문만 다시 저장(중첩 칸·중첩 의존 빠짐).
  - `PrefabChain_DepthRejectedOnSave`에 경계 대조(깊이 `MaxPrefabNestingDepth`의 없는 prefab은 `PrefabMissingNested`)를 넣는다.
  - `PrefabEditing_SaveInputShape`에 부착 부모가 있는 중첩과 중첩 NodeGuid = 본문 NodeGuid(`PrefabDuplicateNodeGuid`)를 넣는다.
- 수집 진단이 있는 저장(`issues` > 0) 시험은 override 고아를 만들 스키마 바꾸기가 필요해 PF8 끝 시험에 둔다.

#### 15.29.9 PF6e1b 구현 기록(개정 31)

1b(본문 → 중첩 참조 행·shear)에서 15.29.3절과 달라지거나 더 정한 점:

- **중첩 대상 표**: `PrefabNestedTargets`(`Prefab/PrefabBody.h`)를 더하고 `EncodePrefabBody`·`ComputePrefabNormalizedRevision`이 끝 인자 `nested`(null이면 지금과 같다)로 받는다. 결과 행은 `PrefabBodyEncodeResult::crossReferences`다. `EncodePrefabNodes`(펼치기)는 표 없이 부른다.
- **hook 거부 까닭**: 처음 거부한 위치의 노드 번호·맨 위 필드·까닭(`required`·`slot`)을 남기고 그대로 지금 거부 갈래가 `PrefabExternalReference`를 낸다(Error 로그 문구 "... references a nested prefab object through a slot a cross reference cannot restore ({Reason})"). 행 수 한도는 hook이 위치를 받을 때 본다(넘으면 hook이 `CapacityExceeded`를 돌려 저장이 그 코드로 끝나고 `PrefabCrossReferenceLimit` 진단).
- **사후 판정 순서**(위치마다, hook이 받은 순서): `attachParent` → 경로 풀기·Transient·분류(weak 자리와 hook의 weak가 같아야 한다) → 되읽기(강한 자리는 `ObjectReference`, weak는 `WeakObjectReference`와 `PathCheckRestoreWeakReference`) → 대상 경로 길이. 행은 옮기지 않고 번호로 정렬한다.
- **공용 헤더**: 펼치기 분류(`ExpandClassifyRow`)와 행 비교(`CompareCrossReference`)를 `Prefab/Private/PrefabRowShape.h`로 옮겨 펼치기·모양 규칙·저장이 함께 쓴다.
- **표 만들기의 Entity**: Entity 집합에는 **다시 열면 그 Actor가 갖는 값** `Derive(N, DerivePrefabAddressEntity(instancePath, node))`를 넣는다. 원형 노드(수집 번호 ≤ 원형 노드 수)의 `entityGuid`가 그 값과 다르면 spawn 다시 매기기 계약 위반이라 Fatal이다. 세션에서 새로 더한(spawn하지 않은) 중첩 추가 Actor는 아직 지금 `entityGuid`라 그 값을 가리키는 본문 `SoftEntityId`는 표 밖으로 거부된다(본문 값을 바꾸지 않는다 — 다시 열면 그 Actor는 `Derive(N, G)`라 값이 어긋난다). 같은 Actor의 `Derive(N, G)`를 가리키는 값은 저장된다.
- **행 대상이 되는 객체**: 수집 번호가 있는 객체(살아 있는 원형 노드와 추가 노드)다. ~~추가 Actor의 선언 subobject는 표 밖이다~~ — 개정 33에서 넣는다(15.29.11절).
- **shear 검사의 root**: 수집 번호 대응의 Actor마다 그 root component에 앵커가 있으면 본다(추가 Actor는 Actor만 번호가 있다). `World::GetComponentAnchor`가 `NotFound`인 root(부착된 root·앵커를 지운 root)는 건너뛴다. 판정은 World 공용 함수 `BakeAnchoredRelative(relative, frame, transform)`(편입 구움과 같다 — `World/World.h`)다.
- **저장 흐름**: 수집(인스턴스마다 번호 대응을 (인스턴스, 번호) 순으로 모음) → shear 검사 → 표 만들기 → 본문 인코딩(표가 비면 null) → 모양 규칙(`shape.crossReferences`) → 걷기 → 의존 → revision v2(구성 view에 행) → 칸 쓰기(`crossReferences`). 결과 `PrefabSaveResult::crossReferences`는 행 수다.
- **복제 hook**: 구성에 중첩이 있으면 `TrustSoftEntities()` 표를 정규화·사본 인코딩에 넘긴다(본문 `SoftEntityId`가 가리키는 중첩 Entity는 임시 Registry에 없다 — 행 자리는 본문에 이미 null이다).
- 시험(`PrefabSaveCrossReferenceTests.cpp`, 장면은 `PrefabSaveTestScene.h`로 옮겨 1a 시험과 함께 쓴다):
  - `PrefabEditing_SaveNestedReferenceRows`: 강한 단일·`ObjectRefArray` 원소·weak 단일(중첩 Component)·struct 멤버(깊이 2 대상 `[N, M]`)·struct 배열 원소 멤버(앞 추가 노드를 지운 뒤 뒤 추가 노드)·struct 안 `ObjectRefArray` 원소(세션에서 더한 Actor) → 행 여섯의 순서·대상, 같은 prefab 두 번 중첩, 본문 `SoftEntityId`(중첩 Actor·spawn한 중첩 추가 Actor), 저장한 prefab spawn 왕복, 본문 자기 참조가 있는 구성 prefab 복제.
  - `PrefabEditing_SaveRejectsUnstorableNestedReference`: `attachParent`·Map 값 자리·표 밖 객체·지운 중첩 추가 Actor의 Entity·세션 추가 Actor의 지금 Entity(그 `Derive(N, G)`는 저장). Map·Set 자리는 두 갈래로 거부된다 — selector가 None·Index가 아닌 단계(Key 등)는 hook이, Index 단계로 오는 자리는 사후 판정의 경로 풀기가(둘 다 까닭 slot). 고정 장치에 객체 참조 Set이 없어 Map 값으로 본다.
  - `PrefabEditing_SaveRejectsRequiredNestedReference`(본문 Actor를 가리키면 저장), `PrefabEditing_SaveRejectsShearedNestedRoot`(회전한 원형 root·spawn한 추가 Actor root, 균일 scale은 저장).
  - 행 수 한도는 장면 비용(행 65537개 — 배열 MaxElements 밖)이 커 시험하지 않는다(판정은 hook 한 줄). 행 대상 깊이 초과는 개정 33에서 표를 직접 넘긴 인코딩으로 시험한다(15.29.11절).

#### 15.29.10 PF6e2 상세(개정 32)

15.29.4절을 구현 단위로 내린다. 다르면 이 절이 정본이다.

| 단계 | 내용 | 시험 |
|---|---|---|
| PF6e2a | 행 쓰기 공용 부품, `PlacePrefabArchetype` 행 채우기, `OpenPrefabAssetForEditing`(본문·중첩), 세션 중첩 목록 | `NestedRoundTrip`·`NestedOnlyRoundTrip`·`OpenRowTargetRemoved`·`OpenFailureCleansUp`·`OpenRejectsUnsupportedComposition` |
| PF6e2b | variant 열기·저장, 세션 `SaveInput` | `VariantRoundTrip` |

**행 쓰기 공용 부품**(`Prefab/Private/PrefabRowWrite.h`·`.cpp` — `prefab_row_write::RowWriter`): 펼치기의 `rowSlots_`·`rowTargets_`·`ClassifyRow`·강한 자리 쓰기(이웃 원소 묶음 `WriteRowElements`)·`RestoreWeakCrossReferences`·`RowFailed`·Cooked 거부 규칙을 옮긴다.

- 입력: allocator, Cooked 여부, 로그 prefab AssetId, failure, 행(`Span<const PrefabCrossReference>`), referrer 표(행 `referrer` 번호 → handle), 진단 콜백 `issue(user, code, row)`(펼치기는 `PrefabArchetypeIssue`, 열기는 `PrefabOverrideIssue`를 만든다 — Cooked 거부는 부품이 콜백 뒤에 본다).
- 단계: `Prepare()`(자리 확보) → 행마다 `Classify(transaction, registry, access, row, target)`(target null이면 `PrefabReferenceToRemovedNode` 진단과 건너뜀) → `WriteStrong(registry, access, transaction)` → (Commit) → `RestoreWeak(registry, access)`.
- 대상 찾기(주소 Entity → 펼친 노드)는 쓰는 쪽 몫이다(펼치기는 지금 표, 열기는 resolve 콜백).

**`PlacePrefabArchetype` 행 채우기**(`Prefab/PrefabSpawn.h`):

```cpp
// 편집 열기 행 채우기 입력이다(Docs/Design/Prefab 15.29.10절).
struct PrefabPlaceReferences {
    // 놓을 본문 원형 노드 번호 기준 행이다(모양 검사를 지난 PrefabAsset::crossReferences).
    Span<const PrefabCrossReference> rows{};
    // 행 대상 주소의 객체다. null handle은 지운 노드(PrefabReferenceToRemovedNode 진단)이고 오류는
    // 놓기 실패다.
    Result<ObjectHandle> (*resolve)(const PrefabNodeAddress& target, void* user) noexcept = nullptr;
    void* user = nullptr;
    // 행 진단(CrossReference 종류, path 0)을 받는다(null이면 Warning 로그).
    Array<PrefabOverrideIssue>* issues = nullptr;
};
```

- 끝 인자 `const PrefabPlaceReferences* references = nullptr`. 행이 있는데 resolve가 null이거나 referrer가 원형 노드 수 밖이면 `InvalidArgument`(계약 — Error 로그).
- 시점: 대상 찾기·분류·강한 자리 쓰기는 Stage 뒤·`PrepareActorCluster`/Commit 전, weak는 `FinishWorldBodyCommit` 뒤·편입 **전**이다(15.29.4절의 "편입 뒤"를 당긴다 — 편입 전 실패는 `DiscardUnadopted`로 아무것도 남기지 않는다. weak 복원은 Commit된 객체면 되고 편입과 무관하다).
- 편집 열기는 Editor 구성이라 Cooked 거부·EditorOnly 건너뛰기는 일어나지 않는다(부품은 그대로 지닌다).

**`OpenPrefabAssetForEditing`**(`PrefabEditor/PrefabEditSession.h`): `Result<void> OpenPrefabAssetForEditing(const PrefabEditOpenInput& input, PrefabEditSession& out, AssetDiagnostic* failure = nullptr)`.

1. out을 비우고 입력 모양(set·placements null, asset 0, level null — `InvalidArgument`)을 본다. ~~편집 World·Editor 구성 검사는 놓기·spawn이 한다~~ — 개정 35: 편집 World·Editor 구성이 아니면 여기서 `Unsupported`(15.29.13절).
2. 패키지를 열고(열려 있으면 그대로) 대표 `PrefabAsset`을 빌려(아니면 `TypeMismatch`·Error 로그) `ValidatePrefabComposition(Loaded)` → `CopyPrefabArchetypeInput`(키 0) → NestedInstance 추가 노드 검사(15.29.4 2).
3. variant(PF6e2b — 그 전에는 `Unsupported`와 Error 로그).
4. 중첩마다 `SpawnPrefabPlacement(placements, level, nested[i], issues, failure)` — 저장 순서(instanceGuid 순). id를 세션 목록에 넣는다(용량은 spawn 전에 확보).
5. 본문(objectCount ≠ 0): 입력의 구성 칸을 비우고 `resolvedRevision = ComputePrefabResolvedRevision(Editor, 입력 키 칸)` → `ResolvePrefabArchetype(Editor)` → 지금 `OpenPrefabForEditing`의 놓기(대응표·Actor 목록 용량 확보 → `PlacePrefabArchetype(…, references)`)를 공용 함수로 뽑아 쓴다. resolve: 대상 주소 첫 원소 N으로 `FindInstanceByGuid(PrefabInstanceKey(level의 레벨 인스턴스 Guid, N))` — 없으면 계약 위반 `InvalidArgument`(Error 로그 — 모양 검사가 행 대상 머리를 중첩 NodeGuid로 묶는다) — 뒤 `FindPrefabNode(prefabs, id, 나머지 경로, node)`(빈 경로면 추가 노드 포함)의 값, `NotFound`면 null(지운 노드), 그 밖 오류는 그대로. 추가 Actor의 선언 subobject 대상(`PrefabSubobjectNodeGuid(G, id)` — 15.29.11절)도 찾도록 `FindPrefabNode`의 빈 경로 판이 추가 노드 다음으로 "추가 Object 노드 G의 선언 subobject id"를 본다(추적 항목에 추가 노드 선언 subobject 표가 없으면 Actor 아래 이름으로 찾는다 — 수집·저장과 같은 실효 이름 판정).
6. 4·5가 실패하면 이미 spawn한 중첩 인스턴스의 살아 있는 Actor를 `World::DestroyActor`로 파괴 요청하고 out을 비운다(15.29.4 4 — 같은 World 다시 열기는 Settle 뒤).
7. 성공하면 세션 asset·본문 Actor·대응표·중첩 id를 둔다.

- 세션: `Nested()`(중첩 추적 id — 열 때 순서), `Variant()`·`Base()`(PF6e2b). `Clear`가 모두 비운다. 세션은 편집 중 중첩을 더하거나 빼는 것을 따라가지 않는다(본문 Actor와 같은 한계 — 더하는 편집은 PF6e3·ST).
- `OpenPrefabForEditing(prefabs, archetype, …)`은 5의 공용 놓기를 행 없이 부른다.

**PF6e2b**(variant):

- 열기 3: 기준 원형을 `placements.Archetypes().resolve(base)`로 얻어 `SpawnPrefabArchetype`(tracked, instanceGuid = `DeriveGuid("Rocks.Prefab.VariantEdit.v1", AssetId)`, overrides = 입력 `overrides`(비면 null), level, 원점·부착 없음, issues). 세션 `Variant()`·`Base()`를 둔다. variant는 본문·nested가 없으므로 4·5를 건너뛴다.
- 저장(`PrefabSaveInput::variant`): 입력 모양(15.29.3 1)을 지난 뒤 그 인스턴스를 `inputs.fill`로 채워 `CapturePrefabPlacement` → `overrides`(그 집합), `base` = 추적 항목 asset. 본문·nested·crossReferences는 빈다. shear·표·인코딩은 없다. 모양 규칙·걷기·의존(base Hard·overrides의 NestedInstance prefab)·revision v2·칸 쓰기는 15.29.3 그대로다.
- `PrefabEditSession::SaveInput(PrefabWorld&) → PrefabSaveInput`: roots = 본문 Actor, guids = 세션 콜백, prefabs, nested = `Nested()`, variant = `Variant()`(variant면 roots·nested 빔). inputs는 비운다(세션 추가 노드 콜백은 호출자가 채운다).

#### 15.29.11 PF6e1b 리뷰 반영(개정 33)

- **본문 root가 중첩 노드(필수)**: 표를 만든 뒤 본문 root가 표에 있으면(중첩 원형 Actor·세션 fill로 그 인스턴스에 더한 Actor) `InvalidArgument`·`PrefabUnsaveableNode`와 Error 로그("... root actor also belongs to a nested prefab instance ..."). 원형 Actor면 펼친 원형에서 본문 노드와 중첩 노드의 주소 Entity가 겹쳐 해석이 실패하고, 세션 Actor면 같은 Actor가 이중으로 저장되던 것을 막는다. World Actor의 Inner는 소유 Actor를 따르므로 root만 본다.
- **추가 Actor의 선언 subobject를 표에 넣는다**: 수집 번호가 있는 추가 Actor(번호 > `archetypeNodes`)마다 그 클래스의 선언 subobject를 소유 필드 실효 이름으로 찾아(수집·graph와 같은 판정) 번호가 없으면 `AddObject([N], PrefabSubobjectNodeGuid(G, id))`로 넣는다 — 펼치기가 그 subobject를 같은 NodeGuid 노드로 만든다(값이 달라 수집이 따로 번호를 준 subobject는 그 번호로 이미 들어 있다). 그런 subobject를 가리키는 본문 자리는 이제 행이다. 편집 열기의 행 대상 찾기도 그 노드를 찾아야 한다(15.29.10절 5).
- **문서·주석**: Map·Set 자리 거부 갈래를 두 갈래로 적는다(15.29.9절). `BakeAnchoredRelative` 주석에 항등 frame의 곱셈 길(판정 같음·반올림만 다름)과 실패 코드를 늘 `Unsupported`로 모음을 적는다. 원형 노드 수는 집합 `archetypeNodes`로 센다.
- **Entity 계약**: 원형 노드 Entity 불일치 Fatal은 그대로다. 편집 World의 Entity를 다시 매기는 도구(레벨 복제 remap·`DuplicatePrefabPlacement`·undo)는 추적 인스턴스 노드의 Entity를 `Derive(instanceGuid, 주소 Entity)` 규칙대로 일관되게 다시 매겨야 한다(어기면 저장이 Fatal로 알린다).
- 시험:
  - `PrefabEditing_SaveRejectsBodyRootInNestedInstance`: 중첩 원형 Actor·세션 추가 Actor를 본문 root로 → `PrefabUnsaveableNode`.
  - `PrefabEditing_SaveNestedAddedSubobjectRow`: 같은 중첩 Actor를 두 자리(strong·crew[0])가 가리키면 행 둘, weak 배열 원소(weakList[0])가 spawn한 중첩 추가 Actor의 선언 subobject를 가리키면 `[N]`·`PrefabSubobjectNodeGuid(G, part)` 행, spawn 왕복과 해석 진단 없음.
  - `PrefabEditing_NestedTargetTableEncode`: 표 입력 검사(null object·빈 경로·0 원소·0 node·같은 object 두 번·0 Entity), 행 대상 깊이 초과 `PrefabDepthExceeded`, 한도 길이는 행 하나.
  - `PrefabEditing_SaveNestedReferenceRows` 왕복이 여섯 자리 모두 비지 않음과 해석 진단 없음을 본다.

#### 15.29.12 PF6e2a 구현 기록(개정 34)

15.29.10절에서 달라지거나 더 정한 점:

- **공용 부품**: `prefab_row_write::RowWriter`(`Prefab/Private/PrefabRowWrite.h`·`.cpp`)는 `Prepare(rows)`로 행을 받고 `Classify(…, row, referrer, target)`가 행마다 referrer handle을 받는다(펼치기는 펼친 노드, 열기는 놓인 본문 staged 노드). 행 경로 옮기기(`RowPath`)·없는 단계 갈래·이웃 원소 판정도 옮겼다. 펼치기는 주소 Entity 표로 대상을 찾아 부품에 넘기고 진단 콜백이 `PrefabArchetypeIssue`를 만든다(Cooked 거부는 부품 몫).
- **놓기**: `SpawnChunk`가 끝 인자 `references`를 받는다(placed만 쓴다). 행 계약은 해석 전에 보고(`CheckPlaceRows`), 대상 찾기·분류·강한 쓰기는 본문 Stage 뒤 `PrepareActorCluster` 앞, weak는 `FinishWorldBodyCommit` 뒤 `ObjectAccessScope` 안에서 편입 전이다. 진단은 `PlaceRowIssues`가 `references->issues`에 붙이거나(null이면) 끝날 때 로그로 남긴다.
- **`FindPrefabNode`**: 빈 경로에서 원형 노드·추가 노드로 못 찾으면 추가 Object 노드 G마다 그 클래스 선언 subobject id로 `PrefabSubobjectNodeGuid(G, id)`를 대조해 G 아래 소유 필드 실효 이름의 자식을 돌려준다(15.29.11절 대상의 열기 — 행 대상 찾기가 이 함수를 쓴다).
- **세션**: `PrefabEditOpenAccess`(세션 friend)가 본문 놓기(`PlaceBody` — out을 비우지 않고 용량만 더 잡는다)와 열기를 맡는다. `OpenPrefabForEditing`도 같은 놓기를 행 없이 부른다. 세션에 `Nested()`가 생겼다(`Variant()`·`Base()`·`SaveInput`은 PF6e2b).
- **열기 실패 정리**: 중첩 spawn·본문 해석·놓기 실패는 세션에 넣은 중첩 id의 살아 있는 Actor를 `DestroyActor`로 파괴 요청하고(실패는 Error 로그) out을 비운다.
- 시험(`PrefabOpenTests.cpp` — 같은 패키지 집합의 두 번째 편집 World `OpenWorld`):
  - `PrefabEditing_NestedRoundTrip`: 회전한 중첩·항등 중첩, strong·weak(중첩 part)·crew[0] 행과 본문 `SoftEntityId` → 열면 월드 행렬·행 대상·`SoftEntityId` 대상(`FindActorByEntityId`) 같음·진단 없음, 다시 저장하면 같은 칸.
  - `PrefabEditing_NestedOnlyRoundTrip`: 본문 Actor 없음·중첩 둘, 다시 저장하면 같은 칸.
  - `PrefabEditing_OpenRowTargetRemoved`: 두 Actor prefab Pair의 둘째 Actor를 가리킨 뒤 Pair를 첫 Actor만으로 다시 저장 → 열면 자리 null·`CrossReference` `PrefabReferenceToRemovedNode` 하나(entry 0·node = 본문 link), 다시 저장하면 행 0.
  - `PrefabEditing_OpenFailureCleansUp`: 본문 Actor가 남은 World에 다시 열기 → `AlreadyExists`·out 빔·새 중첩 Actor 파괴 대기, Settle 전 다시 열기 `AlreadyExists`, 막던 본문을 치우고 Settle 뒤 성공.
  - `PrefabEditing_OpenRejectsUnsupportedComposition`: 중첩 배치 overrides의 NestedInstance 추가 노드·variant(base) → `Unsupported`, 추적 인스턴스 없음. `PlacePrefabArchetype` 펼친 원형 거부는 PF6e1a 시험(놓기 가드)이 본다.
  - `PrefabEditing_SaveNestedAddedSubobjectRow`에 `FindPrefabNode`의 선언 subobject 조회 단언을 더했다.

#### 15.29.13 PF6e2a 리뷰 반영·PF6e2b 구현(개정 35)

PF6e2a 리뷰(필수 0·권장 3·사소 6) 반영:

- **열기 구성 검사(R1)**: `OpenPrefabAssetForEditing`이 입력 모양 다음, 패키지를 열기 전에 편집 World(`WorldKind::Editor`)·Editor 구성 `PrefabWorld`인지 본다(아니면 `Unsupported`와 Error 로그). 놓기 가드만으로는 중첩만 있는 prefab이 게임·Cooked World에서 열렸고, 본문이 있으면 중첩을 만든 뒤 거부해 파괴 대기만 남겼다.
- **`FindPrefabNode` 계약(R2)**: 추가 Object 노드 G가 더 살아 있지 않으면(파괴 대기·회수 — 타입을 얻지 못함) 건너뛴다. 그 아래 노드는 모르는 NodeGuid(`NotFound`)이고 다른 추가 노드의 선언 subobject 조회를 막지 않는다. 실효 이름은 공용 `EffectiveToolName`(S2).
- **시험(R3)**: `PrefabEditing_PlaceRowFailures`(직접 만든 행으로 `PlacePrefabArchetype` — resolve 오류, 강한 배열 원소 범위 밖 Commit 전 `CorruptData`, weak 배열 원소 범위 밖 Commit 뒤·편입 전 `CorruptData`: World에 Actor 없음·failure error·asset, 없는 필드 `PrefabOverrideOrphaned`와 대상 타입 다름 `PrefabOverrideTypeMismatch` 진단의 kind·entry·node·path), `PrefabEditing_OpenNestedSpawnFailureCleansUp`(둘째 중첩 열쇠를 미리 두면 첫째 중첩 Actor만 파괴 대기·out 빔), `PrefabEditing_OpenRejectsNonEditorWorld`(Tryout World에 중첩만 있는 prefab → 추적 인스턴스 없음).
- 사소: 열기·놓기가 실패해도 그때까지 붙인 진단은 `issues`에 남는다(S1 — 헤더 계약), 대표 객체 없음·패키지 읽기 실패 Error 로그(S3), 열기가 연 패키지는 실패해도 집합에 열린 채(S4 — 헤더 계약), 집합에 선언 subobject 항목(DeclaredSubobject)이 있어도 `FindPrefabNode`는 파생 Guid `PrefabSubobjectNodeGuid(G, id)`로 같은 객체를 찾는다(S5 — 해 없음), placed가 아닌 spawn의 빈 행 부품은 할당이 없다(S6 — 그대로).

PF6e2b(15.29.10절 계획에서 달라지거나 더 정한 점):

- **variant 열쇠**: `PrefabVariantEditGuid(AssetId)`(`PrefabEditor/PrefabEditing.h` — `DeriveGuid(PrefabVariantEditDomain = "Rocks.Prefab.VariantEdit.v1", GuidBytes(AssetId))`).
- **열기**: 기준 원형을 `placements.Archetypes().resolve(base)`로 얻고(공급 계약 — 원형·lease 에셋 = base, 아니면 `InvalidArgument`) lease가 있으면 `SpawnPrefab`, 없으면 `SpawnPrefabArchetype`이다(`SpawnPrefabPlacement`는 baseRevision Warning이 늘 나서 쓰지 않는다). 빈 overrides는 null로 넘긴다. 새 spawn 인자 `SpawnPrefabParams::clearUnmatchedEntities`를 켜서 인스턴스 노드가 아닌 Entity를 가리키는 SoftEntityId 값(지운 기준 노드를 가리키던 override 값)을 비우고 그 값을 담은 노드마다 `PrefabReferenceToRemovedNode` 본문 진단(Removed)을 남긴다 — 게임 펼치기 끝 검사(15.16절 `clearUnmatched`)와 같은 결과다. 레벨 배치·중첩 열기는 끄고 둔다(레벨 다른 Actor·중첩 → 본문 Entity 값은 정당하다). overrides가 없으면 보지 않는다.
- **저장**: `CaptureVariant`가 입력 모양(roots·nested 함께, prefabs 없음·다른 World, 부착 부모, instanceGuid ≠ `PrefabVariantEditGuid(asset)` → `InvalidArgument`·`PrefabUnsaveableNode`, 낡은 id `StaleHandle`, Name pool 다름 `InvalidArgument` — Error 로그)을 보고 `inputs.fill` → `CapturePrefabPlacement`(진단은 기준 prefab 이름 Warning 로그·결과 `issues`)로 overrides를, 추적 항목 asset을 base로 얻는다. roots·nested가 비므로 본문·중첩 단계는 아무 일도 하지 않고 모양 규칙(`base`·`baseSet`·`overrides`)·걷기(`PrefabChainRoot::base`·`overrides`)·의존(base Hard)·revision v2·칸 쓰기가 base·overrides를 받는다. 자기 자신을 기준으로 둔 variant는 걷기 순환(`InvalidArgument`·`PrefabCycle`)이다.
- **세션**: `Variant()`·`Base()`·`SaveInput(PrefabWorld&)`. 시험 `OpenWorld::Resave`가 세션 `SaveInput`을 쓴다.
- 시험(`PrefabOpenTests.cpp`):
  - `PrefabEditing_VariantRoundTrip`: 값 하나(part setting) → base·overrides만(본문·nested 빔, base Hard 의존) → 열면 같은 열쇠·같은 Entity·그 값·진단 없음, 그대로 다시 저장하면 같은 칸 → 값 하나 더(logic level) → overrides만 늘고 revision 바뀜 → 같은 World에서 닫고 다시 열면 두 값.
  - `PrefabEditing_VariantOfComposedBase`: 회전 중첩을 품은 기준의 variant가 중첩 경로 주소(`[N]`) 값을 담고 열면 그 값·중첩 월드 행렬이 같음, 다시 저장하면 같은 칸.
  - `PrefabEditing_VariantAddedActor`: 세션 fill 추가 Actor(Object 하나 + 선언 subobject 항목, root에 인스턴스 앵커 — 앵커 없는 추가 루트 relative는 수집하지 않아 첫 저장과 열린 뒤 저장의 Record가 달라진다, 11장 PF5d3·ST 몫) → 열면 Entity `Derive(PrefabVariantEditGuid, NodeGuid)`, 다시 저장하면 같은 칸.
  - `PrefabEditing_VariantRemovedBaseNodeReference`: 기준 holder SoftEntityId → 기준 target 왕복, 기준에서 target을 지우고 다시 열면 값이 비고 `PrefabReferenceToRemovedNode`.
  - `PrefabEditing_VariantSaveInputShape`: roots 함께·prefabs 없음·평범한 인스턴스·다른 variant의 열쇠·부착 → `PrefabUnsaveableNode`, 자기 자신 기준 `PrefabCycle`, 낡은 id `StaleHandle`.
  - `PrefabEditing_SaveInputShape`의 variant 항목은 "nested와 함께 준 variant" `PrefabUnsaveableNode`로, `PrefabEditing_OpenRejectsUnsupportedComposition`의 variant 항목은 "variant overrides의 NestedInstance 추가 노드" `Unsupported`로 바꿨다.
- 남긴 범위: variant 저장은 overrides의 인스턴스 밖 SoftEntityId(레벨 Actor)를 거부하지 않는다(그대로 저장되고 열기·펼치기가 비우고 진단한다 — 본문 저장의 `PrefabExternalReference` 거부와 맞추는 것은 PF8 전 key 항목과 함께 본다).

#### 15.29.14 PF6e2b 리뷰 반영(개정 36)

PF6e2b 리뷰(필수 0·권장 2·사소 6) 반영:

- **정당한 값 유지 시험(R1)**: `clearUnmatchedEntities`가 인스턴스 노드를 가리키는 값은 지우지 않음을 단언한다.
  - `PrefabEditing_VariantAddedActorReference`(새 시험): 기준 holder SoftEntityId가 세션에서 더한 Actor(root 없는 SaveActor — 앵커 불필요)를 가리키게 저장 → 수집이 추가 노드 NodeGuid로 되돌려 담고, 열면 값 = 추가 Actor Entity = `Derive(PrefabVariantEditGuid, NodeGuid)`·진단 없음, 다시 저장하면 같은 칸.
  - `PrefabEditing_VariantOfComposedBase`(보강): 기준 Outer에 본문 soft Actor를 더하고 그 SoftEntityId가 기준 중첩 leaf를 가리키게 저장 → 열면 연 leaf Entity(저장 World leaf와 같은 Entity)·진단 없음. leaf는 본문 Actor를 뺀 쪽으로 고른다.
- **지운 기준 노드 진단 단언(R2)**: `PrefabEditing_VariantRemovedBaseNodeReference`가 진단 하나·`Removed`·`PrefabOverrideBodyEntry`·node = holder를 보고, 그대로 다시 저장하면 그 값 override가 빠진다(values 빔 — 기준 값도 빈 값).
- **빈 variant 시험(S5)**: `PrefabEditing_VariantEmptyRoundTrip` — 고친 것 없이 저장하면 values·keys·added·removed가 빈 variant(수집은 원형 노드 주소표를 늘 남기므로 `IsEmptyPrefabOverrideSet`은 거짓 — 열기는 그 집합을 그대로 넘긴다), base Hard 의존, 열면 항목 없는 인스턴스·진단 없음, 다시 저장하면 같은 칸.
- 사소:
  - S1: 중첩 열기는 `clearUnmatchedEntities`를 켜지 않으므로 중첩 overrides의 SoftEntityId가 지운 노드를 가리켜도 열기는 비우거나 진단하지 않는다(게임 펼치기는 끝 검사로 비우고 진단한다 — 중첩 배치 값이 바깥 본문·다른 중첩을 정당하게 가리키므로 같은 검사를 쓰려면 바깥 Entity 집합을 받아야 한다. PF6e3에서 층 인스턴스와 함께 본다).
  - S2: 열기의 빈 overrides 판정은 `IsEmptyPrefabOverrideSet`.
  - S3: 세션 수명 주석에 variant 편집 인스턴스 Actor를 넣었다.
  - S4: variant 편집 인스턴스가 항등 transform이 아니면 저장이 Warning 로그를 낸다("variant stores no origin and the move is not saved" — variant는 원점을 담지 않는다, 저장은 계속).
  - S6: `PrefabEditing_PlaceRowFailures`에 weakList가 weak 배열이라는 주석.

#### 15.29.15 PF6e3 상세(개정 37)

15.29.5 개요를 바꾼다: 추가 중첩 G를 **spawn이** 층으로 쌓지 않고, 편집기가 **층 원형**(기준 원형 위에 G마다 그 펼친 원형을 접두 `[G]` 층으로 붙여 펼친 원형 하나)을 먼저 만들어 평범한 추적 spawn에 넘긴다. 층 원형은 "추가 중첩 뼈대만 가진 가상 variant"의 펼침이라 기존 펼치기(15.6절)가 그대로 만든다. 그러면 층 노드는 원형 노드(경로 `[G, …]`)가 되어 spawn의 대응·적용·다시 매기기, 수집, 되돌리기, 노드 조회, 명시 override가 지금 코드 그대로 층 노드를 다룬다. spawn에 층 Stage를 넣으면(개요안) spawn 묶음·`OverrideApply`·추적 항목·수집을 모두 여러 원형으로 넓혀야 해 얻는 것이 없다.

**층 원형**(`Prefab/PrefabResolve.h`):

```cpp
// 층 원형 하나의 추가 중첩 층이다(overrides의 NestedInstance 추가 노드 순서).
struct PrefabLayeredNested {
    Guid node;          // 추가 노드 NodeGuid G(층 접두)
    AssetId prefab{};   // 그 prefab
    Transform transform; // 그 추가 노드 transform(층 경로 행 transform과 같다)
};

// base(펼친 기준 원형 — Editor) 위에 set의 NestedInstance 추가 노드마다 nested[i](그 prefab의 펼친
// 원형, 같은 순서)를 접두 [G] 층으로 펼친 원형이다(Docs/Design/Prefab 15.29.15절).
ROCKS_PREFAB_API Result<SharedPtr<const PrefabArchetype>> MakePrefabLayeredArchetype(
    Allocator& allocator, TypeRegistry& types, NamePool* names,
    const SharedPtr<const PrefabArchetype>& base, const PrefabOverrideSet& set,
    Span<const SharedPtr<const PrefabArchetype>> nested, AssetDiagnostic* failure = nullptr) noexcept;
```

1. 계약(어기면 `InvalidArgument`와 Error 로그): base·nested 원소 null 아님, 모두 Editor 구성, set의 NestedInstance 수 = nested 수 ≥ 1, nested[i]의 `Asset()` = i번째 NestedInstance의 `prefab`, 같은 AssetId의 nested 원소는 같은 원형(같은 `ResolvedRevision()`), names 있음(base·nested 원형을 만든 공급과 같은 pool).
2. 가상 뿌리 입력: `PrefabArchetypeInput{asset = DeriveGuid(PrefabLayeredDomain = "Rocks.Prefab.Layered.v1", GuidBytes(base 에셋)), base = base 에셋, overrides = 뼈대}`. 뼈대는 set의 NestedInstance 추가 노드만(주소 = 그 NodeGuid, 원형 노드 주소 0개 — `prefab`·`transform` 그대로) 담은 집합이다. 값·key·삭제·Object 항목은 넣지 않는다 — 그것은 spawn이 층 원형 위에 적용한다.
3. 입력 `PrefabResolveInput{root = 가상 에셋, entries = [가상 뿌리, base, nested…]}` — base·nested는 캐시 원형 항목(키 = 그 원형 `ResolvedRevision()`)이라 펼치기가 그 아래로 내려가지 않는다. 같은 AssetId는 항목 하나(같은 prefab을 두 번 더해도, G의 prefab이 base와 같아도). 가상 뿌리 키는 결과가 쓰지 않는다(아래 4).
4. `ResolvePrefabResolveInput(Editor)`의 결과를 **기준의 (Asset, ResolvedRevision)으로 다시 붙이고**(펼치기 입력의 뿌리 표지로 넘겨 Finish가 그 값으로 만든다 — 원형 접근자에 가상 뿌리 값이 남지 않는다) 층 표 `LayeredNested() → Span<const PrefabLayeredNested>`(평범한 원형은 빔)를 둔다. 그래서 추적 항목 `asset`·`resolvedRevision`이 기준 prefab의 값이다(variant 저장의 base, 중첩 수집의 `prefab`·`baseRevision`이 그대로 맞다). 층 원형은 캐시에 넣지 않는다(키가 내용을 다 담지 않는다 — 추적 항목만 쥔다). **인스턴스 원형은 늘 `record->archetype`이다** — `record->asset`·키로 캐시·공급을 다시 찾으면 층 노드 없는 기준 원형이 나온다(원형을 받는 공개 API — 수집·되돌리기 — 는 노드 수 불일치를 `InvalidArgument`로 거부한다). 진단 귀속: 실패 failure.asset과 해석 진단 층 asset의 가상 뿌리 id는 기준 에셋으로 바꾸고(G 층 진단은 G prefab), 실패하면 Error 로그 한 줄(`... layered archetype of {Base} with {Count} added nested prefabs could not be made`)을 남긴다.
5. 결과 노드 = 기준 노드 → 층마다 G 원형 노드(경로 `[G] + 안쪽 경로`), `NodeEntity` = `Derive(G, X)` 꼴의 주소 Entity, 층 root 경로 행 transform = G의 `transform`, G 안 `SoftEntityId`는 펼치기 (c)가 `Derive(G, ·)`로 다시 매긴 값이다. 노드 수 초과·깊이(경로 길이 1 + G 높이 > `MaxPrefabNestingDepth`)는 펼치기 오류 그대로다. 순환은 nested[i]를 해석할 때 이미 걸린다(G의 사슬이 바깥 prefab을 품으면 G 해석이 순환이다).

**spawn**(`PrefabSpawn.cpp`·`PrefabOverrideApply.cpp`): 집합의 NestedInstance 검사(P6-D8)를 바꾼다.

- 원형이 층 원형이면: 추적 spawn·Editor 구성 `PrefabWorld`만 받고, 집합의 NestedInstance 추가 노드 목록(순서·NodeGuid·prefab·transform)이 `LayeredNested()`와 같아야 한다. 어기면 `InvalidArgument`·`PrefabOverridePathInvalid`와 Error 로그(`... layered archetype does not match the overrides' nested instances`). 층 원형에 overrides가 없으면(null) 같은 거부다.
- 평범한 원형에 NestedInstance가 있으면 지금처럼 `Unsupported`(P6-D8).
- `BuildOverridePlan`은 주 층 원형의 `LayeredNested()`에 있는 NestedInstance를 **원형 안 층**(`AddedNodePlan::layer = InlineLayer` — 객체를 만들지 않음, `added` 출력 null)으로 받고, 그 G는 주소 모호성 검사(경로 머리와 같은 NodeGuid)에서 뺀다(그 머리가 바로 그 층이다). `[G, …]` 주소는 지금처럼 주 층 `FindNode(경로, node)`로 풀린다. 펼치기의 층 묶음 길(`layers.Size() > 1`)은 그대로다.
- 순서(개정 38 — 15.29.16 M1): 펼치기도 추가 중첩 층을 먼저 `Derive(G, ·)`로 다시 매긴 뒤(`RemapAddedLayers`) 집합을 적용한다(`ApplyBundles` → `RemapBundles`). 층 원형은 그 `RemapAddedLayers`까지 미리 한 것이고, spawn은 적용 → 인스턴스 다시 매기기를 그대로 한다 — 같은 순서다. 층 몫 payload의 `SoftEntityId`는 두 길 모두 원형 frame 값(`Derive(G, X)` — 수집이 쓰는 값)이고, 층 지역 값 X는 두 길 모두 따로 받지 않는다(기준 노드 Entity와 같으면 그 노드, 아니면 끝 검사·unmatched — variant 열기는 비우고 진단). 지운 층 노드를 가리키는 값은 두 길 모두 비워진다(진단 모양만 다를 수 있다).
- 집합 S의 추가 Object가 층 노드(`[G, X]` 주소)에 붙는 것은 된다(형식·펼치기·층 원형 spawn 모두 받는다). 15.29.5의 "층 안 추가 노드 거부"는 G 자신의 집합 몫이다.
- 모호성 검사에서 빼는 것은 `LayeredNested()`의 G가 경로 머리와 같은 경우뿐이다. 빈 경로 `main.FindNode(G)`(기준 노드 NodeGuid = G)는 그대로 거부한다. 기준이 이미 G를 중첩 instanceGuid로 쓰면 층 원형을 만들 때 뼈대 적용(펼치기의 원래 검사)이 거부한다.
- 층 원형은 캐시에 넣지 않고(`PrefabArchetypeCache::Insert`가 `LayeredNested()` 비지 않은 원형을 계약 위반으로 거부) lease spawn(`SpawnPrefab`)에도 넘기지 않는다(lease 길은 캐시에서 평범한 기준 원형을 찾는다 — 거부).

**수집**(`PrefabCollectInput::spawned` — `const PrefabOverrideSet*`, spawn에 준 집합 = 추적 항목 `overrides`):

- 원형이 층 원형이면 spawned가 있어야 하고 그 NestedInstance 목록이 `LayeredNested()`와 같아야 한다(아니면 `InvalidArgument`). 수집은 그 NestedInstance 추가 노드를 spawned의 상대 순서를 지켜 **다른 추가 노드보다 앞**에 그대로 낸다(NodeGuid·prefab·transform — 객체가 없어 payload 참조·부모가 가리키지 않으므로 위치는 번호 안정만 정한다). 손으로 만든 집합처럼 섞인 순서면 첫 저장에서 순서·revision이 바뀌고 그 뒤로는 안정하다. 층 노드는 원형 노드라 값·삭제 항목이 경로 `[G, …]` 주소로 나오고, 참조 값은 층째 주소 표 번호, `SoftEntityId`는 원형 frame `Derive(G, X)`로 되돌린다(되돌림 표가 `NodeEntity`라 그대로다).
- 평범한 원형에 spawned를 주면 NestedInstance가 없어야 한다(있으면 `InvalidArgument`). `CapturePrefabPlacement`는 늘 spawned = 추적 항목 `overrides`를 넘긴다.

**추적 항목 소비자**(15.29.6 사소 — 층 원형에서 바뀌는 것):

| 소비자 | 층 원형 인스턴스 |
|---|---|
| `FindPrefabNode`(Guid·주소) | 층 노드 = 원형 `FindNode([G, …], X)` — 그대로. G 자체(NestedInstance 추가 노드)는 `added` handle null → `NotFound` |
| `RevertPrefabOverride` | 층 노드의 원형 값 = G 원형 값(층 원형 본문) — 그대로 |
| `PrefabExplicitOverrides` | 주소 열쇠 `[G, …]` — 그대로 |
| 수집·`CapturePrefabPlacement` | `spawned`(위) |
| `SetPrefabInstanceTransform` | 층 root 앵커 frame에 G transform — 그대로 |
| 레벨 복제 배치 다시 매기기(`PrefabPlacementRemap`) | 레벨 배치는 NestedInstance를 담지 않는다(P6-D8) — 해당 없음 |
| `SpawnPrefabPlacement` 길(편집 undo 되살리기·배치 sync → Tryout 복제 spawn hook·`DuplicatePrefabPlacement`·중첩 열기) | 개정 38: Editor 구성 추적 spawn이고 집합에 NestedInstance가 있으면 안에서 층 원형을 만들어 `SpawnPrefabArchetype`(아래 열기) — 다섯 길이 한 곳 |
| 레벨 저장의 배치 수집 | NestedInstance가 있는 배치 기록은 저장 거부(`InvalidArgument`·`PrefabOverridePathInvalid`, P6-D8 — 레벨 에셋은 추가 중첩을 담지 않는다) |
| `FindAddedSubobject`·추적 항목 `added` | NestedInstance 자리 handle null(건너뜀) — 그대로 |
| 저장 중첩 대상 표·shear | 층 노드 주소 `[N, G, …]`·Entity `Derive(N, Derive(G, X))`, 층 root frame — 그대로 |

**열기**(`OpenPrefabAssetForEditing`): 15.29.4 2의 `Unsupported`를 없앤다. 층 원형 spawn은 공용 부품 하나(~~PrefabEditor Private~~ 개정 39: 런타임 `MakePlacementLayeredArchetype` — 15.29.17절 — 기준과 NestedInstance마다 그 prefab의 원형을 `placements.Archetypes().resolve`로 얻어(공급 계약 — 원형 에셋 = 요청 에셋) `MakePrefabLayeredArchetype` → `SpawnPrefabArchetype`)다. 중첩은 `SpawnPrefabPlacement`가 그 부품을 부르고(위 표 — Editor 구성 추적 spawn일 때, `baseRevision` Warning 그대로), variant는 열기가 직접 부른다(`clearUnmatchedEntities` 켬). Cooked 구성·추적 아닌 spawn은 NestedInstance를 지금처럼 거부한다(P6-D8). NestedInstance가 없으면 지금 길 그대로다. 공급·층 원형 실패면 지금 열기 실패 정리(앞서 spawn한 중첩 파괴 요청·out 빔)다.

**저장 경고**(15.29.16 R4): 세션 저장 입력에 들지 않은 그 Level의 추적 인스턴스(편집 World에 새로 놓은 prefab 인스턴스 — 세션이 따라가지 않는다)가 있으면 저장이 인스턴스마다 Warning을 남긴다(저장은 계속 — 세션 더하기는 PF6e3b·ST).

**중첩 열기 clearUnmatched**: 층이 생겨도 중첩 열기는 `clearUnmatchedEntities`를 끈다(15.29.14 S1 그대로 — 매달린 값은 남고 진단이 없다).

**저장**: 바뀌는 것 없다 — 수집이 NestedInstance와 층 주소를 내고, 모양·걷기(NestedInstance 자식)·의존(Hard)·revision이 이미 그 칸을 다룬다.

**나누기**:

| 단계 | 내용 | 시험 |
|---|---|---|
| PF6e3a | 층 원형, spawn·`BuildOverridePlan` 원형 안 층, 수집 `spawned`, 열기 | 아래 |
| PF6e3b | 세션 추가 중첩 더하기·빼기 — 전제: 같은 instanceGuid 다시 spawn은 Settle 뒤라 Capture(세션 fill — 추가 루트·명시 override·세션 NodeGuid 표) → 파괴 → Settle → spawn → 본문 → 그 인스턴스 행 다시 잇기·세션 표 다시 만들기, Tick·hook 안 불가, 인스턴스에 앵커·부착한 세션 추가 Actor 다시 붙이기, undo 기록 handle 무효 | 착수 때 |

PF6e3a 시험:

- `PrefabLayered_ArchetypeShape`(Prefab): 기준 + 추가 중첩 둘(같은 prefab 두 번 — 경로로 갈림) → 노드 수·경로 머리·`NodeEntity`·경로 transform·`Asset()`/`ResolvedRevision()` = 기준·`LayeredNested()`, 계약 위반(수 다름·에셋 다름·Cooked 원형) `InvalidArgument`.
- `PrefabLayered_SpawnMatchesExpansion`(Prefab): 층 몫 값·삭제·주 층 → 층 노드 `SoftEntityId`·강한 참조가 있는 variant 집합 S로, 층 원형 + S 추적 spawn과 그 variant의 게임 펼침(`GetPrefabArchetype`) spawn이 같은 노드 값·Entity·월드 행렬을 낸다.
- `PrefabSpawn_LayeredArchetypeContract`(Prefab): 층 원형에 overrides 없음·NestedInstance 목록 다름·추적 아님·Cooked 구성 → `InvalidArgument`, 평범한 원형 + NestedInstance → `Unsupported`(그대로).
- `PrefabEditing_VariantAddedNestedRoundTrip`: 손으로 만든 variant 집합(추가 중첩 G + 층 노드 값·층 노드 삭제 + 기준 노드 `SoftEntityId` → G Actor) 저장 → 열기 → 층 Actor Entity `Derive(V, Derive(G, X))`·값·G transform 월드 행렬·진단 없음 → 그대로 다시 저장하면 같은 칸 → 층 노드 값 하나 더 → 경로 `[G, …]` 값 항목, 다시 열면 두 값.
- `PrefabEditing_NestedAddedNestedRoundTrip`: 바깥 본문 + 중첩 N(overrides에 추가 중첩 G) + 본문 → `[N, G, X]` 행·`SoftEntityId` → 열기 → 행 대상·Entity가 맞고 다시 저장하면 같은 칸.
- `PrefabEditing_RevertLayerNode`: 층 노드 값을 G 원형 값으로 되돌리면 다음 저장에서 그 항목이 빠진다. `FindPrefabNode`가 층 노드를 찾고 G 자체는 `NotFound`.
- `PrefabEditing_CollectLayeredContract`: 층 원형 인스턴스 수집에 spawned 없음·목록 다름, 평범한 원형에 NestedInstance spawned → `InvalidArgument`.
- `PrefabEditing_OpenRejectsUnsupportedComposition`은 NestedInstance 몫을 빼고 `PlacePrefabArchetype` 펼친 원형 거부만 남긴다.
- 개정 38 추가(15.29.16 R5):
  - `PrefabLayered_SpawnMatchesExpansion`에 G prefab = 기준 prefab 경우(항목 하나, 주 층 X와 층 `Derive(G, X)` 공존 — payload X → 기준 노드, `Derive(G, X)` → 층 노드가 두 길에서 같음), 층 노드에 붙은 추가 Object.
  - `PrefabLayered_ArchetypeShape`에 G가 구성 prefab(경로 `[G, M, …]`)·깊이 경계(1 + G 높이 = 한도 통과, + 1 `PrefabDepthExceeded`), 캐시 Insert·lease spawn 거부, 실패 진단 asset이 기준.
  - `PrefabSpawn_LayeredArchetypeContract`는 transform만 다름·prefab만 다름·순서 다름을 따로 본다.
  - `PrefabEditing_VariantAddedNestedRoundTrip`에 섞인 추가 노드 순서(첫 다시 저장만 revision 바뀜, 그 뒤 안정·내용 같음), 층 노드에 붙은 추가 Object 왕복, G prefab에서 층 노드를 지운 뒤 다시 열면 그 노드를 가리키던 값이 비고 진단.
  - `PrefabEditing_OpenLayeredFailureCleansUp`: G 패키지 없음 → 앞서 spawn한 중첩 파괴 대기·out 빔.
  - `PrefabEditing_UndoLayeredPlacement`: 층 인스턴스를 Capture → 파괴 → Settle → `SpawnPrefabPlacement`(Editor)로 되살리면 같은 노드·값, Cooked 구성은 `Unsupported`.
  - `PrefabEditing_LevelSaveRejectsNestedInstance`: NestedInstance 배치 기록이 있는 레벨 저장 거부.
  - `PrefabEditing_SaveWarnsUntrackedInstances`: 세션 밖 추적 인스턴스 Warning.

#### 15.29.16 PF6e3 상세 교차검증 반영(개정 38)

- 필수 하나(M1): 펼치기 순서는 `RemapAddedLayers` → `ApplyBundles`라 층 원형 spawn과 같은 순서다 — "펼치기는 층 지역 값 X도 받는다"는 틀렸다(두 길 모두 X를 따로 받지 않는다). spawn 넷째 항목을 고쳤다.
- 권장 다섯:
  - R1: `SpawnPrefabPlacement`가 Editor 구성 추적 spawn이면 층 원형을 만든다(undo·sync·복사·중첩 열기가 한 곳), 레벨 저장은 NestedInstance 배치 기록을 거부(P6-D8 유지).
  - R2: 인스턴스 원형은 늘 `record->archetype`(다시 찾지 않음), 층 원형의 캐시 Insert·lease spawn 거부.
  - R3: 가상 뿌리 id를 진단에서 기준 에셋으로 바꾸고 실패 Error 로그.
  - R4: PF6e3b 다시 spawn 전제(Settle·다시 잇기)를 표에 적고, 세션 밖 추적 인스턴스 저장 Warning을 PF6e3a에 넣었다.
  - R5: 시험 여덟 갈래를 더했다.
- 사소 여섯: 같은 AssetId nested는 같은 원형·names는 같은 공급 pool(S1), 수집 순서 문구(S2), 다시 붙이기는 Finish가 기준 값으로 만들어 원형 접근자에 가상 값이 남지 않음(S3), 모호성 검사는 경로 머리 일치만 뺌(S4), 중첩 열기 clearUnmatched 그대로(S5), 펼치기의 바깥 묶음 겹침 검사(`CheckFrameCollision`)는 편집 열기·저장 걷기에 없다 — 층이 생겨 후보(`Derive(G, X)`)가 늘지만 파생 해시라 겹칠 일이 거의 없어 기존 한계로 남긴다(S6).

#### 15.29.17 PF6e3a 구현 기록(개정 39)

15.29.15·15.29.16을 그대로 구현했다. 명세와 달라졌거나 명세에 없던 것:

- **층 원형 공용 부품 자리**: ~~PrefabEditor Private~~ → `Prefab/PrefabLevelPlacements.h`의 `MakePlacementLayeredArchetype(placements, base, set, failure)`다. `SpawnPrefabPlacement`가 런타임 함수라 편집기 모듈을 부를 수 없다. Editor 구성 `PrefabWorld`가 아니면 `Unsupported`, 각 NestedInstance prefab을 `placements.Archetypes().resolve`로 얻고(공급 계약 — null 아님·`Asset()` = 요청, 어기면 `InvalidArgument`와 Error 로그) World 레지스트리의 Types·Names로 `MakePrefabLayeredArchetype`을 부른다. 열기의 variant 길도 같은 부품이다.
- **목록 대조 함수**: spawn·수집이 같은 판정을 쓰도록 `MatchPrefabLayeredNested(layered, set, reason)`(`Prefab/PrefabResolve.h`)를 공개했다. 주소 표 길이, NestedInstance 상대 순서·NodeGuid·prefab, transform 성분 정확 일치(층 표가 집합 값을 그대로 복사했다), 수 많음·적음을 본다. Object 추가 노드와 섞인 순서는 받는다.
- **깊이 검사**: 펼치기 깊이 오류가 층에서 늘 걸리지는 않아(G 원형은 캐시 항목이라 펼치기가 그 아래로 내려가지 않는다) `MakePrefabLayeredArchetype`이 G마다 `1 + MaxNestingHeight() > MaxPrefabNestingDepth`를 먼저 보고 `CapacityExceeded`·`PrefabDepthExceeded`(진단 asset = 기준)와 Error 로그를 낸다.
- **lease spawn 거부**: 따로 검사를 두지 않았다. lease 길은 캐시에서만 원형을 얻고 캐시 `Insert`가 층 원형을 거부하므로 구조상 층 원형이 lease로 갈 수 없다(시험은 Insert 거부와 `cache.Size() == 0`).
- **놓기 거부**: `PlacePrefabArchetype`(추적 아닌 편집 놓기)은 층 원형을 `InvalidArgument`·`PrefabOverridePathInvalid`와 Error 로그로 거부한다(spawn 계약 "추적만"을 놓기 입구에서 먼저 본다).
- **수집**: `CollectPrefabOverrides`는 원형 노드 주소 뒤에 spawned의 NestedInstance를 먼저 내고(주소·추가 노드·null handle·빈 TypeLease), 추가 루트 걷기와 기록 걷기가 null handle을 건너뛴다.
- **레벨 저장 거부**: `PrefabPlacementSync::Collect`가 Capture한 배치에 NestedInstance가 있으면 `InvalidArgument`와 Error 로그(`... a level placement cannot store; make a variant instead`)로 레벨 저장을 멈춘다.
- **저장 경고**: `SavePrefab`이 중첩 Capture 뒤 그 Level(variant 인스턴스 또는 첫 중첩의 Level)의 추적 인스턴스 가운데 입력 nested·variant에 없는 것마다 Warning(`... the editing session does not track it, so it is not saved`)을 남긴다.
- **undo Cooked**: 편집기 시험 장면은 늘 Editor 구성이라 `SpawnPrefabPlacement`의 Cooked 몫(평범한 원형 + NestedInstance → `Unsupported`)은 Prefab 시험 `PrefabSpawn_LayeredArchetypeContract`의 평범한 원형 몫이 덮는다.
- **시험 이름**: `PrefabEditing_OpenRejectsUnsupportedComposition`은 `PrefabEditing_OpenHandMadeAddedNested`(손으로 만든 추가 중첩이 층으로 열리고 놓기는 거부)로 바꿨다. 섞인 순서·붙인 Object는 `PrefabEditing_VariantAddedNestedOrderAndAttached`, G에서 층 노드를 지운 뒤 열기는 `PrefabEditing_VariantLayerNodeRemovedUpstream`으로 따로 뒀다. 열기 시험 공용 도우미는 `PrefabOpenTestScene.h`로 옮겼다(`PrefabOpenTests.cpp`·`PrefabLayeredOpenTests.cpp`가 함께 쓴다). Prefab 시험은 `PrefabLayeredTests.cpp`다.
- **확인한 사실**: 층 원형 spawn에서 지운 층 노드를 가리키는 `SoftEntityId`는 비워진다(`PrefabLayered_SpawnMatchesExpansion`이 게임 펼침과 같음을 단언).
- 검증: EngineTests Debug, `--filter Prefab` 271개·`--filter World` 375개 통과.
