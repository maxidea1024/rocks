# prefab 설계 — PF7b 제자리 갱신 구현 명세

[목차](README.ko.md)

[15-Pf7Propagation](15-Pf7Propagation.ko.md) 16장의 계속이다(16.24절부터 — 500줄 넘어 나눔). 개정 기록은 16장 머리 기준일에 이어 쓴다.

### 16.24 PF7b 상세(개정 18)

기준: 16.4절 P7-D3, 16.8절 PF7b 메모. 이 절이 둘과 다르면 이 절이 맞다.

#### 16.24.1 규칙 — 원형 대 원형 차이에서 집합 단위를 뺀다

전파가 다시 spawn하는 다음 상태는 "새 원형 + S"다(S = fill 뒤 지금 상태를 옛 원형에 대고 Capture한 집합 — 16.20절). S는 정의상 지금 값이 옛 원형 값과 다른 단위를 모두 담는다(명시 override는 같아도 담는다). 그러므로 단위 u마다:

- u가 S에 있으면: 다시 spawn은 S의 값을 새 원형 위에 적용한다. 그 값은 지금 값이다(S가 지금 값에서 나왔다). **쓰지 않는다.**
- u가 S에 없으면: 지금 값은 옛 원형 값과 같고, 다시 spawn은 새 원형 값을 둔다. **옛 원형 값 ≠ 새 원형 값일 때만 새 원형 값을 쓴다.**

쓸 단위 = (옛 원형과 새 원형이 다른 단위) − (S의 단위)다. 인스턴스 객체를 인코딩하거나 임시 Registry에 다음 상태를 만들 필요가 없다. 일은 노드 수 × 원형에서 바뀐 단위 수에 비례한다. 16.8절 메모(임시 Registry 펼치기, 단위 인코딩 byte 비교, staged → live handle 표)는 이 규칙으로 바꾼다. 결과는 다시 spawn과 같고, 바뀐 단위만 쓰므로 객체 정체성·handle·선택·hook 상태·Transient 값이 남는다.

UE 대조(5.8.4, 16.3절과 같은 clone): `FPropertyNode::PropagatePropertyChange`(ED/PropertyEditor/Private/PropertyNode.cpp:4188)는 원형 인스턴스를 모아(`GetArchetypeInstances` :4215) 인스턴스의 지금 값이 옛 원형 값과 같을 때만(`ActualCurrentValue.Equals(PreviousValue)` :4297) 새 값을 넣는다(`ImportText_Direct` :4302). 이 절의 "S에 없는 단위 = 옛 원형과 같은 단위"가 그 비교다. Rocks는 S가 이미 비교 결과라 값을 다시 읽지 않는다.

#### 16.24.2 같은 구조 판정

옛 원형 A(추적 항목 `archetype` — spawn한 원형, 층 원형이면 층 원형)와 새 원형 B(준비의 `staged.archetype` — `Spawned()`)가 아래를 모두 만족하면 제자리, 아니면 다시 spawn이다. 판정은 쓰기 전에 끝낸다(결정적 — 같은 입력이면 같은 길).

- **C1 노드 표**: `NodeCount()`가 같고 노드 k마다 `NodeInfo()[k]`(NodeGuid·종류·SubobjectGuid), 본문 객체의 타입 TypeId·스키마 버전·Outer 번호, `NodePaths()[k]`가 같다. 추적 항목 `nodes`가 원형 노드 순서와 평행하므로 이 조건이 그 평행을 지킨다. 층 원형은 층 노드를 노드 표에 품으므로 따로 보지 않는다.
- **C2 경로 표**: `Paths()` 행 수와 행마다 `path`·`transforms`가 같다(root 앵커 frame이 같다 — 15.27절).
- **C3 쓰기 계획**: 아래 16.24.3절 계획이 바뀐 단위를 모두 제자리로 쓸 수 있다. 계획을 거부하는 단위가 하나라도 있으면 다시 spawn이다:
  - 구조 필드: setter 없는 ReadOnly(`attachParent`·`rootComponent`), 소유 목록 필드.
  - Event 필드.
  - 앵커 없는 최상위 root의 `relativeTransform`(되돌리기와 같은 거부 — 14.6절).
  - 재생하지 못하는 값: 정적 배열, struct 원소, 참조 원소 컨테이너, 비지 않은 InstancedStruct(되돌리기 `Unsupported`와 같다).

추가·삭제 노드는 보지 않는다. S의 추가·삭제는 지금 인스턴스에서 나왔고, C1로 원형 주소가 같으니 다시 spawn해도 같은 노드가 더해지고 지워진다. 적용하지 못한 항목(`unapplied`)도 같다: 고아는 C1로 그대로 고아이고, 검토(`typeVersions` 불일치)는 스키마 버전이 같아 그대로다.

#### 16.24.3 차이 찾기와 쓰기 계획

노드 k마다(추적 항목 `nodes[k]`가 null이면 건너뜀 — 지운 노드, 그 Outer 자손, 만들지 않은 노드):

1. A·B 본문의 노드 k Record에서 단위 값을 읽는다. 본문에 없는 단위는 노드 기준 Record에서 읽는다(되돌리기 `Reverter::ArchetypeUnit`과 같은 읽기). 노드 타입 lease로 `ForEachOverrideUnit` 단위마다 byte를 비교하고, key 단위 필드는 key마다 비교한다(수집 `CompareKeys` 규칙 — Name key는 컨테이너 동등 규칙). 참조 번호는 원형 노드 번호, SoftEntityId 값은 펼친 본문 frame의 주소 Entity다. C1로 A·B가 같은 번호 공간이라 byte 비교가 맞다.
2. 다른 단위 가운데 S가 담은 단위를 뺀다: 노드 k의 원형 주소(경로 표 행 + NodeGuid)를 주소로 둔 S 값 항목의 경로, key 항목의 (필드, key)다. 비Atomic struct 단위·key는 수집이 정규화한 단위라 경로가 그대로 맞는다. 명시 override는 S가 이미 담았다.
3. 남은 단위를 B 값으로 되돌리기 계획에 넣는다. 되돌리기 부품(`PrefabOverrideRevert.cpp` `Reverter`)의 3·4단계(거부 단위 검사, `PlanRevertTo`, 참조 → 추적 항목 handle, SoftEntityId → 이 인스턴스 파생 ID)를 원형 B로 쓴다. 부품을 "단위 여럿 계획"과 "계획 쓰기"로 나눠 PF4f 되돌리기와 공유한다. 되돌리기 공개 함수의 동작은 그대로다.

모든 노드를 계획한 뒤에 C3를 판정한다. 계획 거부가 하나라도 있으면 아무것도 쓰지 않고 다시 spawn으로 간다.

#### 16.24.4 쓰기와 추적 항목 갱신

- **쓰기**: 노드 순서, 최상위 필드마다 `ApplyRevert`다(setter 필드·컨테이너 재생은 그 필드째 원자). 경로 API를 거치므로 변경 통지(CU5)가 바뀐 단위에만 간다.
- **중간 실패**: 쓰기 검증(`CapacityExceeded`·`InvalidArgument`)이나 할당 실패로 중간에 멈출 수 있다. 그러면 Warning 로그(인스턴스, 노드, 경로, 오류)를 내고 그 인스턴스를 다시 spawn 묶음에 넣는다. S는 쓰기 전에 Capture했으므로 다시 spawn 결과가 맞다. 이미 쓴 단위는 다시 spawn이 덮는다.
- **추적 항목**: Prefab `PrefabWorld::RebindInstanceArchetype(id, SharedPtr<const PrefabArchetype> archetype)`를 새로 둔다. 쓰기가 성공하면 부른다. 항목 `archetype`·`resolvedRevision`(= `archetype->ResolvedRevision()`)만 바꾸고, C1(노드 표)을 스스로 다시 보아 어기면 `InvalidArgument`(계약 — Error 로그)다. 다음은 그대로다:
  - `overrides`·`added`: spawn에 준 집합. `unapplied`가 그 번호를 쓰고 `FindAddedSubobject`가 평행에 기댄다.
  - `nodes`·`actors`·`liveActors`·`transform`·`attachParent`·장부(원형 에셋 열쇠 — 같은 에셋).
  - 다음 수집은 지금 객체를 새 원형에 대고 비교하므로, 다시 spawn한 뒤의 수집과 같은 집합을 낸다.
- **저장**: 배치 기록 `baseRevision`은 Capture가 항목 `resolvedRevision`에서 읽는다(PrefabPlacementSync.cpp:74). 그래서 새 키가 기록된다.

#### 16.24.5 파이프라인 자리

- **판정 자리**: 준비(`StageRebase` — fill → `OwnRoots` → Capture S → 해석) 뒤, Level 묶음 전이다. 준비한 대상마다 대상 순서대로 판정·계획·쓰기를 한다. 제자리에 성공한 대상은 결과를 채우고 묶음에서 뺀다. Level 묶음은 다시 spawn 대상만 훑는다. 다시 spawn 대상이 없는 Level은 훑지 않는다(`bodyWalks`를 세지 않음).
- **함수**: `RebasePrefabInstance`·`RebasePrefabEditInstance`·`RebasePrefabWorldInstances`가 같은 판정을 쓴다. 세션 인스턴스도 제자리면 id가 그대로라 세션 hook(id 바꾸기·`Forget`)을 부르지 않는다.
- **되돌리기는 다시 spawn이다**: `RespawnPrefabPlacementInstance`·`RespawnPrefabEditInstance`(undo)에는 이 규칙이 맞지 않는다. 규칙의 전제(S = Capture(지금, 옛 원형))가 없다. undo 상태의 집합은 전파 전 원형에 대고 뽑았고, 지금 값이 그 집합과 같다는 보장이 없다. 원형 값과 같아 지금 Capture에서 빠진 override 단위가 그 예다.
- **강제 다시 spawn 옵션**: `PrefabRebaseOptions::respawnOnly`(기본 거짓)를 둔다. 참이면 판정 없이 다시 spawn이다(편집기 "인스턴스 다시 불러오기" — UE `UpdateLevelInstanceFromWorldAsset`의 강제 다시 로드, 16.3절). P7-D3의 "호출자가 고르지 않는다"를 고친다: 기본은 결정적 선택이고, 호출자는 강제 다시 spawn만 고른다.

#### 16.24.6 결과·계수·로그

- `PrefabRebaseResult::inPlace`(bool)를 둔다. 제자리면 참이고 `current == old`, `rebased` 참, `before`는 그대로 채운다(undo는 다시 spawn으로 되돌린다).
- `PrefabRebaseStats::inPlace`: 제자리 수. `rebased`는 제자리와 다시 spawn을 함께 센다. `bodyWalks`는 다시 spawn 묶음 훑기만 센다.
- 판정이 다시 spawn으로 가면 Verbose 로그로 까닭(C1·C2·C3 가운데 어느 것, C3면 노드·경로)을 남긴다. 정상 선택이라 Warning이 아니다. 중간 쓰기 실패는 Warning이다(16.24.4절).

#### 16.24.7 단계

PF7b 하나로 둔다:

- Prefab: `RebindInstanceArchetype`, C1·C2 판정 공용 함수 `SamePrefabArchetypeShape(A, B)`(공개 — 편집기와 시험이 쓴다).
- PrefabEditor: 되돌리기 `Reverter` 나누기, Private `PrefabInPlaceUpdate`(차이·계획·쓰기), 파이프라인 연결, 옵션·결과·계수.
- 기존 PF7a2 시험 가운데 다시 spawn(새 id·훑기 수)을 단언하는 것은 `respawnOnly`를 켠다. 값만 바꾼 원형 갱신은 이제 제자리로 가기 때문이다.

#### 16.24.8 시험

- 제자리 기본:
  - `PrefabInPlace_ValueChangeKeepsHandles`: 원형 값 하나를 바꿔 전파 → id·노드 handle 그대로, 값 갱신, `inPlace` 1, `bodyWalks` 0.
  - `PrefabInPlace_OverriddenUnitKept`: 인스턴스가 override한 단위는 원형이 바뀌어도 지금 값이다.
  - `PrefabInPlace_ExplicitSameValueKept`: 원형과 같은 값의 명시 override 단위는 새 원형 값으로 바뀌지 않는다.
  - `PrefabInPlace_UnchangedUnitNotWritten`: 원형에서 바뀌지 않은 단위는 통지가 없다(CU5 관찰자가 바뀐 단위만 본다).
  - `PrefabInPlace_TransientStateKept`: Transient 값과 바깥 weak 참조가 남는다.
- 값 종류:
  - `PrefabInPlace_ReferenceUnit`: 원형 참조가 다른 노드로 바뀌면 그 노드의 지금 handle을 가리킨다.
  - `PrefabInPlace_ReferenceToRemovedNode`: 인스턴스가 지운 노드를 가리키게 바뀌면 null이다.
  - `PrefabInPlace_SoftEntityId`: 원형 SoftEntityId가 바뀌면 이 인스턴스 파생 ID다(중첩 주소 포함).
  - `PrefabInPlace_KeyedContainer`: 원형 Map key 더하기·지우기·값 바꾸기, 인스턴스 key override는 남는다.
  - `PrefabInPlace_SetterField`: setter 필드는 setter로 한 번 쓴다.
- 건너뛰기:
  - `PrefabInPlace_RemovedNodeSkipped`: 인스턴스가 지운 노드의 원형 값이 바뀌어도 오류 없이 건너뛴다.
  - `PrefabInPlace_AddedNodeUntouched`: 추가 노드 값은 그대로다.
- 다시 spawn으로 가는 경우(각각 새 id, `inPlace` 0, Verbose 로그):
  - `PrefabInPlace_NodeAddedRespawns`: 원형에 노드를 더함(C1).
  - `PrefabInPlace_NodeTypeChangedRespawns`: 노드 타입이 바뀜(C1).
  - `PrefabInPlace_NestedTransformRespawns`: 중첩 배치 transform이 바뀜(C2).
  - `PrefabInPlace_AttachParentRespawns`: 원형 부착이 바뀜(C3 구조 필드).
  - `PrefabInPlace_EventBindingRespawns`: 원형 이벤트 연결이 바뀜(C3 Event).
  - `PrefabInPlace_RespawnOnlyOption`: 값만 바뀌어도 옵션이 다시 spawn한다.
- 묶음·세션:
  - `PrefabInPlace_LayeredInstance`: 층 원형 인스턴스(추가 중첩)가 층 prefab 값 변경에 제자리다.
  - `PrefabInPlace_SessionInstance`: 세션 variant·중첩이 제자리면 `Variant()`·`Nested()`가 그대로다.
  - `PrefabInPlace_MixedLevelGroup`: 한 Level에 제자리 둘과 다시 spawn 하나 → 훑기 1, 본문 참조가 셋 모두에 맞다.
  - `PrefabInPlace_AllInPlaceNoWalk`: 모두 제자리면 훑기 0이다.
- 뒤 확인:
  - `PrefabInPlace_UndoRespawns`: before로 `RespawnPrefabPlacementInstance` → 옛 값, 새 id.
  - `PrefabInPlace_SaveWritesNewRevision`: 제자리 뒤 저장 sync 기록의 `baseRevision`이 새 키다.
  - `PrefabInPlace_CollectMatchesRespawn`: 같은 장면을 제자리·강제 다시 spawn으로 각각 전파한 뒤 수집 집합이 같다.
  - `PrefabPlacement_RebindRejectsShape`: `RebindInstanceArchetype`에 노드 표가 다른 원형 → `InvalidArgument`.

#### 16.24.9 한계

- 쓰기 중간 실패(16.24.4절)를 결정적으로 만들 fixture가 없을 수 있다. 그러면 구현 단계에서 빈틈으로 적는다.
- 제자리는 Transient·복제 제외 필드의 지금 값을 남긴다. 다시 spawn은 생성자 값으로 되돌린다. 이 차이는 의도다(상태 유지 — UE 편집기 전파와 같다).
