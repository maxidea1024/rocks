# prefab 설계 — PF7c1 Apply 준비(분류·고르기 닫힘) 구현 명세

[목차](README.ko.md)

[17-Pf7cApply](17-Pf7cApply.ko.md)의 계속이다(16.29.10절부터). 개정 기록은 16장 머리 기준일에 이어 쓴다.

#### 16.29.10 PF7c1 분류·고르기 닫힘 구현 전 확인(개정 29)

16.28.2절·16.29.1절 F1·F2·16.29.2절 R2–R4·16.29.4절을 구현 단위로 정한다. 층 나누기·주소 옮기기(16.28.4절)는 이 단계 다음이다. 이 절의 층 표지가 그 입력이다.

**입력과 수집**:

- `PrefabApplyPlanInput`은 `capture`(`PrefabPlacementCaptureInput` — 편집 세션 fill이 채운 addedRoots·guids·명시 열쇠)와 `variant`(P가 기준 있는 prefab인지)다.
  - `variant`는 편집기가 P 저장물의 `base`로 정한다. 해석된 원형은 그것을 모른다. PF7c2 `ApplyPrefabInstance`는 연 저장물과 다르면 `InvalidArgument`다.
- `PlanPrefabApply`는 추적 항목에서 `CollectPrefabOverrides`를 직접 부른다(부착 인스턴스 허용 — R2). 입력은 `CapturePrefabPlacement`와 같다: `spawned`·`carried`는 추적 항목 `overrides`·`unapplied`이고, `numbers`·`carriedOut`·`topRoots`(아래)를 받는다.
- 수집 입력에 선택 출력 `topRoots`(`Array<uint32>*`)를 더한다. 원형 최상위 root(수집의 `FindTopRoots` 판정 — 원형 기준)의 결과 주소 번호를 오름차순으로 낸다. `Placement` 판정이 같은 판정을 다시 구현하지 않게 한다.

**분류 규칙**(앞이 이긴다 — 16.29.1절 F2 순서에서 `Carried`를 맨 앞으로: 옮긴 항목은 대상 노드가 없을 수 있어 타입을 보지 않는다):

| 분류 | 값 항목 | key 항목 | 추가 항목 | 삭제 항목 |
|---|---|---|---|---|
| `Carried` | `carriedOut`에 있음 | 같음 | 같음 | — |
| `InstanceScope` | 최상위 필드 `editor->scope == Instance` | 같음 | — | — |
| `Placement` | 주소가 빈 경로 최상위 root이고 최상위 필드가 relativeTransform·attachParent | — | — | — |
| `External` | payload의 SoftEntityId가 알려진 Entity가 아님 | — | record에 그런 값 | — |
| `CrossLayer` | 참조가 층 밖(아래) | — | record 참조가 층 밖 | — |

- 노드 타입: 옮기지 않은 값·key 항목의 주소는 늘 살아 있는 노드다(수집은 살아 있는 노드만 기록한다). 그래서 `numbers`를 거꾸로 한 표로 handle을 얻고 그 객체 타입 스키마에서 최상위 필드를 찾는다. `Carried` 항목은 타입을 보지 않는다(분류가 이미 정해진다).
- **`Placement`는 빈 경로 최상위 root만이다**: 중첩 층 최상위 root의 relativeTransform은 중첩 frame 안 값이라 P의 내용(O_i로 간다)이다. 빈 경로 최상위 root는 인스턴스 배치 위치다(UE root transform 규칙). 수집은 최상위 root attachParent를 건너뛰므로 실제로 오는 것은 앵커 있는 root의 relativeTransform이다. attachParent는 방어로 같이 본다.
- **알려진 Entity**: S 주소마다 `DerivePrefabAddressEntity(경로, NodeGuid)`의 집합이다. 수집이 정규화한 값(원형 Actor 노드 주소 Entity·추가 Actor NodeGuid)이 모두 여기에 든다. 빈 Guid는 null이라 보지 않는다.
  - 값 항목: 단위 끝이 SoftEntityId `entity` 멤버(wire Guid)면 그 Guid를 직접 읽는다. 아니면 `RewriteWireValueGuids`를 바꾸지 않는 콜백으로 걸어 값을 모은다.
  - 추가 항목: record에 `RewriteRecordGuids`를 같은 방식으로 건다. 사본에 걸어 S byte는 바꾸지 않는다.
- **층**: 주소마다 층 표지 `Guid`다. variant면 모두 빈 Guid(층 V 하나)다. 아니면:
  - 원형 주소: 경로가 비면 빈 Guid(본문), 아니면 경로 머리(중첩 N_i — 추가 중첩 G 층도 머리 G)다.
  - 추가 주소: 부모가 0이면 빈 Guid(최상위 추가 Actor·추가 중첩 G 자신 — 본문 층의 새 배치), 아니면 부모 주소의 층이다(부모가 늘 앞이다).
  - 고아 원형 주소(옮긴 항목 — 원형에 없음)도 경로로 같은 규칙이다.
- **`CrossLayer`**(variant면 없음): 항목의 객체 참조 번호마다 대상 주소 층을 본다.
  - 중첩 층 항목이 다른 층을 가리키면 `CrossLayer`다(P6-D9).
  - 본문 층 항목이 중첩 층을 가리키면 행으로 담을 수 있어야 한다(R4). 담을 수 없는 자리면 `CrossLayer`다.
  - SoftEntityId는 층을 보지 않는다(16.28.4절 — 값을 바꾸지 않고, 바깥 spawn의 다시 매기기가 맞춘다).
- **행 판정**: 저장의 행 만들기(PrefabBody.cpp `JudgeNestedReference`)와 같은 판정을 Prefab 공개 함수 `IsPrefabCrossReferenceSlot`으로 꺼낸다: 맨 위 필드가 attachParent가 아니고, 살아 있는 노드에서 경로 필드가 풀리며, 경로 필드에 Transient·Required가 없고, 행 자리 모양(`ExpandClassifyRow` — 중간은 struct 멤버·struct Array 원소, 끝은 강한 단일·ObjectRefArray 원소·weak)이며 weak 여부가 맞다. 저장 쪽 판정은 이 함수를 쓰고 값 읽기 대조만 더한다.
- **Core 참조 자리 걷기**: `VisitRecordReferenceSlots`·`VisitUnitReferenceSlots`(ObjectSerialization)다. `RewriteRecordReferences`·`RewriteUnitReferences`와 같은 스키마 걷기이고 byte를 바꾸지 않는다. 자리마다 `ReferenceSlotInfo`를 콜백에 넘긴다:
  - `number`(0이 아닌 참조 번호), `path`(`PathStep` 사슬 — 단위 입구는 단위 경로부터, 배열 원소는 그 필드 단계의 Index selector), `weak`.
  - `addressable`: 필드·Index 단계로 자리를 다시 찾을 수 있는지다. Map 값·Optional 안·InstancedStruct 안·이벤트 바인딩 대상·`MapValue` 단위는 거짓이다. 거짓이면 행이 될 수 없다.
  - 결과는 `ReferenceRewriteResult`(changed는 늘 0)다. 풀 수 없는 자리(`unknownMembers`)가 있으면 그 안 참조를 모른다. 그래서 variant가 아니면 그 항목을 `CrossLayer`로 본다(모르는 참조가 층을 넘는지 판정할 수 없다).
- **추가 항목 record의 자리 경로**는 그 추가 노드 객체 기준이다. 행 판정의 owner는 그 노드의 살아 있는 handle이다.

**고르기 닫힘**(`ClosePrefabApplySelection` — 데이터만):

- plan에 항목 참조 표 `links`를 둔다: (항목 → 추가 항목 번호)다. 값 payload·추가 record의 객체 참조 번호가 추가 주소면, 그리고 SoftEntityId 값이 추가 Actor NodeGuid면 넣는다. 준비가 분류 걷기에서 함께 모은다.
- 닫힘(고정점까지 반복):
  - 추가 항목 → 자손 추가 항목(부모 사슬), 조상 추가 항목, 그 추가 주소를 주소로 둔 값·key 항목.
  - 값·key 항목의 주소가 추가 주소면 그 추가 항목.
  - `links`의 대상 추가 항목.
  - 삭제 항목은 혼자다.
- `selected`가 비면 `Applicable` 항목 전부를 고른 것으로 본다(이때 닫힘이 비올림 항목을 끌면 그것도 실패다).
- 직접 고른 비올림 항목은 빼고 `PrefabApplySkipped`(Info) 진단을 낸다. 닫힘이 끌어온 비올림 항목은 고르기 전체 실패다: `InvalidArgument`, Error 로그, 그 항목의 `PrefabApplySkipped` 진단. 실패하면 `closed`는 빈다.
- 그 종류 표 범위 밖 항목 번호와 집합 목록이 아닌 종류(`CrossReference`)는 `InvalidArgument`다(Error 로그). 같은 항목을 두 번 고르면 하나로 본다.
- `closed`는 (종류, 번호) 순으로 겹침 없이 낸다.

**plan 칸**(`PrefabApplyPlan`):

- `set`(S), `values`·`keys`·`added`·`removed`(항목마다 분류), `carried`(옮긴 항목 — `carriedOut` 그대로), `layers`(주소마다 층 표지), `links`, `skippedStates`, `variant`, `instanceGuid`(추적 항목 지역 Guid), `asset`·`resolvedRevision`(PF7c2가 연 저장물과 대조).
- `skippedStates`: 수집 진단 가운데 코드가 `PrefabOverridePathInvalid`인 것 전부다(R3 — 기록하지 못한 상태: Event 바인딩 차이·root 바꿈·앵커 없이 뗀 root·추가 루트를 인스턴스 노드에 붙임·쓰지 못한 명시 단위). 그 상태는 S에 없어 올라가지 않는다. 진단 코드는 원래 코드 그대로 둔다(편집기가 까닭을 보인다). 16.29.2절 R3의 "`PrefabApplySkipped`(Warning)로 담는다"를 이것으로 바꾼다.
- 중첩 층으로 가는 추가 노드 표시(16.29.4절)는 `layers`의 추가 주소 칸(빈 Guid가 아님)으로 읽는다. 따로 두지 않는다.
- 실패하면 plan은 빈다(`set` 빈 집합, 표 모두 빔).

**오류**: 추적하지 않은 id `Unsupported`, 낡은 id `StaleHandle`, 수집 오류, 걷기 오류(손상 `CorruptData` 등), 할당 실패. 수집 진단은 `issues`로 낸다.

**시험**(PrefabEditor `PrefabApplyPlanTests.cpp`·`PrefabApplyLayerTests.cpp`, Core `ObjectRecordReferenceTests.cpp`, Prefab `PrefabCrossReferenceSlotTests.cpp`·저장 시험):

- Core:
  - `ObjectRecord_VisitRecordReferenceSlotsWalksRecord`: record 전체 자리 수·경로·배열 원소 index·weak, 이름 Map 값 자리는 addressable 거짓, null 콜백 `InvalidArgument`, 콜백 오류 전달.
  - `ObjectRecord_VisitUnitReferenceSlotsReportsPaths`: struct 단위의 경로가 단위 경로부터 시작, `MapValue` 단위는 addressable 거짓, 오류.
  - `ObjectRecord_VisitReferenceSlotsMapAndInstancedNotAddressable`: Map 값·Optional·InstancedStruct 안은 거짓, 그 밖 struct 배열 원소 멤버는 참, 이벤트 바인딩 대상은 weak도 addressable도 아님.
- Prefab: 기존 행 저장 시험(`PrefabSaveCrossReferenceTests`)이 공용 판정 뒤에도 그대로 통과한다. `PrefabCrossReferenceSlot_Judges`: 강한 단일·weak 단일·struct 멤버·ObjectRefArray 원소는 참이다. weak 불일치·Map·참조 아닌 끝·InstancedStruct·Required·attachParent·풀리지 않는 필드·빈 경로는 거짓이다.
- 분류:
  - `PrefabApply_ClassifyEntries`: Instance 범위 필드 `InstanceScope`, 앵커 있는 빈 경로 최상위 root relativeTransform `Placement`, Archetype 범위 필드(tickSettings)·평범한 값 `Applicable`, 밖 Actor SoftEntityId `External`, 인스턴스 노드 SoftEntityId `Applicable`. 층·경로 번호, 추적하지 않은 id `Unsupported`.
  - `PrefabApply_CarriedEntriesClassified`: 옮긴 고아가 `Carried`, 원형에 없는 주소의 경로 번호 `PrefabIssueNoPath`.
  - `PrefabApply_AttachedInstanceAndSkippedStates`: 부착 인스턴스 준비(`CapturePrefabPlacement`는 거부), Event 바인딩 차이가 `skippedStates`에 원래 코드로.
  - `PrefabApply_CrossLayerClassified`(층 원형 장면): 본문 → 층 추가 노드 행 자리 `Applicable`·링크, 층 → 본문 `CrossLayer`, 층 노드에 붙인 본문 추가 Component(attachParent) `CrossLayer`, 층 최상위 root relativeTransform `Applicable`, 층 표지, 닫힘이 `CrossLayer`를 끌면 실패, variant면 `CrossLayer` 없음.
- 닫힘:
  - `PrefabApply_SelectionPullsReferencedAdded`: 값 항목이 가리키는 추가 노드와 그 자손, (종류, 번호) 순.
  - `PrefabApply_SelectionClosesAddedSubtreeAndAncestors`: 자손·조상, 겹친 고르기, 빈 고르기 = `Applicable` 전부, 범위 밖·`CrossReference` 종류 `InvalidArgument`.
  - `PrefabApply_SelectionRejectsSkippedInClosure`: 직접 고른 비올림(External 추가 노드)은 빼고 진단, 값이 끌어오면 실패, 빈 고르기도 실패, 직접 고른 항목이 다시 끌려와도 진단 하나.
  - `PrefabApply_SoftEntityLinksAdded`: SoftEntityId가 추가 Actor를 가리키면 값 → 추가 링크, 고르기가 그 추가 노드를 끌어옴.

#### 16.29.11 PF7c1 층 나누기·주소 옮기기 구현 전 확인(개정 30)

16.28.4절·16.29.1절 R4·16.29.3절 S3을 구현 단위로 정한다. 입력은 16.29.10절 plan과 닫은 고르기다. 결과는 PF7c2 열기 apply 입력(16.28.6절)의 재료다.

**API**(PrefabEditor `PrefabApplyLayers.h`):

- `SplitPrefabApplyLayers(TypeRegistry&, const PrefabArchetype& archetype, const PrefabApplyPlan& plan, Span<const PrefabOverrideEntryRef> closed, PrefabApplyLayers& out, Array<PrefabOverrideIssue>* issues)`.
  - `archetype`은 plan을 만든 추적 항목의 원형 A다(층 원형이면 층 원형). `asset`·`resolvedRevision`이 plan과 다르면 `InvalidArgument`다.
  - `closed`는 `ClosePrefabApplySelection` 결과여야 한다: (종류, 번호) 오름차순·겹침 없음, 집합 네 종류, 범위 안, 모두 `Applicable`이다. 어기면 `InvalidArgument`(Error 로그)다.
  - 데이터만 본다(World 없음). 노드 타입은 병합처럼 A 본문 NodeTable과 추가 노드 `type`·소유 subobject 표에서 얻는다.
- `PrefabApplyLayers`: `variant`, `layers`(`PrefabApplyLayer` 목록), `crossFixes`(`PrefabApplyCrossFix` 목록).
  - `PrefabApplyLayer`: `head`(빈 Guid = 본문 층 — variant면 V 층 하나), `nestedAdded`(새 중첩 배치면 그 NestedInstance 항목의 `plan.set.added` 위치 + 1, 아니면 0), `set`(그 층 주소 체계로 옮긴 S_L).
  - `layers[0]`은 늘 본문 층이다(비어도 둔다). 나머지는 `head` GuidLess 순이고 고른 항목이 있는 층만 둔다(새 중첩 배치는 항목이 없어도 둔다).
- **공용 부품**: 병합의 노드 타입 표·추가 노드 타입·번호 다시 쓰기(스키마 걷기, 믿을 수 없으면 wire 훑기)를 PrefabEditor 내부 헤더 `PrefabOverrideRenumber.h`로 옮겨 병합과 나누기가 같이 쓴다.

**층 나누기**:

- 층 표지는 `plan.layers`다(16.29.10절). variant면 층은 하나다.
- 비variant에서 본문 층 NestedInstance 추가 항목(`parent` 0)은 본문 집합에 넣지 않는다. 그 NodeGuid를 `head`로 둔 층이 되고 `nestedAdded`가 그 항목을 가리킨다(16.28.6절 새 중첩 배치). transform·prefab은 PF7c2가 그 항목에서 읽는다.
- NestedInstance 추가 항목은 늘 `parent` 0이라(집합 검증) 본문 층이다. 중첩 층에 추가 중첩이 생기는 경우는 없다.
- variant면 NestedInstance 항목은 V 집합의 추가 항목으로 남는다. V에 이미 있는 G를 S가 다시 담는 경우(층 원형 수집은 G를 늘 낸다 — 15.29.15절)는 생기지 않는다(16.29.12절).

**주소 표**(층마다):

- 원형 칸: S 원형 칸 가운데 그 층의 고른 항목이 쓰는 칸만 S 순서로 둔다. 쓰는 칸은 값·key·삭제 주소, 추가 항목의 원형 부모, 값 payload·추가 record의 같은 층 참조 대상이다. 중첩 층은 경로 머리를 벗긴다(`([h] + rest, x)` → `(rest, x)`).
  - 고아 칸(옮긴 항목 주소, A에 없음)은 어느 층에도 넣지 않는다. 넣으면 중첩·variant 층 S_L을 O_i·V와 병합할 때 O 원형 칸도, O 추가 노드도, layer 노드도 아니라 입력 계약(16.29.7절)을 어긴다. 고른 항목은 `Applicable`이라 고아 칸을 쓰지 않는다. 쓰면 plan과 집합이 어긋난 계약 위반 `InvalidArgument`다.
  - 안 쓰는 칸을 넣지 않는 까닭: O_i에 없는 칸은 병합이 layer 전용 주소로 R에 더하고, 그러면 O 추가 번호가 밀려 O 항목 전부를 다시 쓴다(옛 버전 O 항목이면 피할 수 있는 `NeedsReview`).
- 추가 칸: 고른 추가 항목 가운데 그 층 것을 S 순서로 둔다(새 중첩 배치로 바뀐 NestedInstance는 뺀다).
- S 번호 → 층 번호 표를 층마다 만든다.

**항목 옮기기**:

- 값·key: 고른 것만, 주소를 층 번호로 옮긴다. 값 payload의 참조 번호는 아래 표로 다시 쓴다. key 값은 참조가 아니다. 고른 값·key 주소가 추가 노드면 그 추가 항목도 골라져 있어야 한다(새 중첩 배치가 되는 NestedInstance는 안 된다). 어기면 값이 조용히 사라지지 않게 `InvalidArgument`다(수집은 추가 주소에 값을 내지 않는다).
- 추가: `parent`를 층 번호로 옮긴다. 고른 추가 항목의 부모가 추가 노드면 그 부모도 골라져 있어야 한다(닫힘이 조상을 끈다 — 어기면 `InvalidArgument`). record 참조 번호는 아래 표로 다시 쓴다.
- 삭제: 그 층 원형 칸 번호로 옮기고 정렬한다.
- typeVersions: 그 층 항목 노드 타입(원형 노드 타입, 추가 Object `type`, 추가 DeclaredSubobject의 소유 표 타입)의 S 행만 둔다. 상관없는 타입 행이 병합의 타입 단위 충돌(16.29.2절 R1)을 일으키지 않게 한다.
- 결과 집합은 값·key를 수집 순서로 정렬하고 `ValidatePrefabOverrideSet(Caller)`로 확인한다.

**참조 번호**(16.28.4절 표):

| 대상 | 본문 층 항목 | 중첩 층 항목 |
|---|---|---|
| 같은 층 노드 | 그 층 번호 | 그 층 번호 |
| 본문 층 → 다른 층 노드 | 0과 교차 고침 하나 | — |
| 중첩 층 → 다른 층 노드 | — | 계약 위반 `InvalidArgument`(분류가 `CrossLayer`로 거른다) |
| 고르지 않은 추가 노드 | 계약 위반 `InvalidArgument`(닫힘이 끈다) | 같음 |

- variant면 층이 하나라 교차 고침이 없다.
- 스키마로 걸을 수 없는 항목(`unknownMembers` — variant에서만 `Applicable`로 온다)은 병합처럼 wire로 훑는다. 바뀔 번호가 있으면 `InvalidArgument`·`PrefabOverrideNeedsReview`다.
- 타입을 모르는 값(노드 타입 lease 없음)은 자리를 걸을 수 없어 교차 고침을 만들지 못한다. 층 밖 참조가 있으면 번호 다시 쓰기의 wire 훑기가 바뀔 번호로 보고 `PrefabOverrideNeedsReview`로 실패한다(진단 코드가 층 밖이 아니라 다시 쓰기 불안전이다).
- SoftEntityId는 바꾸지 않는다(16.29.3절 S3).

**교차 고침**(`PrefabApplyCrossFix` — 16.29.1절 R4의 행 재료):

- `referrer`: 본문 층 집합의 주소 번호(1부터)다. 값 항목은 그 주소, 추가 항목은 그 추가 노드 자신이다. PF7c2가 놓기 결과 handle·본문 노드 번호로 바꿔 `PrefabCrossReference` 행으로 만든다.
- `path`: 자리 경로(`LevelExpandedReferenceStep` — 필드, Index면 `indexed`·`index`)다. Core 참조 자리 걷기의 경로 그대로다.
- `target`: P' frame 대상 주소다. 원형 노드면 A 주소 그대로(`([N_i] + rest, x)`), 추가 노드면 `([h], X)`(h = 그 노드 층 머리)다.
- `weak`: 자리의 weak 여부다.
- 자리가 `addressable` 거짓이면 계약 위반 `InvalidArgument`다(분류가 `CrossLayer`로 거른다).
- 목록은 (referrer, path) 순이다.

**닫힘 보강**(16.29.10절 고르기 닫힘에 더함): 항목의 층 머리가 S의 NestedInstance 추가 항목 NodeGuid면 그 추가 항목을 끌어온다(값·key·추가·삭제 모두, variant 포함). 그 층 노드는 G가 있어야 있다.

**오류**: 위 계약 위반 `InvalidArgument`(Error 로그와 그 항목의 `PrefabApplySkipped` 진단), 층 머리가 S NestedInstance인데 그 항목을 고르지 않음 `InvalidArgument`, `PrefabOverrideNeedsReview`, 노드 타입 lease 실패, 할당 실패. 실패하면 `out`은 빈다.

**시험**(PrefabEditor `PrefabApplyLayerSplitTests.cpp` — 본문 장면, `PrefabApplyLayerTests.cpp` — 층 원형 장면):

- `PrefabApplySplit_BodyCompactsAddedNodes`: 추가 Actor 둘 가운데 값이 가리키는 하나만 고르면 본문 집합 추가 칸이 하나이고, 그 집합으로 원형을 spawn하면 값이 새로 만든 그 Actor를 가리킨다.
- `PrefabApplySplit_NestedLayerStripsPath`(층 원형 장면): 층 G 값·추가 Component가 G 층 집합으로 가고 경로 머리가 벗겨지며 추가 노드 부모가 층 번호다. 본문 추가 Component의 층 참조는 0과 교차 고침 하나다. G는 `nestedAdded` 층이다.
- `PrefabApplySplit_VariantSingleLayer`: variant면 층 하나, 경로 그대로, NestedInstance가 추가 항목으로 남고 교차 고침이 없다.
- `PrefabApply_SelectionPullsAddedNested`: 층 G 값만 골라도 G 추가 항목이 끌려온다.
- `PrefabApplySplit_RejectsBadInput`: 순서가 틀린 closed·비올림 항목(External)·고르지 않은 추가 노드를 가리키는 값·다른 원형·고르지 않은 추가 노드 주소의 값은 `InvalidArgument`이고 out이 빈다.
- `PrefabApplySplit_SkipsOrphanSlots`(`PrefabApplyPlanTests.cpp` Carried 장면): 옮긴 고아 항목이 있어도 층 집합에 고아 주소가 없고 원형 칸은 고른 값이 쓰는 하나다. `NestedLayerStripsPath`도 G 층 원형 칸이 하나인지 본다.
- 병합의 공용 부품 이전은 기존 `PrefabMerge_*` 시험이 그대로 통과하는 것으로 본다.
