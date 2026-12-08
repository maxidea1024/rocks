## 18. 선택 집합·편집 명령·검증기(ST4d 상세 설계)

이 장은 07장 7.2 표의 "선택"과 "명령과 검증기"를 정한다.
- 화면(Inspector·Outliner·viewport)과 외부 자동화가 문서를 바꿀 때 부르는 typed 명령
- 명령을 실행하기 전의 검증
- 기대 revision이 어긋났을 때의 충돌 응답
- 문서별 선택 집합과 그 undo 규칙

15장(값 Transaction)과 17장(구조 변경)의 기록부 위에 얹는다.

상태: 개정 8(2026-12-08 — ST4d4 리뷰 반영·ST4d5 WorldCommands 18.5·18.6·18.9·18.13절).

UE 근거는 5.8 소스다(경로는 `Engine/Source/` 기준).
- `Runtime/TypedElementRuntime/Public/Elements/Framework/TypedElementSelectionSet.h` — 선택 집합이다.
  - 함수: `SelectElement`·`DeselectElement`·`ClearSelection`·`SetSelection`·`OnPreChange`·`OnChanged`.
  - 선택 옵션: `FTypedElementSelectionOptions`.
- `Runtime/TypedElementRuntime/Private/Elements/Framework/TypedElementSelectionSet.cpp`
  - 92–111행 `Modify`: 열린 Transaction(`GUndo`)이 있을 때만 선택 상태를 기록한다.
  - 125–175행 `Serialize`: 선택 원소를 transacted element로 저장하고 복원한다.
  - 70–89행 `PostEditUndo`: 복원한 선택을 undo 끝에 적용한다.
  - 608–626행: 목록을 바꾸기 앞에 `Modify`, 바꾼 뒤 `OnChanged`.
- `Editor/UnrealEd/Private/ViewportSelectionUtilities.cpp` 146·327행 — viewport 클릭 선택은 `FScopedTransaction`("Clicking on Elements"·"Clicking on Actors")을 연다. 선택만 바꾼 클릭도 undo 하나다.
- `Editor/UnrealEd/Private/EditorActor.cpp` 1107행 `DeleteActors` — 같은 Transaction 안에서 지울 Actor를 선택에서 뺀다(1468행 `DeselectElement`).
- `Editor/UnrealEd/Private/EditorSelectUtils.cpp` 665행 `SelectComponent` — 변경을 모았다가(`FScopedClearNewPendingChange`) `NotifyPendingChanges`로 한 번 알린다.
- 상세 패널 편집 가능 판정은 `Editor/PropertyEditor/Private/PropertyNode.cpp`에 있다.
  - 1436–1488행: 부모 사슬, 단계마다의 EditCondition과 struct `CanEditChange`.
  - 1506행: 여러 대상 중 하나라도 `CanEditChange`가 거짓이면 편집할 수 없다.
  - 1542–1553행.
- 같은 판정의 EditCondition 쪽은 `EditConditionContext.cpp`다.
  - 266–269행: 함수형 조건은 한 대상이라도 거짓이면 거짓이다.
  - 301–318행: bool 값이 대상마다 갈리면 정해지지 않은 것으로 보고 편집할 수 있다.
- `Runtime/CoreUObject/Private/UObject/PropertyAccessUtil.cpp` 722–750행 — 스크립트 쓰기(`set_editor_property`)가 보는 것은 Edit·BlueprintVisible, DisableEditOn*, ReadOnly 플래그뿐이다. 범위를 자르지도 거부하지도 않는다.

### 18.1 범위

| 이 장이 정한다 | 다른 곳 |
|---|---|
| 편집 문서의 최소 골격 `EditDocument`: ID·revision·선택 집합·읽기 전용·대상 소속 판정 | 열기·저장·수정 표시·외부 변경·자동 저장은 ST4e(편집 문서) |
| World 문서 `WorldDocument` | 에셋 문서(패키지 편집 세대를 revision으로)는 ST4e |
| 선택 집합 `SelectionSet`, 선택 기록 `SelectionStep`, 변경 통지 | 화면별 선택 표시(Outliner 강조·viewport 외곽선)는 ST9 |
| 명령 머리·결과 형식, 검증 순서, 충돌 응답 | 외부 자동화의 전달 계층(JSON schema·RPC)은 13장 범위 밖 |
| 명령: Transaction 열고 닫기, `SetProperty`, 끌기 편집, undo·redo, 선택, World 구조 변경 | 노드 그래프 명령은 ST4f, 에셋 조작 명령은 ST8a |

**전제 — 코드에 이미 있는 것**
- `RegistryEditing`: Registry마다 편집 관찰자 목록 하나와 `TransactionHistory` 하나(15.2절).
- 코어 편집 진입점 `EditField`·`EditObjects`·`InteractiveEdit`(`Object/EditObjects.h`). 값이 이미 같은 객체는 빼고, 부분 실패는 `EditOutcome`이 알린다.
- 구조 진입점 `StructuralEdits.h`(17.9절). 열린 Transaction이 없으면 기록 없음 진단만 남긴다. 명령 계층은 늘 Transaction을 연다.
- 편집 메타 소비 API(EditorMetadata 4.2절): `EditorMetaOf`·`ClampToEditRange`·`EvaluateEditCondition`.
- World 안정 ID: `Actor::GetEntityGuid`·`World::FindActorByEntityId`·`EntityRef`(WorldEditing WE1a·WE2). 08장 SP-WD1은 이것으로 풀렸다.

### 18.2 UE 방식과 Rocks의 차이

| 주제 | UE 5.8 | Rocks |
|---|---|---|
| 선택 저장 | `UTypedElementSelectionSet`은 UObject다. Transaction이 객체 직렬화로 선택을 기록한다 | `SelectionSet`은 UObject가 아니다. 열린 Transaction에 구조 단계 `SelectionStep`(앞·뒤 목록)을 더한다(STD21) |
| 선택 undo | 열린 Transaction이 있을 때만 기록한다(`Modify`). 클릭 선택은 Transaction을 연다 | 같다. 선택 명령은 자기 Transaction("Select")을 연다 |
| undo 때 선택 복원 시점 | 모든 객체를 되살린 뒤(`PostEditUndo`) | 단계 순서를 따른다. 단계는 undo면 뒤에서부터, redo면 앞에서부터 적용한다. 선택 단계가 늘 객체 생성 단계 뒤에 기록되도록 막는다(18.4절 기록 3항) |
| 삭제와 선택 | 같은 Transaction 안에서 선택을 해제한다 | 같다(18.6절 `DestroyObjects`) |
| 통지 | `OnPreChange`·`OnChanged`, 모아서 한 번 알리기 | `OnSelectionChanged` 하나. 호출 하나에 통지 하나, `SelectionBatch` 범위는 범위 끝에 한 번 |
| 선택할 수 없는 원소 | `CanSelectElement`가 거짓이면 조용히 건너뛴다 | 건너뛰고 그 수를 결과에 싣는다(조용한 대체 금지) |
| 명령과 revision | 없다. 화면이 객체를 직접 고치고 `PostEditChange`를 부른다 | 전체 계획 22.1절대로 명령에 문서 ID와 기대 revision을 싣는다. 어긋나면 `Conflict`다 |
| 값 범위 | 상세 패널 입력은 `ClampMin`·`ClampMax`로 자른다. 스크립트 쓰기는 자르지 않는다 | 같다. 사용자 출처는 자르고 결과에 표시한다(EditorMetadata EM-D4 규칙 5). 스크립트·원격 출처는 그대로 쓴다(규칙 6)(STD24) |
| 스크립트 쓰기의 편집 가능 판정 | Edit·BlueprintVisible 플래그만 본다. EditCondition·`CanEditChange`는 보지 않는다 | 더 엄격하다. 출처와 관계없이 노출 `Edit`·`EnableIf`·`CanEdit`를 본다(STD23). 노출 없이 스크립트에만 열린 필드는 명령으로 쓸 수 없다 |

### 18.3 편집 문서 `EditDocument`

`EditorBackend/Documents/EditDocument.h`에 둔다. 게임 스레드에서만 쓴다.

문서 하나는 `RegistryEditing` 하나 위에 있다.
- World 문서는 World의 Registry를 혼자 쓴다.
- 에셋 문서는 `EditorPackageSet`의 Registry 하나를 여러 문서가 나눠 쓴다(ST4e).

| 멤버 | 뜻 |
|---|---|
| `DocumentId Id()` | 프로세스 안에서만 쓰는 번호다. `EditDocuments`가 등록 때 준다. 0은 "없음"이다. 저장하지 않는다 |
| `RegistryEditing& Editing()` | 관찰자 목록과 기록부 |
| `SelectionSet& Selection()` | 이 문서의 선택(18.4절) |
| `uint64 Revision()` | 내용 revision(아래) |
| `bool IsReadOnly()`·`SetReadOnly(bool)` | 참이면 바꾸는 명령을 거부한다(예: Tryout 중인 편집 World) |
| `bool AcceptsRemote()` | `Remote` 출처 명령을 받는지다. 기본은 거짓이다 |
| `virtual bool Contains(ObjectHandle)` | 대상이 이 문서의 살아 있는 객체인지 |
| `virtual EditScope TargetScope(ObjectHandle)` | 대상이 원형인지 배치 인스턴스인지(EditorMetadata 7.3 (a) 강제 위치). World 문서는 `Instance`다 |
| `virtual Result<void> CheckEdit(targets, path, value)` | 문서 고유 검증. 기본은 통과다. 실패하면 명령이 `DocumentRule`로 거부하고 오류 코드를 `error`에 싣는다 |

**revision(STD22)**
- 1부터 시작한다. 명령 머리의 `AnyRevision`(0)은 "revision을 검사하지 않음"이다.
- **문서 내용**이 바뀔 때마다 오른다. 올리는 곳은 문서가 붙인 Registry 관찰자와 기록부 구독자다.
  - `OnAfterEdit`: 문서 객체 중 `changed`가 하나라도 있을 때. BeforeEdit·AfterEdit hook 안의 쓰기도 그 편집 하나에 함께 잡힌다.
  - `OnEditCancelled`: 끌기 취소로 시작 값을 되쓴 경우.
  - `OnUndoApplied`: 되쓴 문서 객체가 하나라도 있을 때. 값 단계 적용과 강한 참조 끊기가 여기에 든다.
  - `TransactionEvent`의 `contentChanged`가 참일 때(18.7절). 언제 참이 되는지는 아래와 같다.
    - 내용 구조 단계를 **기록한 시점**: 새 종류 `StepRecorded`. 열린 Transaction이 끝날 때까지 기다리지 않는다.
    - 그 단계를 적용한 시점: undo·redo·Cancel.
    - 열린 Transaction 없이 구조 진입점을 부른 경우: 새 종류 `Unrecorded`. 기록은 없어도 World는 바뀌었다.
- 선택은 내용이 아니다. 선택만 바꾼 명령과 undo는 revision을 올리지 않는다. 선택을 바꿨다는 이유만으로 Inspector 편집이 `Conflict`가 되면 안 되기 때문이다.
- revision 값은 같은지 비교에만 쓴다. 명령 하나가 여러 번 올려도 된다.
- **잡지 못하는 변경(한계):** 편집 World에서 World 실행 API를 직접 부르면 revision이 오르지 않는다. 해당 API는 `SpawnActor`·`DestroyActor`·`AttachTo`·`SetRelativeTransform` 등이다.
  - 이런 호출은 편집 관찰자도 기록부도 지나지 않는다. 생성 setter의 `Notify`는 CN 구독자 통지일 뿐이다.
  - 07장 7.1절대로 편집 코드는 명령이나 편집 진입점을 써야 한다.
  - 이 길을 막는 검사와 외부 변경 감지는 ST4e에서 정한다.
- **구독:** `DocumentListener::OnRevisionChanged(const EditDocument&, uint64)`. revision이 오를 때마다 한 번씩 부른다. 구독 규칙은 `EditObservers`와 같다. 발행 중에 더한 구독자는 다음 발행부터 받고, 뺀 구독자는 그 즉시 받지 않는다.

**`EditDocuments`**는 열린 문서 표다.
- 함수: `Register(EditDocument&) → DocumentId`, `Unregister`, `Find(DocumentId) → EditDocument*`.
- 등록한 문서는 해제하기 전에 표에서 떼야 한다.

**`WorldDocument`**는 `EditorBackend/WorldEditing/WorldDocument.h`에 둔다.
- World는 빌리고 `RegistryEditing`은 소유한다.
- `Contains`는 World Registry의 살아 있는 객체다. 라이프사이클이 Alive여야 하고, Component면 PendingDestroy가 아니어야 한다.

### 18.4 선택 집합 `SelectionSet`

`EditorBackend/Selection/SelectionSet.h`에 둔다. 문서마다 하나 있다. 게임 스레드에서만 쓴다.

**원소와 조회**
- 원소는 문서 Registry 객체의 `ObjectHandle`이다(Actor·Component·하위 객체).
- 순서를 지키는 유일 목록이다(`OrderedSet`). 마지막 원소가 가장 최근에 고른 것이다. UE의 기준 원소처럼 gizmo 기준점 등에 쓴다.
- 조회 함수:
  - `Elements()`: 선택 순서대로
  - `Contains(handle)`: O(1)
  - `Count()`
  - `Serial()`: 바뀔 때마다 오른다(화면 캐시용)

**변경 `Apply(SelectionEdit)`**
- 방식은 `Replace`·`Add`·`Remove`·`Toggle`·`Clear` 다섯이고, handle 목록을 함께 준다.
- 문서의 살아 있는 객체가 아닌 handle은 넣지 않고 `skipped`로 센다. 결과는 `Result<SelectionOutcome>`이고 `SelectionOutcome`은 `{added, removed, skipped}`다.
- 바뀐 것이 없으면 기록도 통지도 없다.

**기록(STD21)**
1. 문서 기록부에 열린 Transaction이 있으면, 바꾸기 전에 `ReserveStructural`로 `SelectionStep` 자리를 확보하고 바꾼 뒤 `RecordStructural`로 기록한다. 바뀐 것이 없으면 `CancelReservation`으로 자리를 돌려놓는다.
2. **기록할 수 없으면 바꾸지 않는다.** 그 경우 결과는 `Busy`다.
   - 해당하는 경우: 확보 검사(`CheckStructuralEntry`)가 막을 때. 적용 중, Registry undo 적용 중, 기록 통지 중, 그리고 열린 Transaction이 있으면 관찰자 Before와 After 사이, 진행 중인 `InteractiveEdit`, 그 밖에 코어가 편집 진입을 거부하는 경우다.
   - 이 검사는 `Apply` 맨 앞에서 한 번 한다. 합치기 경로(4항)도 같은 검사를 지난다.
   - 기록 없이 선택만 바꾸는 길은 두지 않는다. 열린 Transaction이 없으면(검사가 `NotFound`) 기록할 것이 없으므로 관찰자 콜백 안이나 끌기 중에도 바꾼다.
   - 검사에서 거부하면 선택은 그대로다. 살아 있지 않은 원소 정리(Prune)도 검사를 통과한 뒤에 한다.
3. **구조 진입 도중에는 바꾸지 않는다.** 문서의 `CheckSelectionEntry()`가 거부하면 선택 변경은 `Busy`다. World 문서는 World Tick·hook 안(`World::CheckSettle` 거부)을 거부한다. 기록부 확보 풀로 판정하지 않는다 — 진입이 남긴 칸이 Transaction 끝까지 남아 그 뒤의 정상 선택(`SpawnActor(select)`)까지 막기 때문이다.
   - 이유: 진입 hook(예: BeginPlay)이 선택을 바꾸면 선택 단계가 생성 단계보다 앞에 기록된다. 그러면 redo가 아직 없는 객체를 선택하려다 건너뛴다.
   - 이 규칙 때문에 선택 단계는 늘 그 Transaction의 앞선 구조 단계보다 뒤에 놓인다.
4. 열린 Transaction의 마지막 단계가 `SelectionStep`이면 새 단계를 더하지 않고 그 단계의 "뒤" 목록을 고친다. UE도 Transaction 하나에 선택 객체를 한 번만 기록한다.
   - 고친 뒤 앞 목록과 뒤 목록이 같아지면 그 단계는 적용해도 아무것도 하지 않는다. 단계를 빼지는 않는다.
5. 열린 Transaction이 없으면 기록하지 않는다(UE `Modify`와 같다). 진단도 남기지 않는다. 선택은 내용이 아니기 때문이다.
6. 기록부가 적용 중(undo·redo 안)이면 `Apply`는 `Busy`다. 적용 중의 선택 변경은 `SelectionStep`이 직접 한다.

**`SelectionStep`**(`StructuralStep` 구현)
- 앞 목록과 뒤 목록을 통째로 가진다(순서까지 복원하려고).
- `Apply(toRedoSide)`는 그 쪽 목록으로 바꾼다. 살아 있지 않은 handle은 건너뛰고 경고 로그를 남긴다(17.11절 `MoveAll`과 같은 규칙).
- `AppendChanged`: 선택이 바뀌었으면 1을 낸다. 그래서 기록부의 "쓴 것" 판정이 맞다. 예를 들어 선택을 되돌린 뒤 다음 단계가 실패하면 "쓴 뒤 실패"가 된다.
- 다른 멤버의 값:
  - `ChangesContent()`·`TouchesObjects()`는 거짓이다(18.7절).
  - `Covers`는 거짓, `BoxCount`는 1이다.
  - `SnapshotBytes`는 두 목록의 byte다. 스냅샷 예산에 든다.
- 삭제 undo는 같은 handle로 되살린다(STD17). 그래서 기록한 handle이 다시 풀린다.

**통지**
- `SelectionListener::OnSelectionChanged(const SelectionSet&, const SelectionEvent&)`.
- `SelectionEvent`는 `{serial, cause}`다. cause는 `Command`·`Undo`·`Redo`·`Prune` 중 하나다. Transaction Cancel은 undo 방향 적용이라 `Undo`로 알린다(구조 단계는 적용 방향만 안다).
- 통지 횟수:
  - `Apply` 하나에 한 번, `SelectionStep` 적용 하나에 한 번.
  - `SelectionBatch` 범위 안의 변경은 범위 끝에 한 번(UE `NotifyPendingChanges`). 범위가 겹치면 가장 바깥 범위 끝에서 한 번.
  - 묶음 안에서 cause가 섞이면 `Command`가 하나라도 있으면 `Command`, 아니면 마지막 것을 알린다. 화면이 명령 변경을 놓치지 않게 하기 위해서다.

**정리(Prune)**
- 기록 없이 사라진 객체는 선택에서 기록 없이 뺀다. cause `Prune`으로 알린다.
- 찾는 시점: 기록부 `TransactionEvent::removed`를 받을 때, `contentChanged` 통지(`StepRecorded`·`Unrecorded` — 진입점을 직접 불러 지운 경우)를 받을 때, 그리고 `Apply`가 검사를 통과한 뒤.
- `Prune()`은 기록부 적용 중에도 돈다. 같은 Transaction의 선택 단계가 적용 결과를 덮어쓰므로 결과는 맞다.

**수명** — `SelectionSet`은 자신을 가리키는 `SelectionStep` 수를 센다. 단계가 남은 채 소멸하면 `Fatal`이다. 기록부를 나눠 쓰는 문서(ST4e)가 닫을 때 기록부를 비우지 않으면 해제된 집합을 쓰게 되기 때문이다.

**이 집합에 넣지 않는 선택**
- Asset Browser의 에셋 선택과 그래프 편집기의 노드 선택은 넣지 않는다. UE에서도 Transaction에 들지 않는 화면 상태다.
- ST8a와 ST4f가 각자 둔다.

### 18.5 명령 머리·결과

`EditorBackend/Commands/EditCommands.h`에 둔다. 화면과 자동화가 같은 함수를 부른다.

```cpp
struct CommandHeader {
    uint64 requestId = 0;              // 부른 쪽 번호. 결과에 그대로 돌려준다
    DocumentId document{};
    uint64 expectedRevision = AnyRevision;
    uint64 transactionId = 0;          // 0: 명령이 자기 범위를 연다(18.6절 범위 규칙)
    CommandOrigin origin = CommandOrigin::User;   // User·Script·Remote
};

enum class CommandStatus : uint8 { Success, Conflict, Rejected, Failed };

struct CommandResult {
    uint64 requestId = 0;
    CommandStatus status = CommandStatus::Success;
    CommandIssue issue = CommandIssue::None;     // Rejected의 이유
    ErrorCode error = ErrorCode::None;           // Failed의 오류
    uint64 revision = 0;                         // 성공하면 새 revision, Conflict면 지금 revision
    uint32 targetIndex = NoTargetIndex;          // 거부한 대상의 색인
    uint64 transactionId = 0;                    // BeginTransaction·BeginInteractive가 준 번호
    EditOutcome outcome{};
    SelectionOutcome selection{};                // Select와 select 인자를 준 구조 명령의 선택 결과
    ObjectHandle created{};                      // SpawnActor·AddComponent가 만든 객체
    bool clamped = false;                        // 사용자 출처 값을 범위 안으로 잘랐다
};
```

명령은 `EditCommands` 클래스(`EditorBackend/Commands/EditCommands.h`)의 멤버 함수다. 문서 표(`EditDocuments`)로 `DocumentId`를 찾는다. 형식은 `CommandTypes.h`에 둔다.

**상태**
- **`Success`**: 모두 적용했다.
- **`Conflict`**: 기대 revision이 지금 revision과 다르다. 아무것도 하지 않았다.
  - `SetProperty`는 부른 쪽이 준 목록에 대상마다 지금 값을 채운다(전체 계획 22.1절 `Conflict(currentValue)`).
  - revision은 다른 검사를 모두 통과한 뒤에 보므로, 채울 대상과 경로는 늘 유효하다.
- **`Rejected`**: 검증에 실패했다. 아무것도 하지 않았다. `issue`와 `targetIndex`가 이유다. 코어가 거부 원인 오류를 주면 `error`에 싣는다(진입 거부·`DocumentRule`·Undo 가능 판정).
  - `Conflict`의 대상별 값은 할당이나 읽기가 실패하면 빠진다(경고 로그). 부른 쪽은 목록 크기가 대상 수와 같은지로 구분한다.
- **`Failed`**: 적용을 시작한 뒤 실패했다.
  - 쓴 것이 있으면 기록이 남는다. undo로 되돌린다.
  - 쓴 것이 없으면 18.6절 범위 규칙대로 닫는다.
  - 대상별 수는 `outcome`에 실린다.

**출처** — `CommandOrigin`은 코어 `EditOrigin`으로 바꿔 넘긴다. `User`는 `User`가 되고, `Script`·`Remote`는 `Tool`이 된다.

**`CommandIssue` 값**
- 문서와 상태: `UnknownDocument`·`WrongThread`·`Busy`·`ReadOnly`·`NotPermitted`·`TransactionMismatch`·`ShuttingDown`(Registry 종료 중)
- Undo·Redo: `NoHistory`(그 방향으로 적용할 Transaction이 없다)·`UndoBarrier`(undo 장벽). 열린 Transaction·끌기·적용 중은 `Busy`다. 모두 적용 전 거부라 `Rejected`다
- 대상: `NoTargets`·`StaleTarget`·`NotInDocument`·`InvalidTarget`
- 문서 종류: `UnsupportedDocument`(그 명령을 받지 않는 문서 — 구조 명령은 World 문서만)
- 필드와 값: `UnknownField`·`NotEditable`·`WrongScope`·`Disabled`·`TypeMismatch`·`InvalidValue`
- 문서 고유: `DocumentRule`

### 18.6 검증 순서와 명령

**검증(STD23)**
- 모든 검사를 쓰기 전에 끝낸다.
- 걸린 이유는 가장 앞의 하나만 알린다.
- revision은 맨 마지막에 본다.

1. 문서가 없으면 `UnknownDocument`. 소유 스레드가 아니면 `WrongThread`.
2. 다음 중 하나면 `Busy`다. 기록부의 명령 진입 검사 `CheckCommandEntry(allowInteractive)`가 1단계의 스레드 검사와 함께 본다. 범위를 열기 전에 거르므로 거부가 Transaction을 남기거나 통지를 내지 않는다.
   - 기록부가 적용 중이다. Registry undo 적용 중이다. `StepRecorded` 통지 중이다.
   - 편집 관찰자 콜백 안이다(관찰자 Before와 After 사이의 열린 편집). 이때 범위를 열면 구조 진입·`Cancel`이 Busy라 닫지 못한다(ST4d3 리뷰).
   - 문서 Registry에 끌기 편집이 진행 중이다. Registry 단위로 본다. `InteractiveEdit`가 그 Registry의 모든 편집을 막기 때문이고, 에셋 문서처럼 Registry를 나눠 쓰는 다른 문서도 여기에 걸린다.
   - 예외: 진행 중인 끌기 자신의 `Update`·`Commit`·`Cancel`은 빠진다. 끌기의 열린 편집(Begin의 Before가 연 짝)도 빼고 본다. 기록부는 열린 편집마다 Interactive 여부를 같이 둔다. 15.12절이 남긴 "drag 중 End"는 명령 계층이 이렇게 막는다.
   - `Select`는 범위를 열기 전에 문서의 선택 진입 검사(`CheckSelectionEntry` — 구조 진입 hook 안)도 본다.
3. 바꾸는 명령인데 문서가 읽기 전용이면 `ReadOnly`. `Remote` 출처인데 `AcceptsRemote()`가 거짓이면 `NotPermitted`. 허용 명령 목록은 전달 계층과 함께 정한다.
4. Transaction 번호를 본다.
   - `transactionId`가 0이 아닌데 열린 Transaction 번호와 다르면 `TransactionMismatch`.
   - `Remote` 출처가 0을 보냈는데 다른 쪽이 연 Transaction이 열려 있으면 그것도 `TransactionMismatch`. 원격 명령이 남의 묶음에 조용히 섞이지 않게 하려는 것이다.
5. 대상을 본다.
   - 대상이 비었으면 `NoTargets`.
   - handle이 풀리지 않으면 `StaleTarget`. 세대가 다르거나 파괴된 경우다.
   - 문서 객체가 아니면 `NotInDocument`.
   - 명령이 받지 않는 대상이면 `InvalidTarget`(아래 `DestroyObjects`).
6. 필드를 본다(`SetProperty`와 끌기 명령). 경로의 마디마다 확인한다.
   - 경로가 대상 타입에서 풀리지 않으면 `UnknownField`.
   - 경로의 각 필드·struct 멤버가 다음 중 하나면 `NotEditable`. 출처와 관계없이 적용한다.
     - 노출이 `Edit`가 아니다(노출 없음·`DisplayOnly`).
     - 경로 쓰기가 받지 않는다. `ReadOnly` 필드는 setter가 있을 때만 받는다. `SceneComponent::relativeTransform`처럼 `ReadOnly`에 setter가 있는 필드는 편집할 수 있다.
     - 타입 hook `canEdit`가 한 대상이라도 거부한다(UE `CanEditChange`, PropertyNode 1506행). 코어에 질의 함수 `CanEditTargets`를 더한다(18.7절). 그러면 이 거부가 쓰기 전 검증에서 걸리고, 코어 안에서 `Unsupported`로 끝나지 않는다.
   - 편집 위치가 `TargetScope`와 맞지 않으면 `WrongScope`.
   - `Disabled` 판정:
     - 마디마다 `EnableIf`를 모든 대상에 함께 평가한다(`EvaluateEditCondition`).
     - 결과가 False일 때만 `Disabled`다.
     - 대상마다 갈려 Indeterminate가 나오거나 평가가 실패하면 편집할 수 있다. EditorMetadata 3.4절과 UE `EditConditionContext.cpp` 301–318행의 규칙이다.
   - 값 종류가 잎 필드와 다르면 `TypeMismatch`.
   - 범위는 잎 필드 메타로 본다.
     - `User` 출처는 `ClampToEditRange`로 자르고 `clamped`를 켠다. 자를 수 없는 값(NaN·빈 범위 — `InvalidArgument`)이면 `InvalidValue`다.
     - `Script`·`Remote` 출처는 자르지 않고 그대로 쓴다(EditorMetadata 규칙 6).
7. 문서 고유 검증 `CheckEdit`가 거부하면 `DocumentRule`.
8. `expectedRevision`이 `AnyRevision`이 아니고 지금 revision과 다르면 `Conflict`.

코어 진입점이 같은 검사를 다시 할 수 있다(접근·`CanEdit`). 거기서 실패하면 `Failed`로 알린다. 그 경우 아무것도 쓰지 않았다.

**범위 규칙**
- `transactionId`가 0이면 명령이 자기 범위를 연다. 열린 Transaction이 있으면 그 안에 중첩된다. UE `FScopedTransaction`과 같다.
  - `User` 출처 `Select`도 다른 쪽이 연 묶음에 중첩된다. 그 묶음을 `Cancel`하면 선택도 함께 돌아간다. 화면 클릭이 원격·스크립트 묶음에 섞일 수 있다는 뜻이다(원격 출처만 4단계가 막는다).
- 값 명령(`SetProperty`·`Select`·끌기)이 연 범위는 **늘 `End`로 닫는다**.
  - 쓴 것이 있으면 기록에 남는다. 중첩된 범위면 바깥 묶음에 남는다.
  - 쓴 것 없이 깊이 0에서 연 범위는 `End`가 버린다(확정 기록 0건). `Cancel`과 결과가 같고 열린 편집 Busy가 없다.
  - 끌기 취소는 `InteractiveEdit::Cancel`로 시작 값을 되쓰고 범위를 `End`로 닫는다.
  - 이유: 기록부 `Cancel(id)`는 바깥 Transaction 전체를 취소한다(15장). 묶음 안의 앞선 명령까지 되돌리면 안 된다.
- `Cancel`은 쓴 것을 되돌려야 하는 구조 명령(`DestroyObjects` 실패)이 깊이 0에서 직접 연 범위에만 쓴다.
- 쓴 것에는 타입 hook(BeforeEdit 등)이 쓴 다른 필드도 든다. 진입점이 그 뒤 실패해도 `End`라 기록에 남는다(undo로 되돌린다).
- 깊이는 부른 쪽마다가 아니라 기록부 하나에 공유된다. 번호를 아는 쪽이면 누구나 `End`·`Cancel`할 수 있다. A가 열고 B가 중첩한 뒤 A가 `End`하면, B의 `Cancel`이 깊이 1이라 통과해 A의 묶음까지 취소한다(한계 — 부른 쪽 구분은 전달 계층 13장). 묶음 안 끌기의 번호는 바깥 번호와 같으므로, 그 번호를 아는 다른 쪽도 끌기를 `Commit`·`Cancel`할 수 있다(같은 한계).

**ST4d에 넣는 명령**

| 명령 | 하는 일 | revision 검사 |
|---|---|---|
| `BeginTransaction(header, title)`·`EndTransaction(header)`·`CancelTransaction(header)` | 여러 명령을 undo 하나로 묶는다. Begin이 `transactionId`를 준다. End·Cancel에는 열린 Transaction의 번호를 줘야 한다. Cancel은 바깥 Transaction 전체를 취소하므로 깊이 1일 때만 받는다(다른 쪽이 연 묶음 안이면 `TransactionMismatch`) | Begin만 |
| `SetProperty(header, targets, path, value, conflictValues*)` | `EditField`(kind Committed). 자기 범위 이름은 "Set Property" | 한다 |
| `BeginInteractive(header, targets, path)` → 번호 | 1–6단계(필드 몫 — 값은 보지 않는다)와 8단계를 본 뒤 기록부 토큰(15.7절)을 열고 `InteractiveEdit::Begin`을 부른다. 결과의 `transactionId`가 끌기 번호(토큰 번호 — 묶음 안이면 바깥 번호)다. 대상·경로는 복사해 둔다. 끝날 때까지 그 Registry는 `Busy`다 | Begin만 |
| `UpdateInteractive(header, value)`·`CommitInteractive(header, value)` | `header.transactionId`가 끌기 번호다(다르면 `TransactionMismatch`). 끌기 중 값(kind Interactive)과 마지막 값(undo 하나). 값마다 6단계의 값 몫(`PathCheckWrite`·범위 — 출처는 Begin의 것)과 7단계 `CheckEdit`를 다시 본다. `User`는 자른다. 거부된 갱신은 `Rejected`이고 끌기는 계속된다. Commit이 끝나면 토큰을 `End`로 닫는다 | 없다 |
| `CancelInteractive(header)` | 시작 값으로 되돌린다(기록 없음, revision은 오른다). 범위는 `End`로 닫는다 | 없다 |
| `Undo(header)`·`Redo(header)` | 기록부 Undo·Redo. `CanUndo`·`CanRedo`가 거부하면 적용 전이라 `Rejected`(`Busy`·`NoHistory`·`UndoBarrier`)다 | 한다 |
| `Select(header, edit)` | `SelectionSet::Apply`. 자기 범위 이름은 "Select"(UE "Clicking on Elements"). 바뀐 것이 없는 선택도 범위를 열고 닫으므로 Transaction 통지(Started·Canceled)가 나간다(한계 — 미리 같은지 보는 질의는 ST4e) | 하지 않는다(선택은 내용이 아니다) |
| `SpawnActor(header, type, params, select)` | `SpawnActorRecorded`. 결과의 `created`가 새 Actor다. `select`가 참이면 같은 Transaction에서 새 Actor로 선택을 바꾼다(`Replace`). 선택 단계가 생성 단계 뒤에 온다. 범위 이름 "Spawn Actor" | 한다 |
| `DestroyObjects(header, objects)` | 아래. 범위 이름 "Delete" | 한다 |
| `AddComponent(header, actor, type, select)` | `AddComponentRecorded`. `created`가 새 Component다. `select`면 새 Component로 선택을 바꾼다(UE 서브오브젝트 편집기). 범위 이름 "Add Component" | 한다 |
| `Attach(header, child, parent, rules, socket)`·`Detach(header, child, rule)` | `AttachRecorded`·`DetachRecorded`(기본 KeepWorld). 대상 색인은 child 0, parent 1. 범위 이름 "Attach"·"Detach" | 한다 |

구조 명령은 `WorldCommands` 클래스(`EditorBackend/WorldEditing/WorldCommands.h`)의 멤버다. 문서 표에서 찾은 문서가 World 문서가 아니면(`EditDocument::AsWorldDocument()`가 null) 1단계 뒤 `UnsupportedDocument`다. 검사 1–5·8단계와 범위 규칙은 `EditCommands`와 같은 함수(내부 `CommandValidation`)를 쓴다. 구조 진입점의 오류는 범위를 연 뒤라 `Failed`이고, 쓴 것이 없으면 `End`가 빈 범위를 버린다. `select` 선택이 실패하면 생성은 남고 `Failed`다(오류는 선택의 것). `select`를 주면 범위를 열기 전에 `CheckSelectionEntry`도 본다.

**`DestroyObjects`**
- **분류:** 목록의 중복은 처음 것만 쓴다. World에 레코드가 있으면 Actor, `GetComponentState`가 풀리면 Component다. 둘 다 아니면 `InvalidTarget`이다.
- **미리 거부(`InvalidTarget`):** 루트 Component와 ClassSubobject Component다. 17장 삭제 규칙이 거부하는 대상이므로 선택을 바꾸기 전에 걸러 낸다.
- **목록 정리:** 지울 Actor에 속한 Component는 목록에서 뺀다. Actor 삭제가 함께 지운다. 빼지 않으면 Component 삭제가 소유 Actor의 PendingDestroy 때문에 `InvalidArgument`를 낸다.
- **선택 해제:** 지울 객체와 그 부분 트리를 선택에서 빼고 기록한다.
  - 부분 트리는 `CollectSubtree`가 모은 Inner다.
  - 승격되어 남는 부착 자식은 선택에 그대로 둔다(17.3절).
- **삭제:** Actor는 `DestroyActorsRecorded`, Component는 `DestroyComponentsRecorded`로 지운다.
- **실패:**
  - 명령이 연 범위가 깊이 0이면 `Cancel`이 선택까지 되돌린다.
  - 중첩된 범위면 선택을 앞 목록으로 다시 `Apply`한다. 같은 선택 단계에 합쳐져 순변경이 없어진다. 그 뒤 `End`로 닫는다.
- **undo·redo:** undo는 객체를 되살린 뒤 선택을 되돌린다. 단계를 뒤에서부터 적용하기 때문이다. redo는 선택을 먼저 빼고 지운다.

**대상 지정(STD25)**
- 명령 대상은 `ObjectHandle`이다. handle의 세대 검사가 전체 계획 22.1절의 "대상 세대" 검증이다.
- 삭제 undo가 같은 handle로 되살리므로, 화면이 쥔 handle은 그대로 맞다.
- 영속 안정 ID(`EntityRef`·actorGuid)로 대상을 주는 경우는 전달 계층(13장)이 handle로 바꿔 넘긴다. 전체 계획 22.1절도 이 뜻으로 고친다.

**끌기 수명**
- 끝나지 않은 끌기는 `EditCommands` 소멸 때 `Cancel`로 시작 값을 되쓰고 토큰을 `End`로 닫는다(Warning).
- 끌기는 문서의 기록부와 Registry를 쥔다. 문서는 끝나지 않은 명령 끌기 수(`AdjustOpenDrags`)를 세고, 남은 채 소멸하면 `Fatal`이다. 문서 닫기가 끌기를 먼저 끝내는 흐름은 ST4e(문서 닫기)가 정한다.
- 끌기의 갱신·취소가 부른 hook·관찰자 안에서 같은 끌기의 `Update`·`Commit`·`Cancel`을 부르면 `Busy`다(명령 계층 표지, 코어 `InteractiveEdit`도 같은 편집의 재진입을 `Busy`로 막는다). 콜백 안에서 끌기를 지워 해제된 상태를 쓰지 않게 하기 위해서다.
- 코어 `Commit`이 쓰기 전에 실패하면(묶음 게시 Busy 등) `Failed`이고 끌기는 남는다. 다시 `Commit`하거나 `Cancel`한다.

**구조 명령의 위치** — 구조 명령은 `WorldDocument`에만 있다(`EditorBackend/WorldEditing/WorldCommands.h`).

### 18.7 기록부·코어 추가(ST4d1·ST4d3)

**`StructuralStep` 추가**
- `ChangesContent()`: 기본 참이다. 거짓이면 revision을 올리지 않는다.
- `TouchesObjects()`: 기본 참이다. 거짓이면 기록부가 그 단계 때문에 덮인 고정 놓기(`ReleaseCoveredPins`)와 전체 고정 다시 잡기(`RefreshAllPins`)를 돌지 않는다. 그 단계는 `Covers`도 고정도 없기 때문이다.
- 그래서 클릭 선택 Transaction 하나, 또는 그것이 예산 밖으로 밀려나는 일이 기록부 전체를 훑지 않는다. `HasStructural`도 객체를 건드리는 단계만 센다.
- `SelectionStep`은 두 값 모두 거짓이다.

**`TransactionEvent` 추가**
- 새 필드 `contentChanged`, 새 종류 `StepRecorded`·`Unrecorded`.
- `StepRecorded`: `RecordStructural`이 `ChangesContent` 단계를 더할 때 낸다. `contentChanged`는 참이다.
  - 진입점이 돌아가기 전에 내므로, 이 통지 동안에는 `Begin`·`End`·`Cancel`·구조 진입이 `Busy`다. 구독자가 방금 기록한 변경을 되돌려 진입점이 거짓 성공을 내지 않게 하기 위해서다.
- `Unrecorded`: 구조 진입점이 열린 Transaction 없이 World를 바꿀 때 낸다. 기록부의 `NoteUnrecorded()`를 부른다. `contentChanged`는 참이다.
  - 기록이 실패해 진입점이 변경을 되돌린 경우에도 낸다. 되돌리기가 실패했거나 hook이 World를 바꿨을 수 있기 때문이다.
- `UndoApplied`·`RedoApplied`·`Canceled`: 단계마다 본다. `ChangesContent` 단계 중 바꾼 것이 있으면(`AppendChanged` > 0) 참이다.
  - 값 쓰기는 넣지 않는다. 대상 없는 통지가 Registry를 나눠 쓰는 모든 문서의 revision을 올리지 않게, 값 쓰기는 문서가 `OnUndoApplied`에서 자기 대상만 세어 올린다.
- `Finalized`: 거짓이다. 값과 구조 변경은 이미 앞에서 알렸다.
  - 예외: `Cancel`이 구조 단계를 되돌리지 못해 Transaction을 남길 때의 `Finalized`는 `Cancel`의 적용 결과를 싣는다(바꾼 내용 단계가 있으면 참).

**적용 중 구조 진입** — 구조 진입 검사는 적용 중(`applying`·Registry undo 적용)을 열린 Transaction 유무보다 먼저 보고 `Busy`를 낸다. 적용 도중 hook·구독자가 부른 진입점이 "Transaction 없음"으로 받아 기록 없이 World를 바꾸지 않게 하기 위해서다.

**선택 단계 합치기** — `TransactionHistory::LastOpenStep()`을 더한다. 열린 Transaction의 마지막 단계가 구조 단계면 그것을 돌려준다. 값 단계가 뒤에 있으면 null이다.

**코어(ObjectRuntime)** — 쓰기 전 검증(18.6절 6단계)에 쓰는 질의 셋을 더한다. 셋 다 쓰지 않는다.
- `CanEditTargets(registry, access, objects, path) → Result<uint32>`: `EditObjects`의 (1)단계(CanEdit)만 한다. 처음 거부한 대상의 색인을 내고, 모두 받으면 `NoTargetIndex`(`EditObjects.h`)를 낸다. `EditObjects`의 (1)단계도 같은 함수를 쓴다.
- `ResolvePathFields(registry, access, target, path, PathFieldChain&)`: 경로 마디마다 필드 스키마를 푼다. 마디의 필드, 그 필드를 선언한 타입 ID, 전파한 유효 플래그, 최상위 필드의 setter 유무를 담는다. InstancedStruct 뒤 마디는 지금 담긴 struct로 푼다. 스키마 수명은 체인이 쥔 lease가 지킨다. 오류는 `FormatPropertyPath` 객체 문맥 판과 같다(없는 필드 `NotFound`, 모양 불일치 `TypeMismatch`).
  - 명령은 이 체인으로 노출 `Edit`, `ReadOnly`(setter 없을 때), 편집 위치, `EnableIf`(마디의 주인 경로는 앞 마디까지)를 본다.
- `PathCheckWrite(registry, access, target, path, value, failure)`: `PathWrite`와 같은 해석·검증(1–6단계 — 참조 대상 타입, `ValidateFieldWrite`, Name 토큰, ClassRef)을 하고 Borrow·쓰기 앞에서 멈춘다. 오류 코드와 사유는 `PathWrite`와 같다.
  - 한계: struct 검증 hook(CurveData 9.1절), setter 자신의 거부, Borrow Busy, 정수 폭, 원소 존재(색인 범위·없는 Map 키·값 없는 Optional 안쪽·빈 InstancedStruct)는 쓸 때만 안다. 그 실패는 명령이 `Failed`로 알린다. revision이 낡은 화면의 경우를 대부분 막지만 `AnyRevision` 자동화는 막지 못한다.
  - staged 대상도 쓰지 않는다. 객체 밖 최상위 필드의 staged dispatcher 쓰기로 가지 않고 검증을 거쳐 멈춘다(ST4d3 리뷰).
  - `PathFieldChain::owners`는 마디를 담은 구체 타입이다(최상위는 대상 클래스 — 상속 필드도 대상 클래스, struct 마디는 담은 struct·InstancedStruct면 담긴 형).

**기록부 명령 진입** — `CheckCommandEntry(allowInteractive)`: 코어 `CheckEditEntry`(스레드·문맥·종료·묶음 게시·끌기 — `allowInteractive`면 끌기 제외)를 먼저 보고, 적용 중·Registry undo 적용 중·`StepRecorded` 통지 중·열린 편집을 `Busy`로 낸다. `allowInteractive`면 Interactive 편집의 열린 짝은 뺀다. 18.6절 1·2단계가 이 검사다.

### 18.8 결정

| 번호 | 결정 | 버린 대안 | 상태 |
|---|---|---|---|
| STD21 | 선택은 열린 Transaction이 있을 때만 `SelectionStep`(구조 단계)으로 기록한다. 선택 명령은 자기 Transaction을 연다. 기록할 수 없는 상태(Busy)와 구조 진입 도중에는 선택을 바꾸지 않는다 | 선택을 undo하지 않는다 — UE는 클릭 선택도 undo 하나다. 선택을 리플렉션 객체로 만들어 값으로 기록한다 — handle 목록 하나를 담기에 값 상자가 무겁다 | 권장안 |
| STD22 | revision은 문서 내용이 바뀔 때만 오른다(선택 제외). 관찰자, 그리고 기록부 통지(기록 시점·적용 시점·기록 없는 구조 변경)로 센다. World 실행 API 직접 호출은 잡지 않는다(한계, ST4e) | 명령마다 올린다 — 명령 밖 편집을 놓친다. 선택도 올린다 — 클릭만으로 Inspector 편집이 `Conflict`가 된다 | 권장안 |
| STD23 | 모든 검증을 쓰기 전에 하고 첫 이유 하나만 알린다. revision은 마지막에 본다. 노출 `Edit`·`EnableIf`·`canEdit`는 출처와 관계없이 본다 | 대상마다 검증하며 쓴다 — 일부만 쓴 뒤에 거부가 생긴다. 스크립트는 UE처럼 노출만 본다 — 화면과 자동화의 검증기가 갈린다(전체 계획 22.1절 "같은 validator") | 권장안 |
| STD24 | 범위: 사용자 출처는 자르고 알린다(EM-D4·규칙 5). 스크립트·원격 출처는 그대로 쓴다(규칙 6, UE `PropertyAccessUtil`) | 스크립트도 거부한다 — EditorMetadata 규칙 6과 UE에 어긋난다 | 권장안 |
| STD25 | 명령 대상은 `ObjectHandle`이고, 영속 ID는 전달 계층이 바꾼다 | 명령마다 `EntityRef` — 화면이 쥔 handle을 매번 Guid로 바꿨다가 다시 푼다 | 권장안 |

### 18.9 시험·단계

**시험** — `EditorTests`에 둔다. World 시험은 기존 StructuralEditTests fixture 방식을 따른다.
- **revision**
  - 올리는 경우: 값 편집, 끌기 Commit·취소, undo·redo, 구조 명령, 묶음 안 SpawnActor(End 전에 오른다), 명령 밖 `EditField`, 열린 Transaction 없는 구조 진입.
  - 올리지 않는 경우: 선택 명령, 선택만 담은 undo.
- **`Conflict`**
  - 기대 revision이 다르면 아무것도 바뀌지 않고 지금 revision과 대상별 지금 값을 돌려준다.
  - `AnyRevision`이면 검사하지 않는다.
  - 검증 거부가 `Conflict`보다 먼저다.
- **검증** — 이유마다 음성 시험을 하나씩 둔다. 거부 뒤 값·기록 수·revision이 그대로인지 단언한다.
  - 문서·상태: 문서 없음, 스레드, Busy(끌기 중 다른 명령, 끌기 중 End, Registry를 나눠 쓰는 다른 문서), 읽기 전용, 원격 거부, Transaction 번호, 원격이 남의 Transaction에 섞이는 경우.
  - 대상: 대상 없음, 세대 다름, 다른 문서 객체.
  - 필드와 값: 모르는 경로, 노출 없음, `DisplayOnly`, setter 없는 `ReadOnly`, `canEdit` 거부, 하위 struct 멤버 노출, 편집 위치, `EnableIf` False, `EnableIf` Indeterminate(허용), 형식, 범위(사용자는 자름·NaN은 `InvalidValue`·스크립트는 그대로 씀).
  - 문서 규칙.
  - 양성 시험 하나: setter 있는 `ReadOnly` 필드(`relativeTransform`)를 편집할 수 있다.
- **선택**
  - 방식 다섯과 순서.
  - 살아 있지 않은 handle을 건너뛴 수.
  - 열린 Transaction 안의 변경 두 번이 단계 하나가 된다. Transaction 밖의 변경은 기록이 없다.
  - Busy: 관찰자 콜백 안, 끌기 중, 구조 진입 hook 안. 이때 선택은 그대로다.
  - undo·redo가 앞·뒤 목록과 순서를 되돌린다.
  - 통지 횟수: 호출 하나, batch 하나, 적용 하나에 각각 한 번.
  - Prune 통지.
  - [Spawn, Select]를 undo할 때 Spawn이 실패하는 경우는 "쓴 뒤 실패"다.
- **삭제와 선택**
  - 선택한 Actor 둘을 지우고 undo하면 같은 handle로 되살아나고 선택도 같은 순서로 돌아온다. redo는 다시 뺀다.
  - Actor와 그 Component를 함께 주면 Component는 빠진다. 루트 Component를 주면 `InvalidTarget`이고 선택은 그대로다.
  - 중첩 묶음 안에서 삭제가 실패하면 선택이 돌아온다.
  - Spawn(`select`)을 undo하면 선택이 앞 상태로 돌아간다.
- **끌기**
  - Update 여러 번 → Commit이 undo 하나다. Update 값은 자른다.
  - Cancel은 기록이 없고 시작 값으로 돌아간다.
  - 묶음 안에서 Cancel하면 앞 `SetProperty`는 남는다.
- **묶음** — Begin → `SetProperty` 둘 → End가 undo 하나다.

**단계**

| 단계 | 내용 | 완료 조건 |
|---|---|---|
| ST4d1 | 18.7절 기록부 추가(`ChangesContent`·`TouchesObjects`·통지 종류·`NoteUnrecorded`·`LastOpenStep`), `EditDocument`·`EditDocuments`·`DocumentListener`·revision, `WorldDocument` | revision 시험 — 완료: `WorldDocument_RevisionTracksContent`·`_NonContentStepKeepsRevision`·`_RegistryAndContains`. 구조 진입의 기록 없는 경로는 범위 객체 `UnrecordedChange`가 쓰기 직전에 켜 두고 범위를 벗어날 때 알린다 |
| ST4d2 | `SelectionSet`·`SelectionStep`·`SelectionBatch`·`SelectionListener`·Prune | 선택 시험 — 완료: `Selection_ModesAndOrder`·`_RecordsInOpenTransaction`·`_BatchAndPrune`·`_BusyStates`·`_DeleteUndoRestoresSelection`. 문서 머리는 클래스마다 파일로 나눴다(`DocumentId.h`·`DocumentListener.h`·`EditDocuments.h`). 구조 진입 hook 안 선택 거부 시험은 ST4d5(SpawnActor 명령)와 함께 |
| ST4d3 | 코어 `CanEditTargets`·`ResolvePathFields`·`PathCheckWrite`, `EditCommands`(머리·결과·검증, Transaction 명령, `SetProperty`, undo·redo, `Select`) | 검증·`Conflict`·묶음 시험 — 완료: EditorTests `EditCommand_SetPropertyUndoRedo`·`_ConflictReturnsCurrentValues`·`_DocumentAndStateRejections`·`_TargetRejections`·`_FieldRejections`·`_RangeAndDocumentRule`·`_TransactionGrouping`·`_SelectKeepsRevision`, FoundationTests `EditObjects_PreWriteQueries`. fixture `CommandProbeComponent`(WorldTestFixtures). setter 있는 `ReadOnly` 양성 시험은 `absoluteLocation`으로 한다(`relativeTransform`은 struct 값이라 `FieldValue` 하나로 통째 쓰지 못한다 — 끌기 단계에서 멤버 경로로). 아직 없는 시험: `WrongThread`(다른 스레드 호출), Registry를 나눠 쓰는 다른 문서의 Busy(ST4e) |
| ST4d4 | 끌기 명령, ST4d3 리뷰 반영(18.12절) | 끌기 시험 — 완료: `EditCommand_InteractiveCommitIsOneUndo`·`_InteractiveCancel`·`_EntryAndHistoryRejections`, FoundationTests `ExternalFieldAccess_StagedCheckWriteDoesNotWrite` |
| ST4d5 | `WorldCommands`: Spawn·Destroy·AddComponent·Attach·Detach와 선택, ST4d4 리뷰 반영(18.13절) | 삭제와 선택 시험 — 완료: `WorldCommand_SpawnSelectUndo`·`_AddComponentAttachDetach`·`_DestroyObjectsSelection`, `EditCommand_InteractiveReentryAndImmediateEnd`, FoundationTests `InteractiveEdit_ReentryIsBusy`. 공용 검사는 내부 `Private/Commands/CommandValidation`로 옮겼다. 삭제 실패 시험은 Borrow 안(회수할 수 없어 `Busy`)으로 만든다. 묶음 안 실패는 합쳐서 순변경이 없는 선택 단계가 남아 묶음이 기록 하나를 남긴다(18.4절 기록 4항). 남은 시험: 구조 진입 hook 안 선택 거부, [Spawn, Select] undo 중 Spawn 실패("쓴 뒤 실패") — 진입 hook fixture와 함께 ST4e |

**다른 문서 개정(함께 한다)**
- 07장 7.2 표: 상세 설계를 18장으로 잇는다.
- 08장 SP-WD1: 풀렸다고 적는다(WorldEditing WE1a·WE2).
- 09장 ST4d: 대기를 푼다.
- 15.12절 drag 중 End: 명령 계층이 `Busy`로 막는다(18.6절).
- 전체 계획 22.1절: 명령 대상은 프로세스 안에서 handle이고, 영속 ID는 전달 계층이 바꾼다(STD25).
- 결정 STD21–STD25는 STD17–STD20처럼 이 장에 둔다.

### 18.10 교차 검증 반영(개정 2)

필수 6건, 권장 11건, 참고 5건을 받아 모두 반영했다.

- **필수**
  1. 열린 Transaction 안의 구조 변경이 revision에 늦게 잡혔다 → 기록 시점에 `StepRecorded`를 낸다.
  2. 관찰자도 기록부 통지도 받지 못하는 변경이 있었다 → 기록 없는 구조 진입은 `Unrecorded`로 알린다. World 실행 API 직접 호출은 한계로 적는다.
  3. `ReadOnly`를 `NotEditable`로 분류하면 Transform 편집이 막혔다 → setter가 있는 `ReadOnly`는 편집할 수 있다.
  4. `Disabled` 판정이 EditorMetadata 3.4절·UE와 달랐다 → EditCondition 결과가 False일 때만 `Disabled`다.
  5. 끌기 취소와 실패 취소가 바깥 묶음 전체를 취소했다 → 깊이 0에서 직접 연 범위만 `Cancel`한다.
  6. STD24가 EditorMetadata 규칙 6과 충돌했다 → 스크립트는 자르지 않고 그대로 쓴다.
- **권장**
  1. 선택 기록의 진입 Busy 조건 → 기록할 수 없으면 바꾸지 않고 `Busy`. 바뀐 것이 없으면 확보를 돌려놓는다.
  2. 클릭마다 기록부 전체를 훑는 비용 → `TouchesObjects`.
  3. `AppendChanged` 0일 때의 "쓴 것" 판정 → 선택이 바뀌면 1을 낸다.
  4. 구조 진입 도중의 선택 변경 → `Busy`.
  5. CanEdit가 사전 검증에 없었다 → `CanEditTargets`.
  6. 하위 경로 검사 → 경로 마디마다 노출·`EnableIf`를 보고, 범위는 잎 필드 메타로 본다.
  7. 끌기 값의 범위 처리 → 갱신마다 검사한다.
  8. NaN 등 자를 수 없는 값 → `InvalidValue`.
  9. 끌기 Busy의 단위 → Registry 단위, 끌기 자신의 갱신은 예외.
  10. `DestroyObjects`의 실패·혼합 규칙 → 미리 거부, 목록 정리, 실패 때 선택 복원, 이름 정정(`DestroyComponentsRecorded`).
  11. STD25가 전체 계획 22.1절과 달랐다 → 22.1절을 함께 고친다.
- **참고**
  - UE의 undo 때 선택 복원 시점, 스크립트 검증이 UE보다 엄격한 점을 18.2절에 적었다.
  - 합친 선택 단계가 순변경 없는 경우를 적었다.
  - 원격 출처가 남의 Transaction에 섞이는 경우를 `TransactionMismatch`로 했다.
  - revision 검사를 마지막으로 옮겨, 충돌 값을 늘 채울 수 있게 했다.

### 18.11 개정 기록

| 개정 | 날짜 | 내용 |
|---|---|---|
| 8 | 2026-12-08 | ST4d5 `WorldCommands`(`CommandResult::created`, `UnsupportedDocument`, `EditDocument::AsWorldDocument`, `DestroyObjects` 분류), ST4d4 리뷰 반영(18.13절): 끌기 재진입 Busy(명령·코어), 문서의 끝나지 않은 끌기 `Fatal`, hook 쓰기도 남는 범위 규칙, 묶음 안 끌기 번호 한계 |
| 7 | 2026-12-08 | ST4d3 리뷰 반영(18.12절): 명령 진입 검사 `CheckCommandEntry`, 범위는 늘 `End`, Undo·Redo 적용 전 거부 `Rejected`(`NoHistory`·`UndoBarrier`), `ShuttingDown`, 이유 표 정리, `PathCheckWrite` staged·한계, 공유 깊이·`Select` 중첩 한계. ST4d4 끌기 명령 시그니처(머리의 끌기 번호)·수명 |
| 6 | 2026-12-08 | ST4d3 구현 반영: `CommandResult::selection`, `EditCommands` 클래스, `CancelTransaction` 깊이 1 규칙, 단계 표 |
| 5 | 2026-12-08 | ST4d2 리뷰 반영(18.4절): 합치기 경로 진입 검사·검사 뒤 Prune, Prune 시점에 `contentChanged`, 묶음 cause 규칙, 선택 단계 수 검사(`Fatal`) |
| 4 | 2026-12-08 | ST4d3 설계 보강: 코어 질의 `ResolvePathFields`·`PathCheckWrite`·`NoTargetIndex`(18.7절), `CheckEdit` 시그니처(18.3절) |
| 3 | 2026-12-08 | ST4d1 리뷰 반영(18.7절): `StepRecorded` 통지 중 Busy, 기록 실패 뒤 `Unrecorded`, 적용 통지에서 값 쓰기 제외, `Finalized` 예외, 적용 중 구조 진입 Busy |
| 2 | 2026-12-08 | 교차 검증 반영(18.10절): revision 원천(기록 시점·기록 없는 구조 진입·한계), 편집 가능 판정(ReadOnly·EnableIf·canEdit·하위 경로), 범위 규칙 6, 중첩 범위 취소, 선택 Busy·구조 진입 중 금지·`TouchesObjects`, `DestroyObjects` 규칙, 검증 순서(revision 마지막) |
| 1 | 2026-12-08 | 초안 |

### 18.12 ST4d3 리뷰 반영(개정 7)

필수 2건, 권장 5건, 참고 7건을 받았다.

- **필수**
  1. 편집 관찰자 콜백 안에서 부른 `Select`·`SetProperty`가 범위를 연 뒤 거부되면 `Cancel`도 Busy라 Transaction이 열린 채 남았다 → 기록부 명령 진입 검사(`CheckCommandEntry`)로 범위를 열기 전에 `Busy`로 거른다. 명령 범위는 늘 `End`로 닫는다(빈 범위는 `End`가 버린다).
  2. `PathCheckWrite`가 staged 객체의 객체 밖 최상위 필드를 dispatcher로 실제로 썼다 → 검사는 그 분기로 가지 않는다. 시험 `ExternalFieldAccess_StagedCheckWriteDoesNotWrite`.
- **권장**
  1. 원소 존재는 쓸 때만 안다 → 18.7절 한계와 `PathCheckWrite` 주석에 더했다.
  2. Undo·Redo의 적용 전 거부가 `Failed`였다 → `CanUndo`·`CanRedo`를 먼저 보고 `Rejected`(`Busy`·`NoHistory`·`UndoBarrier`). `Begin`의 Busy 실패는 명령 진입 검사가 먼저 거른다.
  3. 거부·무변경 `Select`도 Transaction 통지를 냈다 → 선택 진입 거부는 범위 전에 거른다. 무변경 선택의 통지는 한계로 적었다(18.6절 명령 표).
  4. 이유 표 → `CanEditTargets` 오류는 Busy·StaleTarget·NotEditable로 가른다, struct 통째 쓰기(`AggregateValue`)·검증 hook struct 안(`InsideValidatedStruct`)은 `NotEditable`, 종료는 `ShuttingDown`.
  5. 시험 빈틈 → 관찰자 콜백 안 명령, 열린 Transaction 안 Undo, 원격 End·Cancel, Redo `NoHistory`를 더했다. 남은 것: 일부 대상만 쓰인 `Failed`(쓰기 단계 실패를 만드는 fixture가 필요하다)와 중첩 범위의 `Failed`, 원소·InstancedStruct·Optional 경로 모양, `EnableIf` 평가 실패, 파생 타입이 섞인 다중 대상, 코어 `PathWrite`와 갈리는 경우(viaSetter 하위·getter·hook struct·external 최상위)는 ST4e 시험 묶음으로 미룬다.
- **참고** — `owners` 주석을 구체 타입으로 고쳤다. `Conflict` 값 누락, 공유 깊이, `Select` 중첩을 18.5·18.6절에 적었다. `CheckDocument`의 겹친 검사는 명령 진입 검사 하나로 모았다. 나머지(검증 순서·checkOnly 위치·자른 값 재검사 불필요 등)는 확인 결과다.

### 18.13 ST4d4 리뷰 반영(개정 8)

필수 1건, 권장 4건, 참고 5건을 받았다.

- **필수** — 끌기 갱신의 관찰자 안에서 같은 끌기의 `Commit`·`Cancel`을 부르면, 끌기를 지운 뒤 바깥 갱신이 해제된 상태를 썼다 → 명령 계층 `Drag::stepping`과 코어 `InteractiveEdit` 재진입 막이(`Busy`). 시험 `EditCommand_InteractiveReentryAndImmediateEnd`·`InteractiveEdit_ReentryIsBusy`.
- **권장**
  1. 끌기 중 문서를 부수면 소멸자가 부서진 기록부를 썼다 → 문서가 끝나지 않은 명령 끌기 수를 세고 남은 채 소멸하면 `Fatal`(`Drag::document`로 센다).
  2. Commit 실패로 끌기가 남는 경로 → 헤더 주석·18.6절 끌기 수명에 적고, Commit 값 거부 뒤 계속되는 시험을 더했다.
  3. `End` 전환으로 hook이 쓴 필드도 남는다 → 18.6절 범위 규칙에 적었다.
  4. 시험 빈틈 → Begin 직후 Commit·Cancel, 끌기 중 Undo Busy, 끌기 중 구조 명령 Busy를 더했다. staged external 필드의 ReadOnly 음성 시험은 fixture에 ReadOnly external 필드가 없어 미룬다(ST4e).
- **참고** — 묶음 안 끌기 번호 한계를 18.6절에 적었다. 나머지(swap·Interactive 플래그·경로 복사·소멸 순서·staged 분기·이유 표)는 확인 결과다.
