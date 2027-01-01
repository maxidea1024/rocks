# prefab 설계 — PF7b 제자리 갱신 구현 명세

[목차](README.ko.md)

[15-Pf7Propagation](15-Pf7Propagation.ko.md) 16장의 계속이다(16.24절부터 — 500줄 넘어 나눔). 개정 기록은 16장 머리 기준일에 이어 쓴다.

### 16.24 PF7b 상세(개정 18)

기준: 16.4절 P7-D3, 16.8절 PF7b 메모. 이 절이 둘과 다르면 이 절이 맞다.

#### 16.24.1 규칙 — 원형 대 원형 차이에서 집합 단위를 뺀다

전파가 다시 spawn하는 다음 상태는 "새 원형 + S"다(S = fill 뒤 지금 상태를 옛 원형에 대고 Capture한 집합 — 16.20절). S는 정의상 지금 값이 옛 원형 값과 다른 단위를 모두 담는다(명시 override는 같아도 담는다). 그러므로 단위 u마다:

- u가 S에 있으면: 다시 spawn은 S의 값을 새 원형 위에 적용한다. 그 값은 지금 값이다(S가 지금 값에서 나왔다). **쓰지 않는다.**
- u가 S에 없으면: 지금 값은 옛 원형 값과 같고, 다시 spawn은 새 원형 값을 둔다. **옛 원형 값 ≠ 새 원형 값일 때만 새 원형 값을 쓴다.**

쓸 단위 = (옛 원형과 새 원형이 다른 단위) − (S의 단위)다. 인스턴스 객체를 인코딩하거나 임시 Registry에 다음 상태를 만들 필요가 없다. 일은 노드 수 × 원형에서 바뀐 단위 수에 비례한다. 16.8절 메모(임시 Registry 펼치기, 단위 인코딩 byte 비교, staged → live handle 표)는 이 규칙으로 바꾼다.

**같다의 뜻**: 제자리 결과와 다시 spawn 결과는 (1) 다음 수집 집합(저장 기록)이 같고 (2) override 단위·key마다 값이 같다. 다음은 같음에 넣지 않는다:

- key 컨테이너(Map·Set)의 원소 순서: 수집·적용이 key마다 보므로 의미로 보지 않는다. B가 순서만 바꾸면 쓰지 않는다. B가 더한 key는 지금 컨테이너 끝에 들어간다.
- 수집이 단위가 아닌 값: Transient, 복제 제외(`PrefabSpawnSkippedFlags`), Actor `entityGuid`, 소유 목록. 제자리는 지금 값을 남긴다(상태 유지 — 의도).

전제는 **S가 인스턴스 상태를 다 담았다**는 것이다. 수집이 진단만 하고 기록하지 못한 상태가 있으면 "S에 없는 단위 = 옛 원형과 같은 단위"가 깨진다. 그래서 그 인스턴스는 다시 spawn으로 보낸다(C4).

바뀐 단위만 쓰므로 객체 정체성·handle·선택·hook 상태가 남는다.

UE 대조(5.8.4, 16.3절과 같은 clone): `FPropertyNode::PropagatePropertyChange`(ED/PropertyEditor/Private/PropertyNode.cpp:4188)는 원형 인스턴스를 모아(`GetArchetypeInstances` :4215) 인스턴스의 지금 값이 옛 원형 값과 같을 때만(`ActualCurrentValue.Equals(PreviousValue)` :4297) 새 값을 넣는다(`ImportText_Direct` :4302). 이 절의 "S에 없는 단위 = 옛 원형과 같은 단위"가 그 비교다. Rocks는 S가 이미 비교 결과라 값을 다시 읽지 않는다. UE는 배열·Map·Set 원소가 바뀌면 부모 컨테이너 통째를 텍스트로 비교한다(:4285-4297). Rocks는 key 단위로 나눠 비교하므로 더 잘게 나뉜다.

#### 16.24.2 같은 구조 판정

옛 원형 A(추적 항목 `archetype` — spawn한 원형, 층 원형이면 층 원형)와 새 원형 B(준비의 `staged.archetype` — `Spawned()`)가 아래를 모두 만족하면 제자리, 아니면 다시 spawn이다. 판정은 쓰기 전에 끝낸다(결정적 — 같은 입력이면 같은 길).

- **C1 노드 표**: `NodeCount()`가 같고 노드 k마다 `NodeInfo()[k]`(NodeGuid·종류·SubobjectGuid), 본문 객체의 타입 TypeId·스키마 버전·Outer 번호, `NodePaths()[k]`가 같다. 추적 항목 `nodes`가 원형 노드 순서와 평행하므로 이 조건이 그 평행을 지킨다. 층 원형은 층 노드를 노드 표에 품으므로 따로 보지 않는다.
- **C2 경로 표**: `Paths()` 행 수와 행마다 `path`·`transforms`가 같다(root 앵커 frame이 같다 — 15.27절). 층 원형의 층 경로 행도 `Paths()`에 있으므로 함께 본다.
- **C4 S가 상태를 다 담음**: S Capture가 아래 둘 가운데 하나라도 내면 다시 spawn이다.
  - body 진단(`PrefabOverrideIssue::entry == PrefabOverrideBodyEntry`). 수집이 기록하지 않고 진단만 하는 상태 전부다(PrefabOverrideCollect.cpp `AddBodyIssue`):
    - rootComponent를 바꿈.
    - 원형에서 붙어 있던 root를 앵커 없이 뗌(그 relative는 월드 값).
    - 최상위 root를 인스턴스 노드에 붙임.
    - 지운 노드·빼낸 객체를 가리키는 참조.
    - 기록할 수 없는 명시 단위·key.
    - Event 연결을 바꿈.
  - 앵커 frame 불일치 Warning(`frameMismatches_` — 다시 spawn이 자리를 바꾼다).

  이 판정에 쓰려고 Capture는 `options.issues`와 상관없이 진단을 준비 칸에 모은다. 결과에 붙이는 것은 지금처럼 옵션이 켜졌을 때뿐이다. frame 불일치 수는 수집 출력으로 내보낸다(구현에서 `PrefabCollectInput`에 출력 칸을 더한다).
- **C3 쓰기 계획**: 아래 16.24.3절 계획이 바뀐 단위를 모두 제자리로 쓸 수 있다. 계획을 거부하는 단위가 하나라도 있으면 다시 spawn이다:
  - 구조 필드: setter 없는 ReadOnly(`attachParent`·`rootComponent`), 소유 목록 필드.
  - Event 필드.
  - 앵커 없는 최상위 root의 `relativeTransform`(되돌리기와 같은 거부 — 14.6절).
  - 되돌리지 못하는 값(되돌리기 `Unsupported`와 같다): 강한 참조를 담은 컨테이너와 정적 배열, 복사할 수 없는 NATIVE 멤버를 담은 값, 담긴 형식이 등록되지 않은 값. struct 원소 배열(묶음 저장 배열 포함), struct 값 Map, 정적 배열, InstancedStruct, 매개변수 묶음은 제자리에서 쓴다(개정 197 — [값 통째 되돌리기](../WholeValueRevert.ko.md)).

  Actor `entityGuid`와 소유 목록 필드는 차이에서 뺀다. spawn이 정하는 값이고 C1이 노드·선언 subobject를 이미 맞췄다. 복제 제외·Transient 필드는 본문에 없어 차이 후보가 아니다. 앵커 없이 뗀 root는 C4가 먼저 걸러 C3에 오지 않는다.

추가·삭제 노드는 보지 않는다. S의 추가·삭제는 지금 인스턴스에서 나왔고, C1로 원형 주소가 같으니 다시 spawn해도 같은 노드가 더해지고 지워진다. 적용하지 못한 항목(`unapplied`)도 같다: 고아는 C1로 그대로 고아이고, 검토(`typeVersions` 불일치)는 스키마 버전이 같아 그대로다.

#### 16.24.3 차이 찾기와 쓰기 계획

노드 k마다(추적 항목 `nodes[k]`가 null이면 건너뜀 — 지운 노드, 그 Outer 자손, 만들지 않은 노드):

1. A·B 본문의 노드 k Record에서 단위 값을 읽는다. 본문에 없는 단위는 노드 기준 Record에서 읽는다(되돌리기 `Reverter::ArchetypeUnit`과 같은 읽기). 노드 타입 lease로 `ForEachOverrideUnit` 단위마다 byte를 비교하고, key 단위 필드는 key마다 비교한다(수집 `CompareKeys` 규칙 — Name key는 컨테이너 동등 규칙). 참조 번호는 원형 노드 번호, SoftEntityId 값은 펼친 본문 frame의 주소 Entity다. C1로 A·B가 같은 번호 공간이라 byte 비교가 맞다.
2. 다른 단위 가운데 S가 덮는 단위를 뺀다. S 항목은 노드 k의 원형 주소(경로 표 행 + NodeGuid)를 주소로 둔 것만 본다. 맞추는 규칙은 수집 정규형과 같다:
   - **값 항목**: 경로가 차이 단위와 같거나 그 접두면 덮는다. key 필드를 통째로 기록한 항목(wire가 다르거나 원형에 없는 key 필드 — 수집이 필드 단위로 기록)은 그 필드의 모든 key 차이를 덮는다.
   - **key 항목**: 넣기·쓰기와 지우기 모두 (필드, key)로 덮는다. key 같음은 수집 `CompareKeys`와 같은 컨테이너 동등 규칙(`detail::SamePathKey` — Name은 대소문자 무시)이다. 예: B가 key "Foo"를 더하고 인스턴스가 "foo"를 기록했으면 덮는다(인스턴스 값을 지키고 B의 "Foo"를 넣지 않는다).
   - **명시 override**: S가 이미 담았다.
3. 남은 단위를 B 값으로 되돌리기 계획에 넣는다. 되돌리기 부품(`PrefabOverrideRevert.cpp` `Reverter`)의 3·4단계(거부 단위 검사, `PlanRevertTo`, 참조 → 추적 항목 handle, SoftEntityId → 이 인스턴스 파생 ID)를 쓴다. **`Reverter`는 원형 B로 만든다** — `RemapEntities`가 `archetype_.NodeEntity`를, `IsTopRoot`가 원형 부착을 읽는다. 부품을 "단위 여럿 계획"과 "계획 쓰기"로 나눠 PF4f 되돌리기와 공유한다. 되돌리기 공개 함수의 동작은 그대로다.

모든 노드를 계획한 뒤에 C3를 판정한다. 계획 거부가 하나라도 있으면 아무것도 쓰지 않고 다시 spawn으로 간다.

#### 16.24.4 쓰기와 추적 항목 갱신

- **쓰기**: 노드 순서, 최상위 필드마다 `ApplyRevert`다(setter 필드·컨테이너 재생은 그 필드째 원자). 경로 API를 거치므로 변경 통지(CU5)가 바뀐 단위에만 간다.
- **중간 실패**: 쓰기 검증(`CapacityExceeded`·`InvalidArgument`)이나 할당 실패로 중간에 멈출 수 있다. 그러면 Warning 로그(인스턴스, 노드, 경로, 오류)를 낸다. 그 인스턴스는 판정 루프 안에서, Level 묶음을 만들기 전에 다시 spawn 대상으로 돌린다. S는 쓰기 전에 Capture했으므로 다시 spawn 결과가 맞다. 다만 이미 쓴 단위의 변경 통지는 먼저 나가고, 그 뒤 객체가 파괴·재생성된다. 관찰자는 중간 상태를 본다(통지는 되돌리지 않는다). 계수는 한 번이다: `inPlace`는 쓰기에 성공했을 때만 세고, `rebased`는 다시 spawn이 성공할 때 센다.
- **추적 항목**: Prefab `PrefabWorld::RebindInstanceArchetype(id, SharedPtr<const PrefabArchetype> archetype)`를 새로 둔다. 쓰기가 성공하면 부른다. 항목 `archetype`·`resolvedRevision`(= `archetype->ResolvedRevision()`)만 바꾸고, C1(노드 표)을 스스로 다시 보아 어기면 `InvalidArgument`(계약 — Error 로그)다. 다음은 그대로다:
  - `overrides`·`added`: spawn에 준 집합. `unapplied`가 그 번호를 쓰고 `FindAddedSubobject`가 평행에 기댄다.
  - `nodes`·`actors`·`liveActors`·`transform`·`attachParent`·장부(원형 에셋 열쇠 — 같은 에셋).
  - 다음 수집은 지금 객체를 새 원형에 대고 비교하므로, 다시 spawn한 뒤의 수집과 같은 집합을 낸다.
  - `overrides`는 "spawn 입력 기록"일 뿐 "지금 override 표시"가 아니다(규칙). 읽는 곳은 모두 입력 기록으로 읽는다:
    - Capture의 `carried.set`·`spawned`(PrefabPlacementSync.cpp:86-88, PrefabNestedEdit.cpp:714).
    - 층 빼기의 added 평행 검사(PrefabNestedEdit.cpp:531).
    - 고아 지우기(PrefabOverrideRevert.cpp:571).
    - 추가 subobject 찾기(PrefabSpawn.cpp:134).

    층 원형의 NestedInstance 목록도 맞는다. S는 `spawned` 순서대로 NestedInstance를 다시 내므로, S로 해석한 B의 층 표가 `overrides`의 NestedInstance 목록과 같다. 지금 override를 보여 줄 UI는 수집 결과를 쓴다.
- **저장**: 배치 기록 `baseRevision`은 Capture가 항목 `resolvedRevision`에서 읽는다(PrefabPlacementSync.cpp:74). 그래서 새 키가 기록된다.

#### 16.24.5 파이프라인 자리

- **판정 자리**: 준비(`StageRebase` — fill → `OwnRoots` → Capture S → 해석) 뒤, Level 묶음 전이다. 준비한 대상마다 대상 순서대로 판정·계획·쓰기를 한다. 제자리에 성공한 대상은 결과를 채우고 묶음에서 뺀다. Level 묶음은 다시 spawn 대상만 훑는다. 다시 spawn 대상이 없는 Level은 훑지 않는다(`bodyWalks`를 세지 않음).
- **함수**: `RebasePrefabInstance`·`RebasePrefabEditInstance`·`RebasePrefabWorldInstances`가 같은 판정을 쓴다. 세션 인스턴스도 제자리면 id가 그대로라 세션 hook(id 바꾸기·`Forget`)을 부르지 않는다.
- **되돌리기는 다시 spawn이다**: `RespawnPrefabPlacementInstance`·`RespawnPrefabEditInstance`(undo)에는 이 규칙이 맞지 않는다. 규칙의 전제(S = Capture(지금, 옛 원형))가 없다. undo 상태의 집합은 전파 전 원형에 대고 뽑았고, 지금 값이 그 집합과 같다는 보장이 없다. 원형 값과 같아 지금 Capture에서 빠진 override 단위가 그 예다.
- **강제 다시 spawn 옵션**: `PrefabRebaseOptions::respawnOnly`(기본 거짓)를 둔다. 참이면 판정 없이 다시 spawn이다(편집기 "인스턴스 다시 불러오기" — UE `UpdateLevelInstanceFromWorldAsset`의 강제 다시 로드, 16.3절). P7-D3의 "호출자가 고르지 않는다"를 고친다: 기본은 결정적 선택이고, 호출자는 강제 다시 spawn만 고른다.

#### 16.24.6 결과·계수·로그

- `PrefabRebaseResult::inPlace`(bool)를 둔다. 제자리면 참이고 `current == old`, `rebased` 참, `before`는 그대로 채운다(undo는 다시 spawn으로 되돌린다).
- `PrefabRebaseStats::inPlace`: 제자리 수. `rebased`는 제자리와 다시 spawn을 함께 센다. `bodyWalks`는 다시 spawn 묶음 훑기만 센다.
- 판정이 다시 spawn으로 가면 Debug 로그로 까닭(C1·C2·C3·C4 가운데 어느 것, C3면 노드)을 남긴다(Rocks 로그에는 Verbose 단계가 없다 — 16.26절). 정상 선택이라 Warning이 아니다. 중간 쓰기 실패는 Warning이다(16.24.4절).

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
  - `PrefabInPlace_NameKeyCase`: B가 Name key "Foo"를 더하고 인스턴스가 "foo"를 기록했으면 인스턴스 값이 남고 "Foo"는 들어오지 않는다.
  - `PrefabInPlace_KeyFieldWholeEntryCovers`: key 필드를 통째로 기록한 S 항목은 그 필드의 key 차이를 모두 덮는다.
  - `PrefabInPlace_InstanceRemovedKeyKept`: 인스턴스가 지운 key를 B가 바꿔도 지운 채로 남는다.
  - `PrefabInPlace_KeyOrderOnly`: B가 key 순서만 바꾸면 쓰기·통지가 없다.
  - `PrefabInPlace_AnchoredRootTransform`: 앵커 있는 최상위 root의 원형 relativeTransform이 바뀌면 prefab 공간 값이 들어가 월드 자리가 다시 spawn과 같다.
  - `PrefabInPlace_CrossReferenceTarget`: 본문 → 중첩 교차 참조 대상이 바뀌면 새 대상 노드를 가리킨다.
  - `PrefabInPlace_LayeredOverlap`: 층 prefab 값 변경과 인스턴스 override가 같은 단위에 겹치면 override가 남는다.
- 건너뛰기:
  - `PrefabInPlace_RemovedNodeSkipped`: 인스턴스가 지운 노드의 원형 값이 바뀌어도 오류 없이 건너뛴다.
  - `PrefabInPlace_AddedNodeUntouched`: 추가 노드 값은 그대로다.
- 다시 spawn으로 가는 경우(각각 새 id, `inPlace` 0, Debug 까닭 로그):
  - `PrefabInPlace_NodeAddedRespawns`: 원형에 노드를 더함(C1).
  - `PrefabInPlace_NodeTypeChangedRespawns`: 노드 타입이 바뀜(C1).
  - `PrefabInPlace_NestedTransformRespawns`: 중첩 배치 transform이 바뀜(C2).
  - `PrefabInPlace_AttachParentRespawns`: 원형 부착이 바뀜(C3 구조 필드).
  - `PrefabInPlace_EventBindingRespawns`: 원형 이벤트 연결이 바뀜(C3 Event).
  - `PrefabInPlace_RespawnOnlyOption`: 값만 바뀌어도 옵션이 다시 spawn한다.
  - `PrefabInPlace_DetachedRootRespawns`: 앵커 없이 뗀 root가 있는 인스턴스는 원형 relativeTransform이 바뀌면 다시 spawn이다(C4).
  - `PrefabInPlace_BodyIssueRespawns`: 인스턴스가 Event 연결이나 rootComponent를 바꾸면 원형이 같은 값만 바꿔도 다시 spawn이다(C4).
- 묶음·세션:
  - `PrefabInPlace_LayeredInstance`: 층 원형 인스턴스(추가 중첩)가 층 prefab 값 변경에 제자리다.
  - `PrefabInPlace_SessionInstance`: 세션 variant·중첩이 제자리면 `Variant()`·`Nested()`가 그대로다.
  - `PrefabInPlace_MixedLevelGroup`: 한 Level에 제자리 둘과 다시 spawn 하나 → 훑기 1, 본문 참조가 셋 모두에 맞다.
  - `PrefabInPlace_AllInPlaceNoWalk`: 모두 제자리면 훑기 0이다.
- 뒤 확인:
  - `PrefabInPlace_UndoRespawns`: before로 `RespawnPrefabPlacementInstance` → 옛 값, 새 id.
  - `PrefabInPlace_SaveWritesNewRevision`: 제자리 뒤 저장 sync 기록의 `baseRevision`이 새 키다.
  - `PrefabInPlace_CollectMatchesRespawn`: 같은 장면을 제자리·강제 다시 spawn으로 각각 전파한 뒤 수집 집합이 같고, override 단위마다 지금 값이 같다.
  - `PrefabInPlace_WriteFailureFallsBack`: 할당 실패를 주입할 길이 있으면 중간 쓰기 실패 → Warning·다시 spawn, 계수 한 번. 없으면 빈틈으로 적는다.
  - `PrefabPlacement_RebindRejectsShape`: `RebindInstanceArchetype`에 노드 표가 다른 원형 → `InvalidArgument`.

#### 16.24.9 한계

- 쓰기 중간 실패(16.24.4절)를 결정적으로 만들 fixture가 없을 수 있다. 그러면 구현 단계에서 빈틈으로 적는다.
- 제자리는 Transient·복제 제외 필드의 지금 값을 남긴다. 다시 spawn은 생성자 값으로 되돌린다. 이 차이는 의도다(상태 유지 — UE 편집기 전파와 같다).
- 수집이 진단만 하는 상태(C4)가 있는 인스턴스는 지금처럼 다시 spawn이 그 상태를 잃는다(PF7a2와 같다).

### 16.25 PF7b 상세 교차검증 반영(개정 19)

교차검증(필수 1·권장 5·사소 4)을 16.24절 본문에 반영했다:

- 필수 M1: 앵커 없이 뗀 root에 B의 부모 기준 relativeTransform을 쓸 수 있었다. C4(S가 상태를 다 담음 — body 진단·frame 불일치면 다시 spawn)를 더해 막았다. 시험 `DetachedRootRespawns`.
- 권장:
  - R1: 같음의 뜻을 "다음 수집 집합 + override 단위 값"으로 정했다. 수집이 못 담는 상태는 C4로 다시 spawn한다.
  - R2: S 덮기 규칙을 정했다 — 접두 덮기, key 필드 통째 항목, key 지우기, `SamePathKey`.
  - R3: key 컨테이너 순서는 의미로 보지 않는다.
  - R4: 중간 실패의 통지, 묶음 전 되돌림, 계수 한 번.
  - R5: `overrides`는 spawn 입력 기록이라는 규칙과 읽는 곳 목록, 층 표 정합.
- 사소: S1 `entityGuid`·소유 목록은 차이에서 뺌, S2 `Reverter`는 B로 만듦, S3 C2에 층 경로 행, S4 Verbose 까닭에 C4. UE 컨테이너 통째 비교(:4285-4297)와의 차이를 적었다.
- 시험 열을 더했다(모두 서른여섯).

### 16.26 PF7b 구현(개정 20)

16.24·16.25절대로 구현했다. 문서와 달라진 점과 구현에서 정한 점:

- **로그 단계**: Rocks 로그에는 Verbose가 없어 다시 spawn 까닭은 `Log::Debug`(범주 `LogPrefabInPlace`)다. 까닭 문구는 C1/C2(노드 표·경로 표), C1(집합 주소 수), C3(Event 차이, 새 원형에 값 없음, key 필드 통째 변경 + 인스턴스 key 기록, spawn이 정하는 필드, 최상위 root 부착·앵커 없는 transform, 제자리로 못 쓰는 구조 필드·값), C4(body 진단, frame 불일치)로 나눈다. C3 까닭에는 노드 번호를 붙인다. C4 까닭에는 진단 코드를 붙이지 않는다(진단은 결과 `issues`나 Warning 로그로 따로 나간다).
- **되돌리기 부품 나누기**: `PrefabOverrideRevert.cpp`의 `Reverter`를 Private `PrefabRevertPlanner`(namespace `prefab_editor_detail`)로 옮겼다. 거부 종류는 `PrefabRevertRejection { None, SpawnField, TopRoot, Unplannable }`다. 공개 되돌리기는 거부를 예전 오류·진단 코드로 바꾸고, 제자리 갱신은 거부를 다시 spawn 까닭으로 바꾼다. 같은 노드·같은 최상위 필드의 계획은 하나로 합쳐 한 번 쓴다.
- **판정 순서**: `UpdatePrefabInstanceInPlace`는 모양(C1·C2 `SamePrefabArchetypeShape`) → body 진단 → frame 불일치 → 차이 계획(C3) → 쓰기 → `RebindInstanceArchetype` 순이다. 계획 단계의 거부가 아닌 오류(할당 실패, 원형 값을 못 읽는 `CorruptData`)는 다시 spawn으로 돌리지 않고 그 인스턴스의 실패로 남긴다(쓰기 전이라 상태 불변). 쓰기·재결합 실패만 Warning 뒤 다시 spawn이다.
- **추가 Actor(fill `addedRoots`)**: 제자리 갱신은 fill이 준 Actor를 추가 노드로 바꾸지 않고 그대로 둔다(같은 handle·값). 그 Actor는 S Capture에 추가 노드로 들어가므로, 저장 sync·다음 Capture가 지금처럼 추가 노드로 기록한다. 추적 항목 `overrides.added`는 spawn 입력 기록 규칙(16.24.4절)대로 바뀌지 않는다.
- **`FindPrefabNode` 고침**: 노드 생존을 `GetOrigin`(파괴 요청 뒤 회수 전에도 성공)으로 보던 것을 `InspectLifecycle`(Alive만)로 바꿨다. 주석("파괴됨 Destroyed")과 수집 판정(`Resolve`)이 같은 뜻이 됐다. `Settle` 뒤 지운 노드를 찾으면 이제 `Destroyed`다.
- **수집 출력**: `PrefabCollectInput::frameMismatches`·`PrefabPlacementCaptureInput::frameMismatches`(null 가능)를 더했다. 준비(`PreparePrefabRespawn`)가 S Capture의 수를 `PrefabRespawnPrepared::frameMismatches`에 담는다.
- **기존 시험**: 다시 spawn 동작(새 id·훑기 수·fill Actor를 추가 노드로)을 보는 PF7a2 시험은 `RespawnOnlyOptions()`(`respawnOnly` 참)를 쓴다. 키만 보는 시험은 그대로 두었고 이제 제자리로 지난다.
- **시험**: `PrefabInPlaceTests.cpp`(제자리 기본·값 종류·건너뛰기 열다섯)와 `PrefabInPlaceRespawnTests.cpp`(다시 spawn 여덟·묶음·세션 넷·뒤 확인 넷·값 셋·`PrefabPlacement_RebindRejectsShape`)로 서른넷이다. 다시 spawn 시험은 Debug 까닭 로그를 하나씩 센다. `AttachParentRespawns`(선언 subobject part의 부착)의 까닭은 "제자리로 못 쓰는 구조 필드"(`PlanRevertTo` Unsupported)다.
- **빈틈 둘**:
  - `PrefabInPlace_WriteFailureFallsBack`: 쓰기 중간 실패를 결정적으로 낼 fixture(할당 실패 주입)가 없다(16.24.9절). 코드 길(Warning → 다시 spawn, 계수 한 번)은 리뷰로 본다.
  - `PrefabInPlace_KeyFieldWholeEntryCovers`: 수집은 wire가 다르거나 원형에 없는 key 필드만 통째로 기록한다. C1이 타입·스키마 버전을 맞추므로 wire가 다른 경우는 제자리 판정에 오지 않고, 시험 fixture로 그런 S 항목을 실제 Capture에서 만들 길을 찾지 못했다. 덮기 규칙은 코드에 두고 시험은 비운다.

### 16.27 PF7b 리뷰 반영(개정 21)

리뷰(필수 2·권장 4·사소 4)를 반영한다. 16.24–16.26절과 다르면 이 절이 맞다.

- **필수 M1 — 검토 항목은 덮지 않는다**: Capture 옮기기(16.16절)는 spawn이 적용하지 않은 검토 항목을 옛 타입 행과 함께 S에 다시 넣는다. 검토 항목의 단위는 적용되지 않았으니 지금 값이 A 값이다. 다시 spawn(B + S)도 검토 항목을 적용하지 않으므로 그 단위는 B 값이다. 그래서 검토 항목은 차이를 덮지 않는다.
  - 판정: 노드 k의 S 항목은 S `typeVersions`에 노드 타입 행이 없거나 그 버전이 노드 타입 스키마 버전과 다르면 검토 항목이다(spawn 적용 `OverrideApply::Target`과 같은 판정). C1로 A·B와 살아 있는 노드 타입이 같다. 그런 노드는 S가 덮는 단위가 없다고 보고 바뀐 단위를 B 값으로 쓴다.
  - typeVersions는 타입마다 행 하나라, 한 노드에서 검토 항목과 평소 항목이 섞이지 않는다(평소 항목이 있으면 행이 지금 버전이고, 옮기기가 버전이 겹치는 옛 항목을 버린다 — 16.16절).
  - 검토 항목은 추적 항목 `overrides`·`unapplied`에 그대로 남는다. 다음 Capture가 다시 옮겨 다시 spawn 뒤와 같은 집합이 된다.
  - 시험 `PrefabInPlace_ReviewEntryNotCovering`: 옛 타입 버전 행으로 둔 값 항목이 있는 인스턴스는 원형 값 변경을 새 값으로 받고, 다시 spawn한 인스턴스와 수집 집합이 같다.
- **필수 M2 — 공유 handle 검사를 제자리 판정 앞으로**: World 일괄 전파는 다음 순서로 진행한다.
  1. 모든 대상을 준비한다.
  2. 준비한 모든 대상의 주소 번호 handle(`prepared.numbers`)에서 겹침을 본다. 16.22절과 달리 Level을 가리지 않는다. 같은 Actor는 한 Level에만 있으므로 Level 사이 겹침도 같은 계약 위반이다.
  3. 겹친 대상은 Error 로그와 `InvalidArgument`로 뺀다.
  4. 나머지 대상마다 제자리 판정을 하고, 다시 spawn 대상만 Level 묶음으로 넘긴다.

  Level 묶음 안의 겹침 검사(`MarkSharedTargets`)는 같은 함수를 단일 대상 길이 계속 쓰므로 남긴다. 시험 `PrefabInPlace_SharedFillRejected`: 두 레벨 인스턴스에 fill이 같은 Actor를 주면, 값만 바뀌어도 둘 다 `InvalidArgument`이고 Actor와 두 인스턴스는 그대로다.

  세션 fill 겹침(`PrefabRebase_SharedRootsRejectsOnlyThatPair`)도 이제 이 앞 검사가 잡는다. 결과는 같고(두 세션 대상만 `InvalidArgument`, 레벨 인스턴스는 전파), Error 로그 문구만 "shares an object with another rebased instance"로 바뀐다.
- **권장 R1 — 쓰기 실패는 되돌린 뒤 다시 spawn**:
  - 판정이 계획한 단위(노드, 사슬, key, 계획 번호)를 기록해 둔다.
  - 쓰기가 계획 i에서 실패하면 A로 만든 planner로 계획 0..i의 단위를 지금 상태에서 다시 계획해 쓴다. 이 계획은 쓰기 뒤에 세워야 맞다. 쓰기 전에 세우면 지금 값이 이미 A라 빈 계획이 된다.
  - 다시 쓰기가 성공하면 Warning("restored ... respawned instead")이고, 실패하면 Error("partially written units remain")다.
  - Rebind의 에셋·구성 검사는 쓰기 전에 판정한다(다르면 다시 spawn 까닭 "another prefab or configuration"). 그러면 Rebind 실패는 계약 위반뿐이다. 그래도 실패하면 같은 되돌리기 뒤 다시 spawn이다.
  - 쓰기 실패를 낼 fixture는 여전히 없어 시험 빈틈으로 둔다(16.26절).
- **권장 R2 — `FindPrefabNode` Destroyed**: 회수 전 파괴 요청(`DestroyRequested`)도 `Destroyed`라고 공개 주석에 적는다. 세션 행 풀기(`PrefabEditSession.cpp` `ResolveRowTarget`)는 행 다시 잇기처럼 `Destroyed`도 지운 노드(null)로 본다. 시험 `PrefabPlacement_FindDestroyedNode`: 파괴 대기(Settle 전)와 파괴 요청(Settle 뒤)이 모두 `Destroyed`다.
- **권장 R3 — 시험 보강**:
  - `PrefabInPlace_DetachedRootRespawns`는 앵커를 잃은 최상위 root(C3 TopRoot)를 본다고 주석을 고친다.
  - 새 시험:
    - `PrefabInPlace_DetachedAttachedRootRespawns`: 원형에서 붙어 있던 root를 앵커 없이 뗌(C4 body).
    - `PrefabInPlace_FrameMismatchRespawns`: 앵커 frame 불일치(C4).
    - `PrefabInPlace_NestedSoftEntityId`: 본문 → 중첩 노드 SoftEntityId.
    - `PrefabInPlace_LevelFillSaveRecord`: fill Actor가 있는 레벨 인스턴스를 제자리로 갱신한 뒤 저장 sync 기록.
  - 차등 도우미 `CheckSameAsRespawn`을 둔다. 같은 편집을 한 두 인스턴스를 제자리·강제 다시 spawn으로 전파한 뒤 Capture 집합과 단위 값을 비교한다. 이것을 값 종류 묶음 시험 `PrefabInPlace_DifferentialValueKinds`에 쓴다(참조·Map key 더하기·지우기·Name key·배열·struct 멤버).
  - `AnchoredRootTransform`은 같은 자리에 새 원형으로 spawn한 인스턴스와 root world 위치도 비교한다.
  - 결과: Prefab 시험 381개 통과(새 시험 여덟).
- **권장 R4 — 쓰기 중 구조 변경 금지**: 쓰기 동안 변경 통지(CU5) 관찰자가 그 인스턴스를 파괴·다시 spawn하거나 다른 단위를 바꾸는 것은 계약 위반이다. 공개 주석(`PrefabRebase.h`)에 적는다. 쓰기와 되돌리기 뒤 `FindInstance(id)`를 다시 확인해, 없으면 Error 로그와 `StaleHandle` 실패로 둔다.
- **사소**:
  - S1 before 두 번 복사는 그대로 둔다(무해).
  - S2 NodeTable 읽기 중복은 Rebind의 계약 검사로 남긴다.
  - S3 실패 Note의 빈 진단은 계획 오류에 Error 로그가 있어 그대로 둔다.
  - S4 다시 spawn 까닭 로그에 노드 번호와 함께 NodeGuid를 낸다.
