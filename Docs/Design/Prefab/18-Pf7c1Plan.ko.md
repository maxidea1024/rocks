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
