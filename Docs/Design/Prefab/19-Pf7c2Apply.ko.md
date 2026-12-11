# prefab 설계 — PF7c2 Apply 열기·마무리 구현 명세

[목차](README.ko.md)

[18-Pf7c1Plan](18-Pf7c1Plan.ko.md)의 계속이다(16.29.12절부터). 개정 기록은 16장 머리 기준일에 이어 쓴다.

#### 16.29.12 PF7c2 구현 전 확인(개정 31)

16.28.6절(열기 apply 입력)·16.28.8절(마무리)·16.29.2절 R2·R4·16.29.3절 S2를 구현 단위로 정한다. 입력은 16.29.11절 `PrefabApplyLayers`다.

**나누기**:

| 단계 | 내용 |
|---|---|
| PF7c2a | Runtime 놓기 override: `PlacePrefabArchetype`가 본문 층 집합·추가 노드 출력·추가 노드 referrer 행을 받는다 |
| PF7c2b | 열기 apply 입력: `PrefabEditOpenInput::apply` — 본문 놓기, 중첩 층 병합, 새 중첩 배치, variant 병합, 교차 고침 행 |
| PF7c2c | `ApplyPrefabInstance` 마무리: 열린 세션 거부, plan 다시 모아 대조, 저장·닫기·전파, 명시 열쇠 정리, 중첩 층 흡수의 같은 World SoftEntityId 고치기 |

PF7c2c의 세부(결과 칸·undo 재료·Entity 고치기 부품)는 PF7c2b 뒤 구현 전 확인에서 정한다. 이 절은 PF7c2a·b를 정하고 PF7c2c는 줄기만 둔다.

##### PF7c2a 놓기 override

- **입력**: `PlacePrefabArchetype`의 끝 인자들을 묶음 하나로 바꾼다(하위호환 없음).

  ```cpp
  struct PrefabPlaceOptions {
      const PrefabOverrideSet* overrides = nullptr;     // 본문 층 집합(원형 B 주소 체계)
      Array<PrefabOverrideIssue>* issues = nullptr;     // override 진단(SpawnPrefabParams::issues와 같다)
      Array<PrefabSpawnedNode>* added = nullptr;         // 추가 노드 출력(set.added 순서)
      const PrefabPlaceReferences* references = nullptr; // 행 채우기(15.29.10절)
  };
  Result<PrefabSpawnResult> PlacePrefabArchetype(PrefabWorld&, const SharedPtr<const PrefabArchetype>&,
                                                 ObjectHandle level, Span<ObjectHandle> nodes = {},
                                                 AssetDiagnostic* failure = nullptr,
                                                 const PrefabPlaceOptions* options = nullptr) noexcept;
  ```

- **override 적용**: `SpawnChunk`의 params 하나에 `overrides`·`issues`를 둔다. 적용 부품은 spawn과 같다(삭제·추가·흡수·Required). 놓기 Entity 규칙은 그대로다: root Entity는 실효 루트 주소 Entity이고, 추가 Actor는 빈 경로 주소 Entity = NodeGuid다(`DerivePrefabAddressEntity([], X) = X`). 추가 Actor `entityGuid`도 NodeGuid다.
  - 적용 부품의 skippedFlags는 spawn과 같은 `PrefabSpawnSkippedFlags`이고, 놓기 본문 load는 0이다. 일부러 다르다: 본문은 저장 값(복제 제외 필드 포함)을 되살리는 로드이고, 집합 S는 복제 제외 필드를 담지 않는다.
  - `added` 출력은 들어올 때 비우고 `set.added` 순서로 채운다(`SpawnPrefabArchetype`과 같다).
- **지운 노드 SoftEntityId**: 놓기는 다시 매기기를 하지 않는다(값이 이미 원형 Entity다). 그러나 집합이 지운 노드나 만들지 않은 추가 노드가 있으면, 그 Entity를 가리키는 SoftEntityId를 spawn처럼 비워야 한다. 비우지 않으면 인스턴스 화면에서 비어 있던 값이 P에 dangling으로 저장된다. 그래서 놓기도 그때 지우기 대응만 있는 다시 매기기(나머지 값은 그대로)를 돌린다. 진단은 spawn과 같다(`AddRemovedEntities`·`ReportClearedEntity`, 13.6.2절).
- **NestedInstance**: 놓기 집합에 NestedInstance 추가 항목이 있으면 지금처럼 `BuildOverridePlan`이 `Unsupported`·`PrefabOverridePathInvalid`로 거부한다(층 원형이 아닌 spawn과 같다). 새 중첩 배치는 열기가 따로 spawn한다(16.29.11절 나누기가 본문 집합에서 뺀다).
- **빈 본문**: 본문 없는 prefab(중첩만 — 노드 0)도 본문 층 집합이 최상위 추가 Actor를 더하면 놓는다. `SpawnChunk`의 "root 0개 `CorruptData`" 검사는 "실효 루트 0개"로 바꾼다. 빈 본문 원형의 해석과 Stage가 지금 되는지는 구현에서 확인하고, 안 되면 WorldBody·해석을 빈 본문을 받게 보강한다(우회하지 않는다).
- **nodes 출력**: 원형 노드 번호마다 handle이다. 집합이 지운 노드와 그 Outer 자손은 null이다(spawn과 같다).
- **행 referrer**: 실효 노드 번호(0부터)다. `nodeCount` 미만은 원형 노드이고, `nodeCount + k`는 `set.added[k]`다. `CheckPlaceRows`의 상한은 `nodeCount + added 수`다. 행 진단의 `node`는 원형 노드면 NodeInfo, 추가 노드면 그 NodeGuid다.
- **referrer가 null인 행**: 집합이 지운 노드(또는 고아라 만들지 않은 추가 노드)의 행이다. 대상을 찾기(resolve) 전에 건너뛴다. 원인 진단은 이미 있다(삭제는 사용자가 고른 것이고, 고아는 적용 부품이 `PrefabOverrideOrphaned`를 낸다). 건너뛴 수는 Debug 로그에 남긴다. 행 쓰기 `Prepare`가 모든 행을 Skip으로 잡으므로 건너뛰어도 안전하다.
- **정리**: 층 원형 거부 주석("편집 열기는 override가 없다")을 고친다.
- **오류**: 기존 오류에 더해 집합 계획 오류(`BuildOverridePlan`), 적용 오류(Required 등).
- **시험**(Prefab `PrefabPlaceOverrideTests.cpp`):
  - `PrefabPlace_AppliesOverrides`: 값·삭제·추가 Actor·추가 Component를 놓는다. 추가 Actor Entity = NodeGuid, 지운 노드 handle null, `added` 출력이 `set.added` 순서다.
  - `PrefabPlace_ClearsRemovedEntityRefs`: 지운 노드를 가리키던 SoftEntityId가 비고 진단이 난다.
  - `PrefabPlace_RowOnAddedReferrer`: 추가 Component referrer 행이 대상 객체를 가리킨다. 지운 노드 referrer 행은 resolve가 실패해도 건너뛰고 놓기가 성공한다.
  - `PrefabPlace_RejectsNestedInstance`, `PrefabPlace_AddedRequiredFails`.
  - `PrefabPlace_EmptyBodyAddsActor`: 노드 0 원형에 추가 Actor 하나를 놓는다.
- **구현 메모**(개정 114):
  - 빈 본문은 해석·Stage가 되지 않았다: graph 형식은 노드 0개를 담지 못해(`ReadGraphNodeTable`이 `nodeCount 0`을 `CorruptData`로 거부) 빈 본문은 byte가 없다. graph 형식을 바꾸지 않고 Prefab 층을 보강했다. `ResolvePrefabArchetype`은 byte 없는 본문(objectCount 0·노드 정보 없음)을 노드 0 원형으로 받는다. byte가 없는데 objectCount·노드 정보·본문 타입·subobject 표가 있으면 `CorruptData`·`PrefabNodeTableMismatch`다. `SpawnChunk`는 노드 0 원형이면 `BeginWorldBody` 없이 `OverrideApply::ApplyStaged(transaction, {})`로 추가 노드를 만들고(Required 검사 포함), 그 인스턴스의 Stage 자리는 null이라 Commit 뒤 마무리가 건너뛴다.
  - 시험 파일은 Prefab 모듈이 아니라 PrefabEditor `Tests/PrefabPlaceOverrideTests.cpp`에 둔다. variant 저장·열기 World 도구(`SaveScene`·`OpenWorld`·`PlaceVariantEdit`)가 PrefabEditor 시험에 있다.
  - 리뷰로 더한 시험: `PrefabPlace_AddedReferrerRowBound`(referrer 상한 경계와 추가 노드 행 진단의 node = 그 NodeGuid), `PrefabPlace_KeepsLiveEntityRefs`(삭제 없는 집합에서 남은 노드 SoftEntityId·Entity 보존). 빈 본문 해석 음성 사례는 `PrefabPlace_EmptyBodyAddsActor`에 있다. 지운 노드 Outer 자손 null과 PlaceBody 대응표(추가 Component NodeGuid 유지)는 PF7c2b `PrefabApplyOpen_BodyLayer`가 본다.

##### PF7c2b 열기 apply 입력

- **입력**: `PrefabEditOpenInput::apply`(`const PrefabApplyLayers*` — null이면 지금 열기와 같다).
- **입력 검사**(아무것도 spawn하기 전에):
  - `apply->variant`가 저장물 모양(`base` 있음)과 다르면 `InvalidArgument`다.
  - 비variant 층 머리 가운데 `nestedAdded`가 0인 것은 `copied.nested`의 `instanceGuid` 가운데 하나여야 한다. 아니면 `InvalidArgument`다.
  - `nestedAdded` 층 머리가 `copied.nested` instanceGuid와 같으면 `InvalidArgument`다(NodeGuid 유일 — 같은 인스턴스 수집은 그런 S를 내지 않는다).
  - variant면 층이 정확히 하나(head 빈 Guid)이고 `crossFixes`가 비어야 한다.
  - 층 목록 모양: 층이 없거나 `layers[0]`이 본문 층(head 빈 Guid·`nestedAdded` 0)이 아니거나, 나머지 층 head가 빈 Guid이거나 GuidLess 오름차순(겹침 없음)이 아니거나, 새 중첩 배치 층의 `prefab`이 비면 `InvalidArgument`다(개정 115).
  - 위반은 Error 로그와 `PrefabApplySkipped` 진단 없이 실패다(plan과 저장물이 어긋난 호출자 계약 위반).
- **새 중첩 배치 재료**(개정 115): `PrefabApplyLayer`에 `prefab`(AssetId)·`transform`을 더한다. 나누기가 새 중첩 배치 층(`nestedAdded` ≠ 0)이면 그 NestedInstance 항목의 값을 복사한다. 열기는 plan 없이 `PrefabApplyLayers`만 받으므로 `nestedAdded` 번호로 S를 읽을 수 없다. `nestedAdded`는 진단·추적용으로 남긴다.
- **병합 먼저**: 모든 병합(variant R, 중첩 R_i)과 층 원형 만들기를 어떤 spawn보다 먼저 끝낸다. 병합이 실패하면 World에 아무것도 남지 않는다. 새 중첩 배치의 원형 공급(`ResolvePrefabPlacement` — `baseRevision`을 얻는다), 본문 원형 B 해석, 본문 칸 검사, 행 목록 만들기(거르기·교차 고침 변환)도 같은 자리에서 spawn 전에 끝낸다(개정 115). 계약 위반이 중첩을 만든 뒤에 드러나 파괴 대기만 남기지 않게 한다.
- **variant**:
  - `layer`는 기준 원형 Q에 V의 추가 중첩과 S_V의 추가 중첩을 함께 붙인 층 원형이다. S_V는 인스턴스 I가 스스로 더한 중첩 G를 V 추가 항목으로 담고(16.29.11절), 그 G 층 노드 `([G], x)` 주소를 원형 칸으로 쓴다. 16.29.9절의 `MakePlacementLayeredArchetype(Q, V)`만으로는 이 노드가 `layer`에 없어 병합 계약 위반이다.
  - 그래서 V와 S_V의 NestedInstance 추가 항목만 담은 임시 집합(`archetypeNodes` 0)을 만들어 `MakePlacementLayeredArchetype`에 넘긴다. 둘 다 없으면 Q 그대로다.
  - `R = MergePrefabOverrideSets(types, layer, V, S_V)`. 그다음 `OpenVariant`가 V 대신 R로 spawn한다(R에 NestedInstance가 있으면 지금처럼 층 원형을 만든다).
  - 16.29.11절이 미룬 "V에 이미 있는 G를 S가 다시 담는 경우"는 생기지 않는다. V의 G는 P 원형에 펼친 노드(경로 머리)이고, 인스턴스의 추가 G가 주 층 경로 머리와 NodeGuid가 같으면 spawn 계획이 `PrefabDuplicateNodeGuid`로 거부한다(15.17절). 그래서 S_V의 G는 늘 V에 없는 NodeGuid다.
- **중첩 i**(기존 배치 N_i):
  - `layer_i`는 `placements.Archetypes().resolve(N_i.prefab)` 원형이고, O_i에 NestedInstance가 있으면 그 위 층 원형(`MakePlacementLayeredArchetype(·, O_i)`)이다.
  - `R_i = MergePrefabOverrideSets(types, layer_i, O_i, S_i)`. 배치 사본의 `overrides`를 R_i로 바꿔 `SpawnPrefabPlacement`한다.
  - 중첩 층 집합에는 NestedInstance가 없다(16.29.11절 — 늘 본문 층). 그래서 R_i의 층 원형은 O_i의 것과 같다.
- **새 중첩 배치**(`nestedAdded` ≠ 0, 비variant):
  - 배치 = {`instanceGuid` = G NodeGuid, `prefab`·`transform` = S 추가 항목 G의 값, `overrides` = 그 층 집합, `baseRevision` = 공급 원형의 revision(`SpawnPrefabPlacement`가 대조하는 값이라 `PrefabPlacementRevisionChanged` 경고가 나지 않는다)}.
  - 기존 중첩 다음에 head GuidLess 순으로 spawn하고 `Nested()`에 더한다. 저장은 instanceGuid 순으로 쓴다.
- **본문**:
  - 본문 원형 B는 지금처럼 해석한다. `PlacePrefabArchetype`에 `overrides` = 본문 층 집합(비면 null), `added` 출력, 행 = 저장물 `crossReferences` 뒤에 교차 고침 행을 붙인 목록을 넘긴다.
  - 교차 고침 → `PrefabCrossReference`: `referrer`는 본문 집합 번호 r을 실효 노드 번호로 바꾼 값이다(원형 칸이면 `B.FindNode(addresses[r-1])`, 추가 칸이면 `nodeCount + (r - archetypeNodes - 1)`). `path`·`target`은 그대로다. `weak`는 행에 칸이 없다(행 쓰기가 자리 스키마로 정한다).
  - 본문 집합 원형 칸(교차 고침 referrer든 항목 주소든)이 B에 없으면 계약 위반 `InvalidArgument`다. 본문 층 칸은 경로가 비고 A 본문 노드 = B 노드이며, 고아 칸은 나누기가 넣지 않는다(16.29.11절). 놓기의 `PrefabOverrideOrphaned` 진단까지 가지 않게 열기가 먼저 본다.
  - **저장 행 거르기**: 저장물 행 가운데 본문 집합이 덮는 자리의 행은 넘기지 않는다. 놓기는 집합을 Stage 안에서 먼저 적용하고 행을 그 뒤에 쓴다. 그래서 거르지 않으면 인스턴스에서 바꾼 참조(다른 본문 노드·null)를 옛 행이 다시 덮는다. 배열 통째 값이 길이를 바꾸면 옛 행의 원소 index가 범위를 벗어나 열기가 실패한다.
    - 거르는 조건: 행 referrer 노드가 본문 집합에서 지운 노드이거나, 그 노드 주소의 값 항목 경로(필드 Guid 열)와 행 경로의 필드 열이 접두로 겹친다(어느 쪽이든, 같음 포함).
    - 지운 노드의 Outer 자손이 referrer인 행은 거르지 않는다. 놓기에서 그 노드 handle이 null이라 대상을 찾기 전에 건너뛴다(PF7c2a).
    - 그 자리의 지금 참조가 중첩 노드면 교차 고침 행이 대신한다(교차 고침은 그 값 항목에서 나온다).
    - key 항목은 거르지 않는다. 행은 Map·Set 원소 안 자리를 담지 않는다(`IsPrefabCrossReferenceSlot`).
  - 행 대상은 지금 `ResolveRowTarget`이 찾는다. 경로 머리로 중첩 인스턴스(새 G 포함 — 본문보다 먼저 spawn한다)를 찾고, 나머지 경로·NodeGuid는 `FindPrefabNode`가 찾는다. `([h], X)`처럼 남은 경로가 빈 추가 노드는 그 기록의 `added`로 찾는다.
  - 세션 대응표에 추가 Object 노드 가운데 root가 아닌 것(추가 Component)의 handle → NodeGuid를 넣는다. 다시 저장해도 NodeGuid가 그대로다(P7-D7). 추가 Actor는 `Actors()`에 들고(놓기 결과 `actors` = 실효 루트) `entityGuid` = NodeGuid다. 추가 DeclaredSubobject는 대응표 대상이 아니다(원형 노드와 같다 — 수집·저장이 같은 `PrefabSubobjectNodeGuid`를 쓴다).
  - `PlaceBody`는 null handle(지운 노드·만들지 않은 추가 노드)을 대응표에 넣지 않는다. 추가 Component 몫 용량도 놓기 전에 확보한다.
- **진단**: 병합·spawn·놓기 진단은 `input.issues`에 붙인다. 병합 실패는 그 진단을 남기고 열기 실패다.
- **실패**: 지금 열기와 같다. 이미 spawn한 중첩(새 G 포함)의 Actor를 파괴 요청하고 out을 비운다.
- **시험**(PrefabEditor `PrefabApplyOpenTests.cpp` — 열기 결과를 세션에서 다시 모아 확인한다):
  - `PrefabApplyOpen_BodyLayer`: 본문 값·삭제·추가 Component(NodeGuid 유지)·추가 Actor(Entity = NodeGuid)가 세션에 보이고, 저장 → 다시 해석한 원형에 들어 있다.
  - `PrefabApplyOpen_NestedMerged`: 중첩 노드 값이 R_i로 들어가 세션 중첩 인스턴스에 보인다. 저장 뒤 `nested[i].overrides`에 있다.
  - `PrefabApplyOpen_NewNestedPlacement`: 세션 인스턴스 I에 더한 G가 P의 새 중첩 배치로 열리고 저장된다.
  - `PrefabApplyOpen_VariantMerged`: V와 합쳐 열리고, I가 더한 G가 있어도 병합이 성공한다.
  - `PrefabApplyOpen_CrossFixRow`: 본문 추가 Component의 중첩 노드 참조가 행으로 채워지고 저장 행이 된다.
  - `PrefabApplyOpen_SavedRowOverridden`: 인스턴스에서 본문 노드의 중첩 참조를 다른 본문 노드·null로 바꾼 값과 배열 길이를 바꾼 값이 옛 행에 덮이지 않는다.
  - `PrefabApplyOpen_CrossFixTargets`: 교차 고침 대상이 `([G], X)`(새 G 층 추가 노드)와 `([N_i], X)`(R_i에 남은 O_i 추가 노드)다.
  - `PrefabApplyOpen_VariantTwoNested`: V의 G와 I의 G가 함께 있다.
  - `PrefabApplyOpen_BodylessAddsActor`: 본문 없는 P에 본문 추가 Actor가 놓이고 저장된다.
  - `PrefabApplyOpen_RejectsMismatch`: variant 표지 다름·variant 층 둘·없는 중첩 머리·G NodeGuid 겹침, 병합 실패는 World에 아무것도 남기지 않는다.
  - `PrefabApplyOpen_BodyFailureDestroysNested`: 새 G spawn 뒤 본문 놓기가 실패하면 G가 파괴 요청되고 out이 빈다.
- **구현 메모**(개정 115):
  - 열기 순서: 입력 모양 → (variant면 `OpenVariant`가 병합 뒤 spawn) → 중첩 병합·새 배치 공급 → 본문 원형 해석·본문 칸 검사·행 목록 → 저장 중첩 spawn → 새 중첩 배치 spawn(head 순) → 본문 놓기다. 앞 네 단계의 실패는 World를 건드리지 않는다.
  - variant 병합 층 원형 재료는 V와 S_V의 NestedInstance 추가 항목(주소 포함 사본)만 담은 원형 칸 없는 집합이다. spawn은 R로 다시 층 원형을 만든다(R이 V의 G를 지웠으면 층 원형 층 표가 R과 같아야 하므로 병합 층 원형을 다시 쓰지 않는다).
  - 행 목록은 거른 저장 행 사본 뒤에 교차 고침 행을 붙인다. 행 쓰기는 순서를 요구하지 않는다.
  - 시험 장면: P = 본문 link·keeper·doomed + 저장 중첩 Pair N(O_N에 추가 Component X), I = Duo를 층 G로 더한 P 인스턴스에서 본문·중첩·층 값, 삭제, 추가 Component 셋, link 참조 셋, 최상위 Actor를 바꿔 모두 고른다. variant 장면은 Pair variant V(선택적으로 G1)와 G를 더한 I다.
  - 리뷰로 더한 시험: `PrefabApplyOpen_RowsKeptForOtherField`(같은 referrer의 행 자리가 아닌 필드만 고치면 옛 행이 남는다 — 거르기 음성 사례), `PrefabApplyOpen_NestedLayeredMerged`(O_N에 추가 중첩이 있는 저장 중첩의 병합 층 원형). `RejectsMismatch`는 입력 모양·본문 칸 계약 분기 전부와 variant 병합 실패를, `SavedRowOverridden`은 지운 노드 Outer 자손 referrer 행을, `NewNestedPlacement`는 revision 경고 없음을 본다.

##### PF7c2c 마무리(줄기)

16.28.8절 순서 그대로다. 정할 것만 적는다.

- 입력 `openAssets`에 plan 에셋이 있으면 `Unsupported`(16.29.1절 F6).
- plan을 다시 모아(`PlanPrefabApply` — 같은 준비 입력) S가 byte로 같은지 본다. 다르면 `InvalidArgument`(R2).
- 적용 전용 World(`scratch`·`scratchLevel`)에 apply 입력으로 열고, `SavePrefab(session.SaveInput)`, 세션 Actor·중첩·variant 인스턴스를 파괴 요청한다.
- 원 World `RebasePrefabWorldInstances`(세션 목록 `sessions` — S2) 뒤 I를 instanceGuid 열쇠로 다시 찾아 명시 열쇠를 지운다.
- 중첩 층으로 간 추가 노드(plan `layers` 칸이 빈 Guid가 아님)는 흡수 뒤 Entity가 바뀐다. 같은 World의 SoftEntityId를 전파 전에 고치고(16.28.7절), 고칠 수 없는 곳은 `PrefabAddedNodeAddressChanged`로 남긴다.
- 시험은 16.28.12절·16.29.4절 Apply 목록(`PrefabApply_*`)이다. 더해서 `PrefabApply_NestedCycleRejected`: P를 품은 prefab을 G로 더해 Apply하면 저장의 `CheckPrefabResolveChain`이 `PrefabCycle`로 거부하고 P·I가 그대로다.
- **교차검증 반영**(리뷰 치명 1·중요 2·사소 9): 저장 행 거르기(치명), 놓기의 지운 노드 SoftEntityId 비우기·빈 본문 놓기(중요), NestedInstance 거부 코드·skippedFlags 차이·null referrer는 resolve 전·`added` 순서·대응표 null·variant 층 하나·병합 먼저·V의 G 겹침 없음·본문 칸 계약·주석 정리·순환 시험(사소).
