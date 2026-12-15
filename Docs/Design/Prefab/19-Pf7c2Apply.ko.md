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

##### PF7c2c 마무리 구현 전 확인(개정 116)

16.28.8절 순서다. 두 단계로 나눈다.

| 단계 | 내용 |
|---|---|
| PF7c2c1 | `ApplyPrefabInstance` 줄기: 입력 검사, 열린 편집기 거부, plan 다시 모아 대조, 고르기 닫기·층 나누기, 적용 전용 World 열기·저장·닫기, 원 World 전파, 명시 열쇠 정리 |
| PF7c2c2 | 중첩 층으로 간 추가 노드의 같은 World SoftEntityId 고치기(살아 있는 값 다시 매기기 부품 — 16.28.7절) |

PF7c2c2는 아래 "PF7c2c2 구현 전 확인(개정 117)"에서 정했다. 살아 있는 값 다시 매기기 부품은 이 단계에 필요 없다(Actor가 안쪽 경로로 가는 일은 PF7c3의 몫이다).

- **파일**: PrefabEditor `PrefabApply.h`·`PrefabApply.cpp`.
- **입력·결과**:

  ```cpp
  struct PrefabApplyInput {
      PrefabLevelPlacements* source = nullptr;        // I가 사는 편집 World의 배치 서비스
      PrefabPlacementSync* sync = nullptr;            // 원 World sync(null 가능 — 레벨 인스턴스 전파)
      Span<PrefabEditSession* const> sessions{};      // 원 World의 열린 세션(16.29.3절 S2)
      PrefabSessionInputs sessionInputs;              // 전파의 세션 fill
      PrefabInstanceId instance;                      // I
      const PrefabApplyPlanInput* prepare = nullptr;  // plan을 만든 준비 입력(다시 모으기 — R2)
      const PrefabApplyPlan* plan = nullptr;
      Span<const PrefabOverrideEntryRef> selection{}; // 비면 Applicable 전부
      Span<const AssetId> openAssets{};               // 편집기가 연 prefab 편집기(F6)
      PrefabLevelPlacements* scratch = nullptr;       // 적용 전용 편집 World
      ObjectHandle scratchLevel;
      EditorPackageSet* set = nullptr;
      const AssetDatabaseLock* lock = nullptr;
      PrefabExplicitOverrides* explicitOverrides = nullptr; // I의 명시 표지(null 가능)
      PrefabRebaseOptions rebase;                     // 전파 선택(before = undo 재료)
  };

  struct PrefabApplyResult {
      bool saved = false;                  // P를 디스크까지 저장했다
      bool written = false;                // 메모리 P가 바뀌었다(saved, 또는 칸 쓰기 뒤 디스크 실패)
      PrefabSaveResult save;
      ContentHash previousRevision;        // 저장 전 P contentRevision(undo 재료)
      Array<PrefabOverrideIssue> issues;   // 고르기·나누기·열기 진단
      Array<PrefabRebaseResult> rebased;   // 원 World 전파 결과(대상 순)
      PrefabInstanceId current;            // 전파 뒤 I의 id(I를 잃었으면 무효)
  };

  Result<void> ApplyPrefabInstance(Allocator&, const PrefabApplyInput&, PrefabApplyResult& out,
                                   AssetDiagnostic* failure = nullptr) noexcept;
  ```

  - 결과는 out 인자다. 전파가 실패해도 저장은 남으므로 실패에도 결과를 돌려준다(`RebasePrefabWorldInstances`와 같은 꼴). 16.28.11절의 `Result<PrefabApplyResult>`는 이것으로 바뀐다.
  - out은 들어올 때 비운다. failure도 들어올 때 비운다.
- **순서**:
  1. **입력 검사**(아무것도 바꾸지 않는다): 필수 칸(source·prepare·plan·scratch·set·lock) null, scratchLevel null, `scratch == source`(같은 World 포함), 두 World 가운데 편집 World·편집기 구성이 아닌 것이 있음, 두 World와 패키지 집합의 Name pool이 다름, sync의 `Placements()`가 source가 아님, sessions에 null이 있음, `explicitOverrides`가 `prepare->capture.explicitOverrides`와 다른 객체, I가 전파 대상이 아님(sync가 null인데 I가 sessions의 `Variant()`·`Nested()` 원소도 아님)이면 `InvalidArgument`와 Error 로그다(리뷰 반영). 전파(`RebasePrefabWorldInstances`)가 아무것도 하지 않고 거부하는 입력을 저장 전에 막는다. 그렇지 않으면 저장 뒤 원 World가 따라가지 않는다. 표지가 두 객체면 다시 모으기가 읽은 표지와 지우는 표지가 갈린다.
     - 계약(검사할 수 없음): `prepare->capture.guids`는 같은 handle에 늘 같은 NodeGuid를 준다(세션 표·sync 표처럼 기억한다 — 매번 새로 발급하면 늘 불일치로 거부된다). `prepare.capture.addedRoots`는 plan과 Apply 사이에 같은 Actor다. 전파 Capture에 표지를 주는 sync fill·세션 fill도 `explicitOverrides`와 같은 객체를 준다(리뷰 반영). sessions에는 원 World의 열린 세션을 모두 준다(빠진 세션의 중첩·variant 인스턴스는 sync가 레벨 인스턴스로 전파한다).
  2. **열린 편집기 거부**(F6): `openAssets`나 sessions의 `Asset()`에 plan 에셋이 있으면 `Unsupported`와 Error 로그("close or save the open editor of prefab ... first")다. sessions는 원 World에 열린 세션이라 그 Asset도 열린 편집기다.
  3. **다시 모으기**(R2): 같은 준비 입력으로 `PlanPrefabApply`를 다시 부른다(진단은 버린다 — plan을 만들 때 이미 냈다). instanceGuid·asset·resolvedRevision·variant가 plan과 같고 `HashPrefabOverrideSet` 해시가 같아야 한다. 다르면 `InvalidArgument`와 Error 로그("instance changed after the apply plan was made; plan again")다. 해시 입력은 집합 칸 전부를 정해진 순서로 담는다(contentRevision과 같은 규칙 — -0.0은 0.0, Name은 원문). 그래서 해시가 같으면 값이 같다. 그 뒤 단계는 다시 모은 plan을 쓴다(리뷰 반영 — 분류·옮긴 항목 표는 추적 항목 상태에서 나오므로 S가 같아도 갈릴 수 있다). 호출자 plan은 대조와 selection 번호의 뜻(같은 S의 위치)에만 쓴다.
  4. **고르기·나누기**: `ClosePrefabApplySelection(plan, selection)`. 닫힌 목록이 비면 올릴 것이 없다. 이때는 성공이고 `saved`는 거짓이며 Info 로그를 남긴다(P·I 그대로). 그다음 `SplitPrefabApplyLayers(타입 표, I 추적 항목 원형, plan, closed)`다. 타입 표는 원 World Registry의 것이다.
  5. **옛 revision**: 패키지 대표 `PrefabAsset`의 contentRevision을 `previousRevision`에 담는다(패키지 열기 오류는 그 오류).
  6. **열기**: `OpenPrefabAssetForEditing({set, scratch, plan.asset, scratchLevel, issues = out.issues, apply = 층})`. 실패 정리(이미 spawn한 것의 파괴 요청)는 열기가 스스로 한다. Apply는 적용 World를 Settle하고(실패는 Error 로그) 그 열기 오류를 돌려준다.
  7. **저장**: 적용 World Settle → `SavePrefab(allocator, set, lock, 적용 World, session.SaveInput(적용 PrefabWorld), plan.asset)`. 성공하면 `saved`·`written`이 참이다. 실패하면 대표 `PrefabAsset` contentRevision을 다시 읽어 `previousRevision`과 다르면 `written`이 참이다(리뷰 반영 — 칸 쓰기 뒤 디스크 저장 실패는 메모리 P가 새 값이고 편집기 공급이 그 P를 본다). 다시 읽지 못하면 `written`은 거짓이고 "바뀌었는지 알 수 없어 전파하지 않음" Error 로그를 낸다.
  8. **닫기**(열기가 성공했으면 저장 결과와 상관없이): 세션 `Actors()`, `Nested()`·`Variant()` 추적 항목 Actor를 파괴 요청하고 Settle한 뒤 세션을 비운다. 파괴·Settle 실패는 Error 로그다. `written`이 거짓이면 저장 오류를 돌려준다. 참이면 닫기 오류를 기억하고 전파로 간다(P는 이미 바뀌었고 원 World는 따라가야 한다). 디스크 실패면 Error 로그를 남긴다.
  9. **전파**: `RebasePrefabWorldInstances(source, sync, sessions, sessionInputs, rebase, out.rebased)`. `old == instance`인 원소로 `current`를 정한다(그 원소가 없으면 계약 위반 — 1에서 막는다).
  10. **명시 열쇠**(그 원소가 `rebased`일 때만 — 16.28.8절 6): closed 항목마다 plan 주소(A 주소)로 지운다.
      - 값 항목: 그 단위와 그 아래 단위를 지운다. 새 `PrefabExplicitOverrides::RemoveUnder(node, unit)`다. 항목 경로가 이미 단위(필드 ID 사슬)라 lease가 필요 없다.
      - key 항목: `RemoveKey(node, path[0], {keyKind, key})`다. 명시 key는 최상위 key 필드뿐이라 경로가 한 단계가 아니면 지울 표지가 없다.
      - 추가 항목: 빈 경로 NodeGuid로 `Forget`이다(통째로 올렸다).
      - 삭제 항목: 그 주소로 `Forget`이다(P'에 노드가 없다). 지운 노드의 Outer 자손 표지는 지우지 않는다. 표지는 열거하지 않고 P'에 그 노드들이 없어 다시 묻지 않는다(편집기 삭제 정리 몫 — ST).
      - 표지는 값 항목보다 굵은 단위(조상)일 수 없다. 표지(`Add` — `AddOverrideUnits`)와 수집 값 항목이 같은 단위 정규형을 쓴다. 그래서 `RemoveUnder`로 충분하다.
  11. **반환**: `written`이고 저장이 실패했으면 저장 오류, 없으면 전파의 첫 실패 오류, 없으면 닫기 오류, 없으면 성공이다. 저장 오류를 돌려줄 때는 전파에 따로 진단 칸을 준다(전파가 failure를 비우므로).
- **원자성**: 메모리 P를 바꾸기 전에 실패하면 P·I는 그대로다. 열기 실패의 파괴 대기는 적용 World에만 있다. 닫기가 실패하면 적용 World에 P 편집 Actor가 남아 다음 Apply가 `AlreadyExists`로 막힌다(Error 로그로 드러난다).
- **범위**: 전파는 source World만 한다. 다른 열린 편집 World는 편집기가 World마다 `RebasePrefabWorldInstances`를 부른다(P7-D5).
- **추가 중첩 흡수(전파 — 16.28.7절 확장)**: Apply가 I의 추가 중첩 G를 P' 새 중첩 배치(instanceGuid G, 같은 prefab·transform)로 올린다. 그런데 전파가 I를 다시 모으면 S에 G NestedInstance 항목이 남는다. 그대로 두면 다음 층 원형의 G가 P' 중첩 G와 NodeGuid가 같아 `PrefabDuplicateNodeGuid`로 거부된다. 규칙은 다음과 같다.
  - **판정**: 전파 준비(`StageRebase`)가 S를 Capture한 뒤 다음 기준 원형(배치 공급의 그 에셋 원형 — lease 공급이면 판정하지 않는다. 뒤 단계가 거부한다)을 받는다. 지금 원형 층 표(`LayeredNested()`) 행 (G, prefab, transform)마다 판정한다. 다음 기준 원형 경로 표에 경로가 [G] 하나이고, 그 중첩 prefab이 같고, transform 성분이 정확히 같은 행이 있으면 그 층을 흡수한다.
  - **경로 행의 prefab**: `PrefabArchetypePath::prefab`을 더한다. 그 경로 끝 중첩 배치의 prefab이고, 빈 경로는 빈 id다. 펼치기가 채우고 원형 모양 비교(`SamePrefabArchetypeShape`)도 본다.
  - **다음 기록**: 흡수한 층이 있으면 다음 기록 S'를 한 번 더 Capture한다. 이때 `PrefabPlacementCaptureInput::absorbedNested`(새 칸 — `PrefabCollectInput::absorbedNested`로 넘긴다)에 그 G들을 준다. 수집은 그 G NestedInstance 항목만 내지 않는다.
    - 층 노드 값·key·삭제와 층 안 추가 노드의 주소는 경로 [G] + 층 안 경로 그대로다. 그래서 P' 중첩 노드로 풀린다.
    - 수집이 번호를 처음부터 매기므로 다시 매기기가 없다. 새 추가 노드 NodeGuid는 같은 handle에 같은 값이다(입력 계약 — 1).
    - 바꾸기 전 상태(`before`·실패 되돌림)는 지금처럼 G를 담은 S다. 옛 층 원형과 맞기 때문이다.
    - 잃은 레벨 인스턴스 보관(16.22절)은 S'다(리뷰 반영). 보관 기록은 지금 공급(P')으로 다시 펼치고, 저장 sync는 NestedInstance를 거부하기 때문이다.
    - 다음 상태 진단은 S' Capture의 것이다(리뷰 반영 — G 뒤 추가 항목 번호가 S와 다르다).
  - **Entity**: 층 노드 Entity `DerivePrefabAddressEntity([G], x)`와 P' 중첩 노드 Entity는 정의가 같다. 그래서 SoftEntityId·세이브 참조가 그대로다.
  - **제자리 갱신**: 흡수가 있으면 하지 않고 다시 spawn한다. 추적 항목의 spawn 집합(G 포함)이 새 평범한 원형과 어긋나기 때문이다.
  - **흡수하지 않음**: 같은 G 경로 행이 있지만 prefab·transform이 다르면 흡수하지 않는다. 판정 자리에서 원인(G, 양쪽 prefab, 무엇이 다른지, 해결법)을 Error 로그로 낸다(리뷰 반영). 그 뒤 다음 원형 해석이 거부한다. transform만 다르면 같은 주소 노드 둘이라 `PrefabDuplicateNodeGuid`이고, prefab이 다르면 같은 경로 행 둘이라 계약 위반 `InvalidArgument`다. 조용히 다른 배치에 묶지 않는다. 그 인스턴스는 전파 실패다.
  - **경로 행 계약**: `FinishPrefabArchetype`는 빈 경로 행만 prefab이 빈 id이고 나머지 행은 비지 않음을 계약 검사한다(리뷰 반영).
  - **수집 계약**: `absorbedNested`의 G는 spawned NestedInstance(층 표)에 있어야 한다. 없으면 `InvalidArgument`와 Error 로그다.
  - **범위**: 인스턴스 집합의 NestedInstance는 편집기 메모리에만 있다(저장 sync가 거부 — 15.29.19절). 그래서 런타임 spawn 흡수(16.29.6절)는 바꾸지 않는다. 에셋 집합(variant·`nested[i].overrides`)의 추가 중첩이 기준의 같은 NodeGuid 중첩 배치와 겹치는 일은 Apply로 생기지 않는다(variant Apply는 G를 variant 집합에 둔다). 그런 입력은 지금처럼 펼치기가 `PrefabDuplicateNodeGuid`로 거부한다.
- **적용 World 조건**: 적용 World에 P 편집 Actor나 같은 열쇠의 추적 인스턴스가 있으면 열기가 `AlreadyExists`로 실패한다. 적용 World는 Apply 동안만 쓰고 끝에 비운다(Settle까지). 그래서 같은 적용 World로 다음 Apply를 바로 할 수 있다.
- **undo**: `previousRevision`과 `rebase.before`면 `rebased[k].before`다. 패키지 undo는 ST가 맡는다(P7-D6).
- **오류 목록**(failure 진단): 입력 검사 `InvalidArgument`, 열린 편집기 `Unsupported`, `PlanPrefabApply`의 오류, 다시 모으기 불일치 `InvalidArgument`, `ClosePrefabApplySelection`·`SplitPrefabApplyLayers`의 오류, 추적 항목 없음 `StaleHandle`, 패키지 열기 오류, `OpenPrefabAssetForEditing`·`SavePrefab`의 오류, Settle 오류, 전파 오류, 할당 실패.
- **시험**(PrefabEditor `PrefabApplyTests.cpp` — 결과 원형은 다시 해석해 확인한다, 분류·고르기 시험은 PF7c1에 있다):
  - `PrefabApply_BodyValue`: keeper score를 올리면 P' 원형 값이 되고 다른 인스턴스 I2에 전파된다. I의 Instance 범위 값은 I에 남는다.
  - `PrefabApply_BodyAddedComponentKeepsNodeGuid`: 추가 Component가 같은 NodeGuid의 P' 노드가 되고, I는 흡수해 다음 수집에 추가 항목이 없다.
  - `PrefabApply_BodyAddedActor`: 최상위 추가 Actor가 P' root가 되고 I의 그 Actor Entity가 그대로다.
  - `PrefabApply_BodyRemovedNode`: 지운 노드가 P'에서 빠지고 I의 삭제 항목이 다음 수집에서 빠진다.
  - `PrefabApply_SelectedEntriesOnly`: 고른 항목만 올라가고 나머지는 I에 남는다.
  - `PrefabApply_NestedNodeValueGoesToNestedOverrides`: 중첩 노드 값이 P' `nested[i].overrides`에 들어간다.
  - `PrefabApply_BodyToNestedReference`: 본문 추가 Component의 중첩 노드 참조가 P' 행이 되고 I2에서도 그 노드를 가리킨다.
  - `PrefabApply_SessionNestedAddedNested`: I가 더한 중첩 G가 P'의 새 중첩 배치가 되고 I는 G를 흡수한다.
  - `PrefabApply_VariantMerges`: V 인스턴스의 항목이 V overrides에 병합된다.
  - `PrefabApply_ExplicitMarksCleared`: 올린 값·key·추가 노드의 명시 표지가 지워지고 고르지 않은 표지는 남는다.
  - `PrefabApply_SourceInstanceCollectsEmpty`: 모두 올린 뒤 I의 다음 수집은 Instance 범위 항목만 담는다.
  - `PrefabApply_NothingToApply`: 비올림 항목만 고르면 성공·`saved` 거짓이고 P byte가 그대로다.
  - `PrefabApply_OpenSessionRejected`: `openAssets`와 원 World 세션 둘 다 거부한다(P·I 그대로).
  - `PrefabApply_PlanMismatchRejected`: plan 뒤 I 값을 바꾸면 거부한다.
  - `PrefabApply_InputRejected`: 입력 검사 분기마다(같은 World, 전파 대상 아님 등).
  - `PrefabApply_FailureLeavesAssetAndInstance`: 열기 실패(적용 World에 같은 Actor)와 저장 실패(읽기 전용 등)에서 패키지 byte·I가 그대로이고 적용 World가 빈다.
  - `PrefabApply_SaveThenRebaseFailureReported`: 저장 뒤 전파가 한 인스턴스에서 실패하면 `saved` 참과 그 원소 오류를 돌려준다.
  - `PrefabApply_NestedCycleRejected`: P를 품은 prefab을 G로 더해 Apply하면 저장의 `CheckPrefabResolveChain`이 `PrefabCycle`로 거부하고 P·I가 그대로다.
  - `PrefabApply_ScratchReusable`: Apply 두 번을 같은 적용 World로 한다.
  - 리뷰로 더한 시험:
    - `PrefabApply_SessionInstance`: sync 없이 세션 중첩 인스턴스 I에서 올린다(전파 대상이 세션 원소).
    - `PrefabApply_UndoMaterial`: `previousRevision`이 옛 contentRevision이고, `rebase.before`면 I 원소 before가 차며, `current`가 그 원소의 current다.
    - `PrefabApply_NestedAddedKeepsSoftReference`(개정 117에서 이름·내용을 바꿈 — 옛 `PrefabApply_NestedAddedAddressChanged`): 중첩 층으로 간 추가 Component를 레벨 Actor의 SoftEntityId가 가리키면, 전파 뒤에도 다시 spawn한 그 Component로 풀린다. 전파 진단은 `PrefabAddedNodeAbsorbed`이고 `PrefabAddedNodeAddressChanged`는 없다. 그 노드의 옛 명시 표지가 지워진다.
    - `PrefabApply_SelectionErrorKeepsState`: 닫힘이 비올림 항목을 끌어오면 그 오류이고 P·I가 그대로다.
    - `PrefabApply_VariantNothingOrChanged`: variant P에서 올릴 것 없음과 plan 불일치.
    - `InputRejected`에 다른 World sync, null 세션, 편집 World 아님, Name pool 다름, 표지 객체 다름을 넣는다. `PlanMismatchRejected`에 plan 뒤 I 삭제(`StaleHandle`)를 넣는다. `ExplicitMarksCleared`에 고르지 않은 key 표지가 남는지를 넣는다.
    - `PrefabApply_NestedAbsorbNeedsSamePlacement`: 같은 층 G를 가진 인스턴스 셋 가운데 transform·prefab이 같은 것은 흡수해 다음 수집에 NestedInstance가 없다. 그 `before`는 G를 담은 S와 층 원형이다. transform이 다른 것과 prefab이 다른 것은 전파가 `InvalidArgument`로 실패하고 Apply가 그 오류를 돌려준다(`saved` 참).
    - `PrefabApply_NestedAbsorbKeepsLayerNodes`(리뷰 반영): 흡수 인스턴스의 층 노드 아래 추가 Component와 둘째 층 G2를 둔다. 전파 뒤 그 Component의 NodeGuid·Entity가 같고 부모가 P' 중첩 노드이며, 다음 수집은 G2 NestedInstance 하나만 담는다(일부 흡수).
    - Runtime `PrefabLayered_ArchetypeShape`·`PrefabArchetype_FinishRejectsMalformedParts`에 더한다: 경로 행 prefab 채우기(0번 빈 id, 층 접두 행, 층 안 행, 저장 중첩 행), 중첩 prefab만 다른 두 층 원형은 모양이 다름, 경로 행 prefab 계약 위반 두 가지.
    - `PrefabEditing_CollectLayeredContract`에 더한다: 층 표의 G를 `absorbedNested`로 주면 NestedInstance 항목이 없고, 층 표에 없는 G를 주면 수집이 `InvalidArgument`다.
    - `PrefabApply_DiskFailureStillRebases`: 시험 MemoryFileSystem의 쓰기 실패 주입(`faults.failWriteCall`)으로 디스크 저장만 실패시키면 `written` 참·`saved` 거짓, 저장 오류를 돌려주고 I는 새 원형으로 전파된다.
- **구현 메모**(개정 116 — PF7c2c1):
  - 파일: PrefabEditor `PrefabApply.h`·`PrefabApply.cpp`, `PrefabExplicitOverrides::RemoveUnder`. 추가 중첩 흡수는 Runtime `PrefabArchetypePath::prefab`(펼치기 `BuildPaths`가 채움, `FinishPrefabArchetype` 계약 검사, `SamePrefabArchetypeShape` 비교), `PrefabCollectInput`·`PrefabPlacementCaptureInput::absorbedNested`, `PrefabRebase.cpp`의 `RebaseAbsorbedLayers`·`StageRebase`다.
  - 흡수는 `PrefabApply_SessionNestedAddedNested` 실패에서 나왔다(Apply 뒤 I 전파가 `PrefabDuplicateNodeGuid`). 인스턴스 집합 NestedInstance는 편집기 메모리에만 있어 전파 Capture에서 푼다.
  - 시험 장면: P = 본문 keeper(+ CommandProbeComponent)·doomed + 저장 중첩 Pair N(holder에 SaveComponent). 원 World에 I(층 G = Duo 선택)와 I2, 적용 World 하나. 시험은 `PrefabApplyTests.cpp` 스물여덟이다.
  - 입력 검사의 Name pool 다름 분기는 시험이 없다. 같은 Registry를 쓰는 시험 World 둘과 패키지 집합에 서로 다른 pool을 주기 어렵다. 검사 코드와 Error 로그만 있다.
  - 리뷰 반영(중요 1·사소 5): 잃은 인스턴스 보관은 S', 다음 상태 진단은 S' Capture, 흡수하지 않음 원인 Error 로그, 경로 행 prefab 계약 검사, 헤더 계약(addedRoots·fill 표지 객체), 저장 실패 뒤 다시 읽기 실패 Error 로그. 시험: `PrefabApply_NestedAbsorbKeepsLayerNodes`, 흡수 시험에 prefab 다름·`before` 확인, Runtime 경로 행 prefab·모양 비교·계약 위반.

##### PF7c2c2 구현 전 확인(개정 117)

16.28.7절은 중첩 층으로 간 추가 노드 X의 노드 Entity가 `Derive(I, X)`에서 `Derive(I, AddressEntity([N_i], X))`로 바뀐다고 보았다. 그래서 같은 World SoftEntityId를 대응표로 고치는 부품을 두려 했다. 확인 결과 이 단계(본문·중첩 층·variant Apply)에서는 고칠 값이 생기지 않는다.

- **근거 1 — 중첩 층 추가 노드는 Actor가 아니다**: 층 표지는 부모의 층을 따른다. 최상위 추가 노드(부모 0 — 추가 Actor는 늘 최상위다)는 본문 층이다(`PlanPrefabApply` 층 표 — 16.29.10절). 그래서 중첩 층으로 가는 추가 노드는 늘 부모가 있는 Component·subobject다.
- **근거 2 — Actor 흡수는 Entity가 그대로다**: 부모 0인 추가 노드의 흡수 후보는 주 층 빈 경로 root뿐이다(`absorbCandidate`). 그 주소 Entity는 NodeGuid 자신이라 `absorbKeepsEntity`가 늘 참이다.
- **근거 3 — SoftEntityId는 Actor Entity와 이름 경로다**: `World::MakeEntityRef`는 Outer를 올라가 Actor를 찾고, 그 Actor Entity와 그 아래 이름 경로(subPath)를 담는다. `World::Resolve`는 Entity로 Actor만 찾고 이름으로 내려간다. 그래서 Component X를 가리키는 값은 (소유 Actor Entity, X 이름)이다. 소유 Actor는 원형 노드라 Entity가 그대로이고, X 이름은 P' 추가 항목(`name`)에 그대로 올라간다. 다른 Level·세이브 데이터의 참조도 같은 이유로 그대로 맞는다.
  - 주의(리뷰 반영 — UE도 같은 한계): 이름이 그대로라는 가정은 형제 이름이 겹칠 때 깨진다. 다른 인스턴스 I2가 같은 소유 Actor 아래 같은 이름의 자기 추가 Component를 가졌으면, P'의 X가 그 이름을 먼저 차지한다. 그러면 I2 쪽 이름은 `_n`으로 바뀌고 `PrefabNodeNameConflict`가 난다. I2의 (소유 Actor, 이름) 참조는 X로 풀린다. 원형이 같은 이름 노드를 새로 가질 때의 일반 한계라 고치지 않는다(진단이 드러낸다).
- **결정**: 이 단계는 살아 있는 값 다시 매기기 부품을 만들지 않는다. 비Actor 노드의 Entity는 어느 SoftEntityId도 풀 수 없는 값이다. 추가 Actor가 안쪽 경로로 가는 경우(안쪽 목표 T에 최상위 추가 Actor를 올림 — 16.28.9절)만 Actor Entity가 바뀐다. 그 대응표(`EntityRemap`)와 같은 World 고치기는 PF7c3이 맡는다.
- **Runtime 진단 고침**: 흡수가 Entity를 바꾸더라도 흡수한 노드가 Actor일 때만 `PrefabAddedNodeAddressChanged`를 낸다. 비Actor 흡수는 `PrefabAddedNodeAbsorbed`만이다(지금은 거짓 경고였다). 지우기 대응 `X → 0`은 그대로 둔다(풀 수 없는 값을 남기지 않는 규칙 — 무해하다).
- **쿡(PF8)**: 16.29.2절 R6의 "중첩 층 흡수(Entity가 바뀜)는 쿡 오류"는 Actor Entity가 바뀌는 흡수에만 적용한다. 비Actor 중첩 흡수는 `PrefabAddedNodeAbsorbed` Warning뿐이다.
- **정리**: `PrefabApplyPlan::layers` 주석("`PrefabAddedNodeAddressChanged`를 미리 보일 자리")을 고친다. AS 4.6절 표의 `PrefabAddedNodeAddressChanged` 설명을 "Actor 노드 Entity가 바뀜"으로 고친다.
- **시험**:
  - PrefabEditor `PrefabApply_NestedAddedKeepsSoftReference`(위 목록).
  - Runtime `PrefabResolve_NestedPathAbsorbChangesEntity`: 중첩 경로 Component 흡수는 `PrefabAddedNodeAddressChanged`를 내지 않는다(단언을 뒤집는다). 옛 Entity X 값이 비는 단언은 그대로다.

- **교차검증 반영**(리뷰 치명 1·중요 2·사소 9): 저장 행 거르기(치명), 놓기의 지운 노드 SoftEntityId 비우기·빈 본문 놓기(중요), NestedInstance 거부 코드·skippedFlags 차이·null referrer는 resolve 전·`added` 순서·대응표 null·variant 층 하나·병합 먼저·V의 G 겹침 없음·본문 칸 계약·주석 정리·순환 시험(사소).
