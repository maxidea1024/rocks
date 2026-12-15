# prefab 설계 — PF7d Make variant 구현 명세

[목차](README.ko.md)

[20-Pf7c3Inner](20-Pf7c3Inner.ko.md)의 계속이다(16.30절부터). 개정 기록은 16장 머리 기준일에 이어 쓴다.

### 16.30 PF7d Make variant 구현 전 확인(개정 121)

P7-D8(16.4절), 3.13절 Make variant, 16.8절 PF7d 메모를 구현 단위로 정한다. 입력은 PF7c까지의 `PlanPrefabApply`·`ClosePrefabApplySelection`·`SplitPrefabApplyLayers`·열기 apply 입력·Apply 저장 부품, PF7a2 전파 부품, 16.28.7절 흡수 규칙이다. 편집기 명령은 Unity "Create Prefab Variant"(인스턴스 root를 variant로 저장하고 인스턴스를 그 variant에 다시 잇는 `PrefabUtility.SaveAsPrefabAssetAndConnect`)와 같은 결과다.

#### 16.30.1 결정

권장안으로 정했다.

- **D1 — Make variant는 새 V에 하는 Apply다**: V = {base = P, overrides = 옮길 항목}이다. P는 I 추적 항목의 asset이다(층 원형이면 그 기준 prefab). 옮길 항목은 I의 지금 집합 S를 **V 층 하나로** 분류한 plan에서 고른다. V는 P 주소 체계의 층 하나라 그 plan은 `variant` 참이고 CrossLayer가 없다. P가 variant이든 아니든 같다. 고르기는 Applicable 항목 가운데 닫힘이 비올림 항목을 끌지 않는 **가장 큰 닫힌 집합**이다(D2). 나머지 항목은 I에 남는다. 그 항목은 InstanceScope·Placement·Carried·External 항목과, 그것을 끌거나 그것에 끌리는 Applicable 항목이다. 남는 항목이 빈 경로 root transform(Placement)과 `EditScope = "Instance"` 값이면 P7-D8의 "남는 override는 `EditScope = "Instance"` 항목뿐"과 같다. 나머지 분류는 Apply와 같은 까닭으로 남는다. 고아·검토 항목은 V에 옮길 수 없고, 레벨 밖 SoftEntityId는 prefab에 담을 수 없다. 추가 노드의 필드 값은 값 항목이 아니라 그 추가 record 안에 있다. 그래서 추가 Actor X의 SoftEntityId가 레벨 밖을 가리키면 X 자신이 External이다(개정 122).
- **D2 — 가장 큰 닫힌 집합**: 닫힘(`ClosePrefabApplySelection`의 끌기 관계 — 추가 조상·자손, 값·key와 그 추가 노드, 참조 링크, 추가 중첩 G 층 항목 → G)은 합집합에 닫혀 있다. 그래서 Applicable 집합 안의 가장 큰 닫힌 부분집합이 하나 있고, 그것은 "닫힘이 Applicable 밖을 끌지 않는 항목"의 모임이다. 계산은 반대 방향 고정점이다. 남는 집합 T를 비올림 항목으로 시작한다. 항목 e가 T의 항목을 끌면 e도 T에 넣는다. 이것을 바뀌지 않을 때까지 되풀이한다. 끌기 관계 가운데 추가 조상·자손과 값·key ↔ 추가 노드는 양방향이라 T도 양쪽으로 넓힌다. 한방향 관계는 둘이다. G 층 항목 → G는 "G가 T면 G 층 항목도 T"가 되고, 링크 from → 추가 항목은 "추가 항목이 T면 from도 T"가 된다. 새 공개 함수 `ClosePrefabVariantSelection(plan, moved, issues)`가 이것을 한다. 닫힘이 붙잡은 Applicable 항목마다 `PrefabApplySkipped`(Info)를 낸다. 분류로 남는 항목은 진단하지 않는다(분류 표가 까닭이다).
- **D3 — V는 호출자가 만든 빈 prefab이다**: 편집기가 `set.Create(path, PrefabAsset, V)`로 패키지를 만들고 넘긴다. Make variant는 다른 prefab을 덮지 않는다. 대표 `PrefabAsset`가 빈 구성이 아니면 거부한다(본문 byte·nodeInfo·nested·crossReferences·base·overrides 가운데 하나라도 있거나 objectCount가 0이 아님 — InvalidArgument, Error 로그). V가 P이거나 0이어도 거부한다. 빈 패키지 만들기의 undo는 편집기 몫이다.
- **D4 — V 저장은 Apply 열기 길이다**: `PrefabEditOpenInput`에 `variantBase`를 더한다. 0이 아니면 저장물이 빈 구성이어야 하고(D3과 같은 검사), 그 prefab을 기준으로 한 빈 variant로 연다(`copied.base = variantBase` 뒤 variant 길). apply 입력(V 층 하나)은 빈 집합에 병합되고 `SavePrefab`이 variant 저장으로 V를 쓴다(base = 편집 인스턴스 원형 에셋 P). Apply의 저장 한 번 부품(저장 전 revision·열기·Settle·저장·닫기 — 지금 `FinishSaveOne`)을 private 공용 부품으로 옮겨 Apply와 Make variant가 같이 쓴다.
- **D5 — I는 V로 다시 spawn한다(제자리 아님)**: 전파 부품에 다른 prefab으로 옮기는 길(retarget)을 더한다. 키 비교는 하지 않는다. S를 Capture하고, 다음 기록을 S로 하되 prefab만 V로 바꾼다. 그 기록으로 V를 해석해 다시 spawn한다(본문 행 다시 잇기·실패면 S로 되돌림 — 전파와 같은 부품). 제자리 갱신은 쓰지 않는다(P7-D8 "다시 spawn한다" — 추적 항목의 prefab이 바뀐다).
  - 옮긴 추가 노드는 흡수 규칙(16.28.7절 — 후보 찾기는 16.30.6절 M1로 넓혔다)으로 V 노드가 되고 Entity가 같다. 본문 층·variant는 `Derive(I, X)` = `Derive(I, AddressEntity([], X))`이다. 부모가 중첩 노드여도 V 원형에서 X는 빈 경로다(펼치기가 묶음 주 경로에 낸다).
  - 옮긴 추가 중첩 G는 추가 중첩 흡수(`RebaseAbsorbedLayers`)가 V 해석으로 판정한다. 다음 기록은 G 없이 다시 모은다.
  - 옮긴 값은 V 값과 같아 다음 수집에서 빠진다. 그래서 다음 기록은 S이고, 다음 Capture(레벨 저장 sync 등)가 남는 항목 R로 줄인다. Apply 전파와 같다.
  - 세션에서 새로 더한 Actor(fill `addedRoots`)는 다시 spawn 뒤 `Derive(I, X)`가 된다(16.8절 메모 — 전파와 같은 경고).
- **D6 — 대상**: 레벨 배치 인스턴스(sync 필요)와 세션 중첩 인스턴스(`Nested()` 원소)다. 세션의 variant 편집 인스턴스(`Variant()`)는 거부한다(InvalidArgument). 그 인스턴스는 편집 중인 prefab 자신이고 배치가 아니다. 세션 중첩이면 세션 hook이 `Nested()[k]`를 새 id로 바꾸고, 다음 세션 저장이 중첩 prefab을 V로 쓴다.
- **D7 — 낡은 I는 거부한다**: I가 지금 공급 원형과 다르면(전파 키 판정 `PrefabInstanceArchetypeChanged`) InvalidArgument다(Error 로그 — 먼저 전파). V의 집합은 I 추적 원형 주소로 만드는데, V를 열면 지금 P로 펼치기 때문이다.
- **D8 — 명시 표지**: V 저장이 메모리를 바꾸고 I가 V로 다시 spawn됐으면 옮긴 항목의 명시 표지를 지운다(Apply 10단계와 같은 규칙 — plan 집합 주소).
- **D9 — undo**: 결과 `rebased.before`(P 원형·S)로 되돌린다. 그래서 `RespawnPrefabPlacementInstance`·`RespawnPrefabEditInstance`가 다른 prefab의 state를 받는다.
  - state 검사는 "같은 instanceGuid, `state.archetype->Asset()` = `state.placement.prefab`, Editor 구성, 층 목록 일치"가 된다.
  - 세션은 prefab이 바뀔 때 `Nested()` 원소만 받는다. 순환 검사(`CheckCycle` — 뿌리 = 세션 asset, 중첩 배치 하나)를 거치고, 입력 `set`이 필요하다.
  - V 패키지 되돌리기는 편집기가 `save.previousRevision`으로 한다. 순서는 I 되돌리기(before) → V 패키지 되돌리기다. V를 먼저 지우면 I가 공급을 잃은 채 되돌리기를 받는다.
- **D10 — 옮길 항목이 없어도 V를 만든다**: override 없는 빈 variant다(Unity도 override 없는 인스턴스에서 variant를 만든다).

#### 16.30.2 API

```cpp
// PrefabEditor/PrefabMakeVariant.h
struct PrefabMakeVariantInput {
    PrefabLevelPlacements* source = nullptr;      // I가 사는 편집 World
    PrefabPlacementSync* sync = nullptr;          // 레벨 인스턴스면 필수(source의 sync)
    Span<PrefabEditSession* const> sessions{};    // 원 World의 열린 세션(세션 인스턴스·열린 편집기)
    PrefabSessionInputs sessionInputs;            // 세션 인스턴스 fill(없으면 guids만)
    PrefabInstanceId instance;
    AssetId variant{};                            // V — 호출자가 만든 빈 prefab
    Span<const AssetId> openAssets{};             // 편집기가 연 prefab 편집기
    PrefabLevelPlacements* scratch = nullptr;     // 적용 전용 편집 World(source와 다름)
    ObjectHandle scratchLevel;
    EditorPackageSet* set = nullptr;
    const AssetDatabaseLock* lock = nullptr;
    PrefabExplicitOverrides* explicitOverrides = nullptr;  // fill이 주는 표지와 같은 객체
    PrefabRebaseOptions rebase;                   // respawnOnly는 늘 참으로 본다
};

struct PrefabMakeVariantResult {
    explicit PrefabMakeVariantResult(Allocator& allocator) noexcept;
    PrefabApplySave save;            // V 저장(asset = V)
    uint32 moved = 0;                // V로 옮긴 항목 수
    uint32 kept = 0;                 // I에 남긴 항목 수
    Array<PrefabOverrideIssue> issues;   // 분류·고르기·나누기·열기 진단
    PrefabRebaseResult rebased;      // I를 V로 다시 spawn한 결과(before = undo 입력)
    PrefabInstanceId current;        // 끝난 뒤 I의 id
};

Result<void> MakePrefabVariant(Allocator& allocator, const PrefabMakeVariantInput& input,
                               PrefabMakeVariantResult& out, AssetDiagnostic* failure = nullptr);

// PrefabEditor/PrefabApplyPlan.h
Result<void> ClosePrefabVariantSelection(const PrefabApplyPlan& plan,
                                         Array<PrefabOverrideEntryRef>& moved,
                                         Array<PrefabOverrideIssue>* issues = nullptr);

// PrefabEditor/PrefabEditSession.h — PrefabEditOpenInput
AssetId variantBase{};   // 0이 아니면 빈 prefab을 이 prefab의 빈 variant로 연다
```

`PlanPrefabApply`의 `variant` 입력 설명을 넓힌다. 그 입력은 "S를 variant 층 하나로 분류하는지"다. Make variant는 P가 무엇이든 참으로 부르고 `archetypes`를 주지 않는다(목표 표가 P 하나뿐이라 `VariantBase` 대조가 없다).

#### 16.30.3 순서

1. **입력 검사**(아무것도 바꾸지 않는다):
   - 필수 칸이 있고, scratch ≠ source이며, 세 쪽이 같은 Name pool이다.
   - 두 World가 편집 World이고 편집기 구성이다.
   - sync가 source의 것이고, null 세션이 없다.
   - I가 추적 인스턴스다(없으면 StaleHandle).
   - I가 레벨 인스턴스면 sync가 있고, 세션 원소면 `Nested()` 원소다.
   - V가 0이 아니고 V ≠ P다.
   - 어긋나면 InvalidArgument다(Error 로그).
2. **V 열린 편집기 거부**: openAssets·세션 `Asset()`에 V가 있으면 Unsupported다.
3. **V 빈 prefab 검사**(D3 — 패키지를 열 수 있으면 연다): 대표 객체가 PrefabAsset이 아니면 TypeMismatch, 빈 구성이 아니면 InvalidArgument다.
4. **낡은 I 거부**(D7).
5. **fill과 plan**:
   - fill은 레벨이면 `sync.FillCaptureInput`, 세션이면 `sessionInputs.fill`(없으면 guids만)이다.
   - fill의 `explicitOverrides`는 input의 것과 같아야 한다(InvalidArgument).
   - plan은 `PlanPrefabApply`에 `{capture, variant 참, archetypes 없음}`을 넣어 만든다.
6. **고르기·나누기**: `ClosePrefabVariantSelection` → `SplitPrefabApplyLayers`(I 추적 원형 — variant라 층 하나)를 거친다. `moved`·`kept`를 센다.
7. **V 저장**(공용 저장 부품, `variantBase = P`): 저장 전 revision → 적용 World 열기 → Settle → `SavePrefab` → 닫기.
8. **retarget**: 저장이 메모리를 바꿨으면(`written`) I를 V로 다시 spawn한다(D5). 바꾸지 않았으면 여기서 저장 오류로 끝난다. I와 모든 prefab은 그대로다.
9. **명시 표지**(D8).

**오류 순서**: 저장 오류(디스크 실패 — 메모리 V가 새 값이라 retarget은 했다) → retarget 오류 → 닫기 오류다. failure 진단은 돌려준 오류의 것이다(저장 오류를 돌려줄 때 retarget 진단은 `rebased` 원소에만 남는다 — Apply와 같다). retarget이 파괴 뒤 실패하면 전파 부품 규칙이다. 다음 spawn이 실패하면 S(P)로 되돌린 뒤 그 오류를 낸다. 잃으면 레벨 인스턴스는 다음 기록(prefab V)을 `KeepPlacement`로 보관한다(16.30.6절 R1).

#### 16.30.4 구현 단위

- `PrefabApplyFinish.h/.cpp`(private, `prefab_editor_detail`): 저장 한 번 부품을 옮긴다.
  - `struct PrefabApplySaveContext {scratch, scratchLevel, set, lock}`
  - `SavePrefabApplyLayers(allocator, context, asset, variantBase, layers, issues, save, failure)`
  - `ClearPrefabApplyMarks(set, closed, marks)`
  - `ReadPrefabContentRevision(set, asset, failure)`
  - 편집 World 판정
  - Apply는 이 부품을 부르게 바꾼다(동작 같음).
- `PrefabRebase.cpp`: `RebaseStaged::retarget`을 둔다.
  - `StageRebase`가 흡수 판정·다음 기록 prefab·해석을 retarget 에셋으로 한다.
  - retarget이면 `RebaseInPlace`를 건너뛴다.
  - private 헤더 `PrefabRebaseRetarget.h`에 `RetargetPrefabInstance(placements, session, instance, capture, next, options, out, failure)`를 둔다(레벨이면 session null).
  - `RespawnStateMatches`를 D9로 넓힌다.
- `PrefabNestedEdit.cpp` `RespawnPrefabEditInstance`: D9(세션 — 다른 prefab은 `Nested()` 원소만, `CheckCycle`, set 필요).
- `PrefabEditSession.cpp`: `variantBase` 열기(D4). 빈 구성 검사는 공용 함수 하나(`IsEmptyPrefabComposition(const PrefabArchetypeInput&)` — private)로 Make variant 3단계와 같이 쓴다.
- `PrefabApplyPlan.cpp`: `ClosePrefabVariantSelection`. G 층 표(`nestedPull`)는 두 닫힘의 공용 helper로 뺀다.
- `PrefabMakeVariant.h/.cpp`: 위 순서.

#### 16.30.5 시험(`PrefabMakeVariantTests.cpp`, 닫기는 `PrefabApplyPlanTests.cpp`)

- `PrefabMakeVariant_MovesValues`: 값 override가 V overrides로 간다. V base = P이고, I는 V 인스턴스다. 다음 Capture에 값 항목이 없고, 살아 있는 값과 Entity가 같다.
- `PrefabMakeVariant_KeepsInstanceScope`: `EditScope = "Instance"` 값은 I에 남고 V에 없다.
- `PrefabMakeVariant_KeepsPlacement`: 빈 경로 root transform은 I에 남는다(V는 원점을 담지 않는다).
- `PrefabMakeVariant_KeepsExternal`: 레벨 Actor를 가리키는 SoftEntityId 값은 I에 남는다.
- `PrefabMakeVariant_AddedActorKeepsEntity`: 기록된 추가 Actor X는 V 추가 노드가 된다. I의 X Entity가 같고, 레벨의 SoftEntityId가 그대로 풀린다. 다음 Capture에 추가 항목이 없다.
- `PrefabMakeVariant_SessionAddedActorDerived`: fill `addedRoots` Actor는 V 추가 노드가 되고, 다시 spawn 뒤 `Derive(I, X)`다.
- `PrefabMakeVariant_AddedNestedMoves`: I 추가 중첩 G는 V의 추가 중첩이 된다. I는 층 원형이 아니고, G 노드 Entity가 같다.
- `PrefabMakeVariant_HeldBackAddedFamily`: External 추가 노드와 그 자식·그것을 가리키는 값은 I에 남는다(닫힘). 나머지는 간다.
- `PrefabMakeVariant_NoOverridesMakesEmptyVariant`: 빈 S면 빈 V를 만들고 I는 V 인스턴스다.
- `PrefabMakeVariant_VariantOfVariant`: P가 variant여도 V base = P다.
- `PrefabMakeVariant_SessionNested`: 세션 중첩 인스턴스는 V로 바뀐다. `Nested()[k]`가 새 id이고, 세션 저장이 중첩 prefab V를 쓴다.
- `PrefabMakeVariant_ClearsMarks`: 옮긴 단위의 명시 표지는 지워지고 InstanceScope 표지는 남는다.
- `PrefabMakeVariant_UndoRestores`: `RespawnPrefabPlacementInstance(current, before)`로 I가 P와 S로 돌아간다. 세션판은 `RespawnPrefabEditInstance`다.
- `PrefabMakeVariant_LevelSaveWritesVariant`: 레벨 저장 sync 기록의 prefab이 V이고 overrides는 남는 항목뿐이다.
- `PrefabMakeVariant_RejectsInput`: V 0·V = P·V가 빈 prefab 아님·V 열린 편집기·세션 `Variant()`·sync 없는 레벨 인스턴스·낡은 I를 거부한다. 모두 상태 불변이다(V 패키지 그대로, I id 그대로).
- `PrefabMakeVariant_OpenFailureLeavesState`: V 열기 실패(scratch에 같은 Entity Actor)면 V·I가 그대로다.
- `PrefabApplyPlan_VariantSelectionHoldsBack`: `ClosePrefabVariantSelection` 단위 시험이다. External 추가 노드의 조상·자손·값·링크 from이 남고, G가 남으면 G 층 항목도 남는다. 붙잡힌 Applicable 항목마다 Skipped 진단이 하나다.
- `PrefabRespawnState_OtherPrefab`: 레벨 state가 다른 prefab이어도 받는다(자기 일관). 어긋난 state(원형 ≠ 기록 prefab)는 거부한다. 세션 `Variant()`는 다른 prefab을 거부한다.

#### 16.30.6 교차검증 반영(개정 121)

필수 1·권장 5·사소 3을 반영했다.

- **M1 — 중첩 노드 아래 추가 노드의 흡수 후보**: 펼치기는 묶음의 추가 노드를 부모 경로와 상관없이 그 묶음의 주 경로에 낸다(`PrefabExpand.cpp` `mainPath`). 그래서 I가 [N1] 노드 B 아래 더한 Component X는 V 원형에서 `([], X)`이고 Outer가 B다.
  - 흡수 후보는 부모 경로([N1])에서만 찾았다. 그래서 놓쳤고, 모호성 검사가 `PrefabDuplicateNodeGuid`로 거부해 retarget이 늘 실패했다.
  - PF7c Apply에도 같은 뿌리가 있었다. variant P Apply가 같은 길로 실패했다. 비variant P에서 두 단계 아래([N1, M1]) 부모의 추가 노드는 O_1 묶음 주 경로 [N1]에 나와 후보를 놓치고 X가 둘 생겼다.
  - 고침(Runtime 적용 부품): 흡수 후보를 부모 경로와 그 접두(깊은 것부터, 빈 경로까지)에서 NodeGuid X인 Object 노드로 넓힌다. Outer·타입 대조는 지금처럼 staged 객체로 한다(어긋나면 고아 — 조용하지 않다). NodeGuid는 무작위 발급이라 접두 frame 사이 겹침은 사실상 없다. 겹쳐 깊은 후보의 Outer가 어긋나면 고아 진단이다.
  - 펼치기 주소를 부모 경로로 바꾸는 길은 Entity가 `Derive(I, AddressEntity([N1], X))`로 바뀌어 D5와 맞지 않아 버렸다.
- **R1 — 잃음 보관**: retarget이면 `RebaseStaged::NextState()`가 늘 `next`(prefab V)다. 흡수가 없어도 같다. 흡수가 있으면 G 없이 다시 모은 `next`에도 prefab을 V로 바꾼다(다시 모으기는 record의 P로 쓴다 — 바꾸기는 두 갈래 뒤 한 번).
- **R2 — 빈 moved**: moved를 `ClosePrefabApplySelection` selection으로 다시 넘기지 않는다(빈 selection은 "Applicable 전부"다). Split은 빈 closed로 부른다(빈 본문 층). S가 비지 않았는데 모두 붙잡혀 moved가 비어도 빈 V를 만들고, 붙잡힌 Applicable 항목마다 Skipped 진단이다.
- **R3 — 두 닫힘의 일치**: `ClosePrefabVariantSelection`은 moved가 비지 않으면 끝에 `ClosePrefabApplySelection(plan, moved)`이 moved 그대로인지 본다. 어긋나면 Error 로그와 InvalidArgument다(계약 검사 — 두 끌기 관계가 갈리지 않게). G 층 표는 공용 helper다.
- **R4 — undo 순서와 범위**: D9에 순서를 적었다. `RespawnStateMatches` 주석에 "다른 prefab state는 레벨 인스턴스 또는 세션 `Nested()` 원소"를 둔다.
- **R5 — 다시 Capture 전제**: 5단계 plan의 S와 8단계 retarget이 다시 모은 S가 같다는 전제다. 5–8 사이에 source World는 바뀌지 않는다(적용 World와 패키지 V만 바뀐다). 그래도 retarget 전에 같은 fill로 다시 모아 `HashPrefabOverrideSet`을 plan.set과 대조한다(다르면 Error 로그와 InvalidArgument — 표지 열쇠와 moved가 어긋나기 때문이다). 저장 뒤라 V는 남는다. 이 실패는 계약 위반이라 시험하지 않는다.
- **S1**: 옮긴 공용 부품은 `prefab_editor_detail`의 고유 이름(`SavePrefabApplyLayers`·`ClearPrefabApplyMarks`·`IsPrefabApplyEditorWorld`·`IsPrefabEditorOpen`·`ReadPrefabContentRevision`), 그 파일 익명 helper는 `Save` 접두다.
- **S2**: `moved`·`kept`는 네 종류(값·key·추가·삭제) 항목 수의 합이다(교차 참조 행은 세지 않는다). moved + kept = S 항목 수다.
- **S3**: 오류 순서 문장에 failure 진단 보존을 적었다.

시험 더하기(16.30.5절에 이어):

- `PrefabMakeVariant_AddedUnderNestedNode`: 비variant P의 중첩 노드 아래 추가 Component가 V로 간다. Entity가 같고 다음 Capture에 추가 항목이 없다.
- `PrefabMakeVariant_AddedUnderLayerNode`: I 추가 중첩 G 층 노드 아래 추가 노드가 G와 함께 V로 간다.
- `PrefabApply_AddedUnderDeepNestedAbsorbed`: 두 단계 중첩 부모 추가 노드의 Apply가 흡수된다(X 하나).
- `PrefabMakeVariant_MovesKeysAndRemoved`: key override와 삭제 항목이 V로 간다. I의 삭제는 목적 달성으로 빠진다.
- `PrefabMakeVariant_NestedValueKeepsEntity`: 비variant P 중첩 노드의 값이 V로 가고 Entity가 같다.
- `PrefabMakeVariant_KeepsCarried`: 고아 항목은 I에 남는다.
- `PrefabMakeVariant_DiskFailureRetargets`: 디스크 저장 실패(written && !saved)여도 retarget하고 저장 오류를 돌려준다.
- `PrefabMakeVariant_RespawnCollisionLoses`: retarget 다음 spawn이 Entity 충돌로 실패하면 되돌림도 같은 Entity라 실패해 잃음이다. 오류는 AlreadyExists, V는 저장돼 남고, 보관 기록은 prefab V다(16.30.7절).
- G가 붙잡히는 경우(G 층 항목도 남음)는 `PrefabApplyPlan_VariantSelectionHoldsBack` 합성 plan으로 본다(16.30.7절).
- `PrefabMakeVariant_AllHeldBack`: 모두 붙잡혀 moved가 비면 빈 V를 만들고 Skipped 진단이 나온다.

#### 16.30.7 구현 메모(개정 122)

구현과 시험을 끝냈다(Prefab 시험 533개 통과). 구현 중 고친 것과 교차검증(필수 0·권장 4·사소 4) 반영이다.

- **새 variant 열기의 구성 검사**: `set.Create`만 한 빈 prefab은 저장 구성 규칙("기준이 없으면 본문 또는 중첩")을 지나지 못한다. 그래서 열기의 `ValidatePrefabComposition(Loaded)`가 CorruptPackage로 거부했다.
  - `variantBase`가 없으면 예전처럼 검사한 뒤 복사한다.
  - 있으면 구성 검사 대신 `IsEmptyPrefabAsset`(구성 검사가 보는 칸 전부 — 경로만 있는 base 참조·overrides·objectCount·본문 참조·nodeInfo·bodyTypes·bodySubobjects·nested·crossReferences)과 `variantBase ≠ asset`을 본다. 저장은 `ValidatePrefabComposition(Caller)`로 최종 구성을 다시 본다.
  - 열기의 구성 검사 실패는 이제 Error 로그를 남긴다(전에는 조용했다).
  - Make variant 3단계도 같은 판정 `IsEmptyPrefabPackage`를 쓴다(대표가 PrefabAsset이 아니면 TypeMismatch).
- **시험 장면**: Apply 시험 장면을 `PrefabAppliedTestScene.h`로 옮겨 Make variant 시험과 함께 쓴다(`Build`에 배치 집합 인자).
- **시험이 스펙과 달라진 점**:
  - 추가 X의 필드는 record 안이라(D1) 붙잡힌 가족 시험은 kept 3·Skipped 2다. 모두 붙잡힘 시험은 X 아래 Component를 둬 Applicable 항목을 만든다.
  - 다시 spawn 실패 되돌림은 Entity 충돌로 만들 수 없다. V 원형 spawn과 S 되돌림이 같은 Entity를 쓰기 때문이다(D5). 그래서 잃음 시험으로 바꾸고 보관 기록 prefab이 V인지 본다(R1 고정). 되돌림 길은 전파 시험의 같은 `RespawnRebaseOne`이 본다.
  - 세션 `Variant()` 인스턴스의 기록 prefab은 기준 P라, 다른 prefab state 거부는 Duo state로 본다.
  - 열기 실패는 적용 World에 `DerivePrefabEntityId(PrefabVariantEditGuid(V), keeper)` Actor를 둬 만든다.
  - 더한 시험: `PrefabMakeVariant_RejectsSessionVariant`, `PrefabMakeVariant_OpenAsVariantRejected`, 입력 거부의 TypeMismatch, 세션 undo의 set 없음·순환(PrefabCycle) 거부.
- **남긴 것**:
  - 흡수 접두 탐색에서 짧은 접두의 같은 NodeGuid 노드가 Outer가 다르면 고아 진단(`PrefabOverrideOrphaned`)이다. NodeGuid는 무작위 발급이라 사실상 겹치지 않고, 전에는 조용히 새로 만들었으니 나빠지지 않았다. 계획 단계에서 원형 Outer로 후보를 고르는 길은 후속이다.
  - 편집 세션 열기의 패키지 읽기를 `CopyPrefabPackageInput`으로 합치는 정리는 후속이다.
  - `PrefabApplyLink::from`은 Value·Added만이다(구조체 주석의 계약). 두 닫힘의 `table()`은 그 계약에 기댄다.
  - 해시 대조 실패면 V는 저장됐고(`save.written`) I는 옮기지 않는다(`!rebased.rebased`). V 되돌리기는 편집기 몫이다(헤더 오류 설명).
