## 15. Transaction(ST4a 상세 설계)

`EditorBackend`의 undo/redo 기반이다. 이 장은 ST4b(값 변경 Transaction)의 기준이고, 구조 변경(ST4c)·문서(ST4e)·노드 그래프(ST4f)가 붙을 자리를 정한다. 상태: 개정 15(2027-01-02 — 15.13절 3·4: 끝난 객체의 구조 기록은 그 항목만 빠짐, [Prefab 40장](../Prefab/40-Pf10cPropagation.ko.md) PF10c1). 개정 14(2026-12-29 — 15.13절 3: 없는 동안 형이 바뀐 대상은 되살린 뒤 묶음). 개정 10(2026-12-16 — RM1b 리뷰 반영, 15.13절: 단계 Remap은 바꿨는지를 돌려줌, 바뀐 것이 있을 때만 `HistoryChanged`, 수명 조회 오류는 실패, to가 ended에도 있음 거부, 예약된 비우기면 바로 reset, 빈 값 단계는 남김, 결과 수 정의). 개정 9(2026-12-16 — RM1a 리뷰 반영, 15.13절: 열린 편집이면 구간 열기 Busy, 지금 없는 대상은 다시 묶지 않음). 개정 8(2026-12-16 — RM1 설계 교차검증 반영, 15.13절: 다시 묶기는 같은 값 형 레코드만, 상자 안 weak 교체, ended는 기록별 처리, 있음 고정 다시 잡기, 순수 가상 단계 Remap, `NotifyFrameEnd` 순서, `HoldBusy` 뺌, 문서 Bump 미루기). 개정 7(2026-12-16 — reload remap, 15.13절 — [40장](40-PeerRequests.ko.md) RM1). 개정 6(2026-12-16 — 편집 동반 필드 기록, 15.4절·15.6 (b) — [40장](40-PeerRequests.ko.md) 40.9절 EF1). 개정 5(2026-12-08 — 15.5절 dirty 임시 규칙을 [19장](19-EditDocuments.ko.md) 19.3절로 대신함). 개정 4(2026-12-08 — ST4c 해소 표기: 15.4절 대상 순서·15.6 (e), [17장](17-StructuralChanges.ko.md)). 개정 3(2026-12-04 — ST4b 구현과 구현 리뷰 반영, 15.12절). 개정 1 초안, 개정 2 교차 검증 반영(15.10절).

UE 근거는 5.8.4(`release`, commit `f45729c0b6f0`)의 `Editor/UnrealEd/Classes/Editor/TransBuffer.h`(`UTransBuffer` — 66–135행 `BeginInternal`), `Editor/UnrealEd/Private/EditorTransaction.cpp`(`FTransaction::IsTransient` 515–527행, `SaveObject` 701–783행, `Apply` 814–957행, `UTransBuffer::End` 1299–1371행, `Reset` 1373–1409행, `Cancel` 1411–1463행, `CanUndo` 1465–1500행, `CanRedo` 1502행, `Undo` 1615행, `Redo` 1682행), `Editor/UnrealEd/Private/ScopedTransaction.cpp`(`FScopedTransaction`)다.

### 15.1 이미 있는 기반

Transaction은 코어가 만들어 둔 편집 진입점 위에 기록부만 얹는다. 새 쓰기 경로를 만들지 않는다.

| 기반 | 위치 | Transaction이 쓰는 방식 |
|---|---|---|
| 편집 진입점 `EditObjects`·`EditField`·`InteractiveEdit` | `ObjectRuntime/Object/EditObjects.h`(CN-D19·CN-D27) | 화면·명령이 값을 바꾸는 유일한 길이다. Transaction은 이것을 부르지 않고 관찰만 한다 |
| 편집 관찰자 `EditObserver`·`EditObservers` | 같은 파일(CN-D18) | 기록부가 관찰자 하나로 붙는다. `OnBeforeEdit`에서 기록하고 `OnAfterEdit`·`OnEditCancelled`에서 확정·철회한다 |
| 기록 `CaptureUndoValue` | 같은 파일(CN-D28) | (객체, 최상위 필드)의 메모리 값을 상자로 분리한다 |
| 참조 기록 `CaptureUndoReferences`·`UndoReferenceValue` | 같은 파일(17.11절 ST4c3a) | 강한 참조 최상위 필드(ObjectRef·ObjectRefArray·ObjectRefMap)의 handle 내용과 StructRefArray의 원소(17.11절 ST4c3a2), 강한 참조를 담은 struct 값(ST4c3a3, 그 안의 참조 배열은 ST4c3a4)을 기록한다. `UndoTarget::referenceFields`·`references`로 값 자리와 한 묶음에서 맞바꾼다(객체 원자). 정적 배열 안 참조는 `Unsupported`다 |
| 참조자 찾기·강제 끊기 `FindStrongReferrers`·`CollectStrongReferrers`·`UndoReferenceValue::ReplaceTargets`(옛 `NullTargets`)·`TransactionHistory::CutStrongReferences` | `Object/ObjectRegistry.h`·`Object/EditObjects.h`·기록부(17.11절 ST4c3c c1) | 삭제 1단계: 대상을 강한 간선으로 가리키는 필드를 찾고, 끊기 전 내용을 확정 참조 기록으로 남긴 뒤 강제 되쓰기로 null로 끊는다. 기록할 수 없는 자리가 남으면 `Unsupported` |
| 적용 `ApplyUndo` | 같은 파일(CN-D28) | 상자와 객체 값을 맞바꾼다. 같은 기록을 다시 적용하면 redo다 |
| 적용 중 표시 `ObjectRegistry::IsApplyingUndo` | ObjectRuntime | 적용 동안의 편집을 새 기록으로 잡지 않는다(UE `GIsTransacting`). 코어는 적용 중의 일반 편집을 막지 않으므로 기록부가 이 표시를 반드시 본다 |
| 편집 출처 `EditOrigin` | `Object/EditChange.h` | `Undo` 출처는 `OnUndoApplied`에만 붙는다 |

확인한 코어 동작(교차 검증): Interactive Begin의 `OnBeforeEdit` 안에서 `CaptureUndoValue`가 된다(`EditObjectsTests.cpp`). Update·Commit은 관찰자 `OnBeforeEdit`를 다시 부르지 않는다. `ApplyUndo`에는 Before가 없고 `IsApplyingUndo`는 필드 통지 동안에도 서 있다.

### 15.2 형식

| Rocks | UE 5.8 대응 | 책임 |
|---|---|---|
| `TransactionHistory` | `UTransBuffer` | Registry 하나의 undo/redo 목록, 열린 Transaction, 중첩 깊이, 예산, 장벽, 상태 통지 |
| `Transaction` | `FTransaction` | 제목·문맥 이름·id·대상 목록(`UndoTarget`과 상자, 대상마다 교환 상태), 적용 |
| `TransactionScope` | `FScopedTransaction` | 한 함수 안의 Begin·End(RAII)와 명시 `Cancel` |
| `TransactionToken` | `FScopedTransaction`의 `Index` | 여러 프레임에 걸친 작업(drag)이 쥐는 열린 Transaction 표지. 이동만 된다 |
| `TransactionRecorder` | `GUndo->SaveObject`(`UObject::Modify`) | `EditObserver` 구현. 열린 Transaction에 기록을 더하고 확정·철회한다 |
| `TransactionEvent` | `ETransactionStateEventType`·`UndoBufferChangedDelegate` | Started·Finalized·Canceled·UndoApplied·RedoApplied·HistoryChanged |

- 모두 `EditorBackend` 모듈, 에디터 데이터 빌드(`ROCKS_WITH_EDITOR_DATA`)에서만 컴파일한다(편집 진입점이 그 조합에만 있다 — CN-D26).
- `TransactionHistory`는 `ObjectRegistry` 하나에 묶이고 소유 스레드(게임 스레드)에서만 쓴다. Registry가 여럿이면(Tryout session) 기록부도 Registry마다 따로다.
- **관찰자 목록 소유:** `ObjectRegistry::SetEditObservers`는 목록 포인터 하나를 교체하므로, `EditorBackend`가 Registry마다 `EditObservers` 하나를 소유하고 그것을 건다. 기록부·dirty 표시·Inspector 갱신은 그 목록에 `Add`만 한다. 해제 순서: 기록부를 목록에서 `Remove` → 기록부 해제(상자가 `ObjectAllocator`와 type lease를 쥐므로 Registry보다 먼저) → 목록 떼기(`SetEditObservers(nullptr)`) → 목록 해제.

### 15.3 열기·닫기·취소

UE `UTransBuffer`의 중첩 규칙을 따르고, Transaction마다 id(늘어나기만 하는 번호)를 둔다.

1. **Begin(제목, 문맥 이름) → id** — 중첩 깊이를 올린다. 깊이 0→1일 때만 새 `Transaction`을 연다:
   - redo 목록(되돌린 Transaction들)을 떼어 둔다(UE `RemovedTransactions`). 취소·빈 Transaction이면 되살린다.
   - redo 목록이 없으면 예산을 넘은 만큼 가장 오래된 Transaction부터 떼어 둔다(15.5절).
   - 열린 Transaction을 목록 끝에 둔다. 통지 `Started`.
   - 적용 중(`IsApplyingUndo` 또는 기록부 자체의 적용 중 표시 — 15.7절)이면 `Busy`(UE `ensure(!GIsTransacting)`).
   - 깊이 1 이상에서의 Begin은 바깥 Transaction의 id를 돌려준다.
2. **End(id)** — 그 id가 열린 Transaction이면 깊이를 내린다. 1→0일 때 닫는다:
   - **확정된 기록**(15.4절)이 하나도 없으면 그 Transaction을 버리고 떼어 둔 것을 되살린다(UE `IsTransient`는 "변경 없음"이면 버린다 — 515–527행. 빈 Transaction이 redo를 지우지 않게 한다).
   - 확정된 기록이 있으면 떼어 둔 것을 해제한다. 통지 `Finalized`, `HistoryChanged`.
   - **이미 취소된 id의 End는 아무것도 하지 않는다**(바깥 범위가 안쪽 Cancel 뒤 소멸하는 정상 경로 — UE도 깊이 0 End를 조용히 넘긴다, 1306–1308행).
   - 열린 적이 없는 id·깊이 0에서 모르는 id의 End는 `InvalidArgument`(짝 실수를 드러낸다).
3. **Cancel(id)** — 바깥 Transaction 전체를 취소한다(중첩 안쪽에서 불러도 전체다 — UE도 부분 취소를 지원하지 않는다):
   - **진행 중인 `InteractiveEdit`가 있으면 `Busy`를 돌려주고 Transaction을 그대로 둔다.** 호출자는 먼저 `InteractiveEdit::Cancel`로 drag를 되돌린다(그러면 그 편집의 기록은 철회된다 — 15.4절). drag 중 Esc의 순서가 이것이다.
   - Transaction을 목록에서 뗀 뒤(적용 중 재진입이 그것을 해제하지 못하게) 확정된 기록을 되쓴다(`ApplyUndo`, 출처 Undo). 기록이 0개면 `ApplyUndo`를 부르지 않는다(빈 targets는 `InvalidArgument`).
   - **되쓰기:** UE `Cancel`은 기록만 버리고 바뀐 값을 그대로 둔다. Rocks는 되돌린다 — 취소 뒤 기록 없는 변경이 남으면 다음 undo가 그것을 건너뛰어 상태가 어긋나기 때문이다.
   - `ApplyUndo`가 Failure(`ShuttingDown`·`OutOfMemory` 등 — 아무것도 쓰지 않음)면 Transaction을 목록에 되돌리고 열린 상태를 유지한 채 오류를 돌려준다(호출자가 End로 확정하거나 다시 Cancel한다). 대상별 실패(살아 있지 않은 객체)는 로그로 남기고 결과로 돌려준다.
   - 성공하면 Transaction을 해제하고 떼어 둔 redo·예산 초과분을 되살린다. 깊이 0. 통지 `Canceled`.
4. **TransactionScope** — 생성자가 Begin, 소멸자가 End(그 id)다. `Cancel()` 뒤 소멸자는 End를 부르지 않는다(UE `IsOutstanding`). 다른 쪽이 이미 취소한 범위는 `Abandon()`으로 놓는다(아직 열려 있으면 계약 위반이다). Begin이 실패한 범위는 아무것도 하지 않고(`IsOpen()` 거짓) 원인을 로그로 남긴다.
5. **TransactionToken** — 여러 프레임에 걸친 작업용이다. `TransactionHistory::BeginToken(제목)`이 열고, 토큰의 `End()`·`Cancel()`이 닫는다. 끝내지 않고 소멸하면 End다(drag가 놓쳐도 기록이 남게 — 소멸 경로는 경고 로그). **규칙:** `InteractiveEdit::Begin`은 열린 Transaction(범위나 토큰) 안에서 부른다. Update는 `OnBeforeEdit`를 다시 부르지 않으므로 drag 중간에 연 Transaction은 아무것도 기록하지 못하기 때문이다. 열린 Transaction 없이 Begin한 drag는 15.4절 규칙대로 진단 로그가 남는다.

### 15.4 기록

`TransactionRecorder`가 15.2절 목록에 붙는다.

**기록을 만들 때.** `OnBeforeEdit`에서, 열린 Transaction이 있고 출처가 `Undo`가 아니고 적용 중이 아닐 때. 열린 Transaction 없이 일어난 편집은 기록하지 않고 진단 로그를 남긴다(UE도 `GUndo`가 없으면 기록하지 않는다. Rocks는 조용히 넘기지 않는다).

**무엇을.** 편집 묶음의 객체마다 항목 경로의 최상위 필드(`EditItem::path.steps[0].fieldId`)를 `CaptureUndoValue`로 분리한다. 상자의 allocator는 `registry.ObjectAllocator()`다(CN-D28). 이어서 그 객체의 편집 동반 필드(`EditBatch::companions` — 형 hook이 알린, `AfterEdit`가 함께 쓰는 최상위 필드, CN-D31·40장 40.9절)를 같은 방식·같은 첫 기록 규칙으로 기록하고, 확정 판정의 "이번 편집이 쓴 칸"에도 넣는다(개정 6).

**첫 기록만.** (객체, 최상위 필드)마다 첫 기록만 둔다. 같은 객체의 새 필드는 같은 대상의 필드 목록에 붙인다(UE `SaveObject`가 객체의 첫 `Modify`만 저장하는 것과 같다). drag는 Begin의 `OnBeforeEdit`에서 시작 값 하나만 남는다.

**잠정 기록과 확정.** `OnBeforeEdit`가 만든 기록은 **잠정**이다. 그 편집이 실제로 쓴 객체만 확정한다(CN-D19 "Transaction은 쓰인 객체(Partial 포함)를 기록"):
- 일반 편집(`EditObjects`·`EditField`): `OnAfterEdit`의 객체별 결과에서 `Written`·`Partial`인 객체의 이번 편집 기록을 확정하고, `NotWritten`·`cancelled`인 객체의 이번 편집 기록은 철회한다(상자 해제, 그 필드를 대상에서 뺌 — 대상의 마지막 필드면 대상도 뺀다). `OnEditCancelled`(BeforeEdit 실패)는 이번 편집 기록 전부를 철회한다.
- Interactive: Begin의 기록은 Update의 `OnAfterEdit`(kind `Interactive`)에서는 잠정 그대로 두고 쓰인 객체만 표시한다. Commit의 `OnAfterEdit`(kind `Committed`)에서 쓰인 적이 있는 객체를 확정하고 나머지를 철회한다. Cancel의 `OnEditCancelled`는 쓰이지 않은 객체(되쓰기 성공 — cancelled)의 기록을 철회한다. 되쓰기에 실패해 drag 값으로 남은 객체(쓰인 채 — `InteractiveEdit::Cancel`이 이어서 `OnAfterEdit(Committed)`로 알린다)의 기록은 남겨 그 After가 확정한다. `OnEditCancelled` 일반 규칙도 같다: 결과가 쓰인 객체는 철회하지 않는다.
- **편집 짝 가르기:** 잠정 기록은 "어느 편집이 만들었나"로 묶어야 한다. 관찰자 콜백 안의 재진입 편집이 Before·After를 겹쳐 부를 수 있으므로 기록부는 열린 편집의 스택을 둔다. 지금 `EditBatch`에는 편집 일련번호가 없어 Interactive의 Begin·Update·Commit과 그 안의 재진입 편집을 확실히 가를 수 없다. **코어 보강(선행 SP-RF7):** `EditBatch::serial`(편집 진입점 호출 하나마다 늘어나는 번호 — Interactive는 Begin부터 Commit·Cancel까지 같은 번호)을 더한다. ObjectRuntime의 작은 변경이고 ST4b와 같은 묶음에서 한다([변경 통지](../ChangeNotification.ko.md)에 개정으로 적는다).
- 이미 확정된 (객체, 필드)를 뒤 편집이 다시 바꿔도 새 기록을 만들지 않으므로 철회 대상이 아니다(첫 기록 규칙).
- **재진입 같은 칸:** 바깥 편집이 (객체, 필드)의 잠정 기록을 만든 뒤 관찰자 안의 편집이 같은 칸을 쓰면, 첫 기록 규칙으로 안쪽 편집은 기록을 만들지 않는다. 그래서 확정 판정은 일련번호만이 아니라 (객체, 항목 최상위 필드)로도 한다: 편집 After에서 쓰인 객체의 같은 필드 잠정 기록은 다른 편집이 만든 것이어도 확정한다(바깥 편집이 그 객체를 쓰지 못해도 안쪽이 쓴 변경이 기록 없이 남지 않게). 철회는 그 편집 번호의 기록만이다.

**기록 실패.** 받지 않는 참조 모양(정적 배열 안 참조, weak 참조나 ObjectRefMap을 담은 struct, 복사할 수 없는 StructRefArray 원소 — `Unsupported`), 할당 실패 등으로 상자를 만들지 못하면 그 필드는 대상에 넣지 않는다(빈 상자를 넣으면 `ApplyUndo`가 그 객체 전체를 준비 실패로 처리한다). Transaction에 "기록 불완전" 표지를 붙이고 원인을 로그로 남긴다. 표지가 있는 Transaction도 확정된 기록은 정상으로 undo하고, undo할 때 "일부 변경은 되돌리지 못한다"를 결과와 로그로 알린다. 실패만 있고 확정된 기록이 없는 Transaction은 End에서 빈 Transaction처럼 버리되 표지의 로그는 남는다. 강한 참조 최상위 필드(ObjectRef·ObjectRefArray·ObjectRefMap·StructRefArray)는 `CaptureUndoValue`가 `Unsupported`일 때 `CaptureUndoReferences`로 기록하고, 기록부가 반대쪽 handle을 고정한다(17.11절 ST4c3b — CN-D28 (c) 해소).

**대상 순서.** 적용 때 하위 객체·component가 owner보다 먼저 `AfterUndo`를 받아야 한다(UE `ChangedObjects.KeyStableSort`). ObjectRuntime은 owner 관계를 모르므로 기록부가 대상 순서를 정한다. 값 단계 하나의 대상을 Outer 사슬이 깊은 것부터 둔다(같은 깊이는 기록 순 — 17.11절 개정 19에서 구현). 순서는 단계 안에서만 보장된다(단계마다 `ApplyUndo`를 따로 부른다).

### 15.5 undo·redo와 예산

- **Undo** — 이유와 함께 거부하는 경우: 열린 Transaction이 있다(`Busy` — UE `CanUndo` 거짓), 진행 중 `InteractiveEdit`가 있다(`Busy` — 코어 `CheckEditEntry`도 거부한다), 적용 중이다(`Busy`), undo 장벽 아래다(`Unsupported`), 되돌릴 것이 없다(`NotFound`). 아니면 가장 최근의 되돌리지 않은 Transaction을 `ApplyUndo`로 적용한다(교환이라 방향 인자가 없다).
- **Redo** — 가장 최근에 되돌린 Transaction을 같은 기록으로 다시 적용한다(UE 1579행).
- **개수 갱신 시점:** `ApplyUndo`가 Success(대상별 실패 포함)일 때만 undo 위치를 옮기고 통지한다. Failure면 위치를 그대로 두고 오류를 돌려준다(UE는 적용 전에 `UndoCount`를 올린다 — 1638행. Rocks는 실패한 적용이 위치를 옮기지 않게 한다).
- **대상별 교환 상태:** 대상마다 "지금 상자에 있는 값이 기록 당시 값인가(되돌릴 쪽) 적용 뒤 값인가(다시 할 쪽)"를 둔다. `ApplyUndo` 결과의 객체별 `write`가 `Written`인 대상만 상태를 뒤집는다. undo할 때는 "되돌릴 쪽" 대상만, redo할 때는 "다시 할 쪽" 대상만 넘긴다. 그래서 한 번 실패했던 대상이 다음 방향에서 성공해도 옛 값이 들어가지 않는다(일시 실패·handle 재매핑에서 교환 방향이 어긋나는 것을 막는다). 상태가 맞지 않아 빠진 대상은 결과로 알린다.
- **적용 결과:** 대상별 실패(Discard된 객체 `StaleHandle`·`Destroyed`, reload 뒤 `TypeMismatch`)는 그 대상을 건너뛴 채 나머지를 적용하고 결과(`EditOutcome`)와 로그로 알린다.
- **dirty:** 기록부가 Transaction마다 패키지 기록(`wasDirty`, 저장 수)을 남기고 dirty를 켜며, undo·redo·Cancel은 적용 전에 dirty fence 규칙으로 dirty를 정한다(UE `bWasDirty`·dirty fence — 832–842행). 규칙 전체는 [19장](19-EditDocuments.ko.md) 19.3절이다(ST4e1에서 이전의 임시 규칙 "되쓴 패키지는 dirty"와 `SetRewriteHandler`를 지웠다).
- **예산:** 상자의 바이트 크기를 재는 API가 없다(`DetachedValue`·값 연산표에 크기 조회가 없고, 상자 allocator가 `ObjectAllocator`로 고정이라 계수 allocator도 쓸 수 없으며, 교환마다 크기가 바뀐다). 그래서 ST4b의 예산 단위는 **상자 수**와 **Transaction 수**다(이름 있는 상수 둘, 에디터 설정으로 바꿀 수 있게). 넘으면 새 Transaction을 열 때 가장 오래된 것부터 버린다(UE와 같다 — 열린 Transaction은 끊지 않는다). 바이트 예산은 코어에 값 트리 크기 추정(`EstimateDetachedBytes`)이 생기면 바꾼다(선행 SP-RF8, 열린 항목).

### 15.6 CN-D28 계약의 처리

| CN-D28 | 이 장의 처리 |
|---|---|
| (a) (객체, 최상위 필드)마다 첫 기록, 새 필드는 같은 대상에 붙임 | 15.4절 "첫 기록만" |
| (b) setter·`Apply`·hook·쓰기 콜백이 바꾼 다른 필드의 기록(UE `Modify`) | ST4b는 편집 항목의 최상위 필드만 기록한다. hook(`AfterEdit`)이 함께 쓰는 필드는 편집 동반 필드로 기록한다(개정 6 — CN-D31, 40장 EF1). setter·쓰기 콜백의 부수 변경 기록 요청(`RecordModify(object, field)`)은 첫 사용처(asset-set의 원본 재구성·설정 정규화)와 함께 더한다 |
| (c) 강한 참조 필드는 상자로 기록할 수 없다 | 해소(ST4c3b): 최상위 참조 필드는 참조 기록, 받지 않는 모양만 15.4절 "기록 실패" |
| (d) undo의 패키지 dirty 상태 | 해소 — 19장 19.3절(패키지 기록·dirty fence, ST4e1) |
| (e) 삭제 취소로 다시 만든 객체의 handle 재매핑 | 해소(ST4c): 재매핑하지 않는다. 삭제 undo는 붙잡은 슬롯(`ObjectSlotHold`)에 같은 handle로 되살린다(17.3·17.4절 STD17). 값·참조 기록의 handle은 그대로 맞다 |
| (f) reload(type revision 교체) 뒤 기록은 적용이 `TypeMismatch` | 해소(RM1 — 15.13절): Sparks reload는 비우지 않고 handle을 바꾸고 FieldId로 다시 묶는다(UE `OnObjectsReinstanced`). 다시 묶지 않은 기록이 남으면 적용이 그 대상을 결과로 알린다 |

### 15.7 그 밖의 연산과 재진입

- **적용 중 표시:** 기록부는 `ApplyUndo`를 부르는 동안 자체 표시를 세운다. 그동안 `AfterUndo` hook·`OnUndoApplied`·필드 통지 구독자 안에서 부른 Begin·End·Cancel·Undo·Redo·Reset·장벽 변경은 모두 `Busy`다. `ApplyUndo`가 쥔 대상 목록·상자를 해제하지 못하게 하기 위해서다(UE `Reset`의 `ensure(!GIsTransacting)`, `CanUndo`·`CanRedo`가 진행 중 거짓 — 1468·1505행).
- **Reset(이유)** — 모든 기록과 장벽을 비운다(UE 1403행 `ClearUndoBarriers`). 열린 Transaction이 있거나 적용 중·상태 통지 발행 중이면 `Busy`(UE는 경고 뒤 비운다 — Rocks는 열린 범위가 끝난 뒤 다시 부르게 한다). 문서를 닫거나 World를 바꿀 때 쓴다.
- **RequestReset** — 지금 비울 수 없을 때 비우기를 예약한다. 쉬고 있으면 바로 비우고, 아니면 End·Cancel·Undo·Redo가 끝나 기록부가 쉬게 될 때 비운다(`ResetRequested`로 본다, Reset이 성공하면 풀린다). 기록 단계가 더는 적용될 수 없게 된 쪽(노드 그래프 등록표 변경·고장 세션 — NodeGraph 8.7절)이 부른다.
- **undo 장벽** `PushUndoBarrier`·`PopUndoBarrier` — 장벽 시점보다 앞으로는 undo하지 않는다(UE `SetUndoBarrier` — 에셋 편집기를 연 동안). 장벽은 중첩된다. 열린 Transaction이 있으면 `Busy`다(Begin이 저장한 장벽을 빈 End·Cancel이 되살리므로 그 사이의 변경이 섞이지 않게). 예산·개수 상한으로 가장 오래된 Transaction을 버리면 장벽 위치에서 버린 수를 빼고 0 아래로는 내리지 않는다(UE는 보정하지 않는다 — 장벽이 다른 Transaction을 가리키게 된다). redo 목록이 지워질 때 그 위치보다 위의 장벽도 내린다.
- **조회** — `CanUndo`·`CanRedo`(거부 이유 문자열 포함 — 열린 Transaction·진행 중 drag·적용 중·장벽·없음. 메뉴 항목이 비활성 이유를 툴팁으로 보인다), 다음 undo·redo 제목, 개수, 상자 수. Strata의 Edit 메뉴와 undo 기록 패널이 쓴다.
- **통지** — `TransactionEvent`를 구독자에게 보낸다. 구독자 목록은 `EditObservers`와 같은 규칙이다(발행 중 추가는 다음부터, 제거는 즉시).

### 15.8 선행

| ID | 내용 | 소유 |
|---|---|---|
| SP-RF7 | `EditBatch::serial` — 편집 진입점 호출마다 늘어나는 번호(Interactive는 Begin부터 끝까지 같은 번호) | ObjectRuntime, 변경 통지 개정. ST4b와 같은 묶음 |
| SP-RF8 | 상자 값 트리의 바이트 추정 | ObjectRuntime. 바이트 예산을 쓰게 될 때(열린 항목) |

### 15.9 시험(ST4b 완료 기준)

`EditorTests`(창·장치 없음, 리플렉션 시험 fixture 객체). 직렬화 왕복 비교는 "편집 → undo 뒤 객체 그래프 직렬화가 편집 전과 같다, redo 뒤가 편집 뒤와 같다"로 한다(09장 ST4 완료 기준).

- 양성: 값 편집 하나의 undo·redo, 여러 객체·여러 필드 한 편집, drag(Begin → Update × N → Commit)가 undo 하나이고 시작 값으로 간다, 같은 Transaction 안의 두 편집이 같은 대상에 붙는다.
- 잠정·철회: `NotWritten` 객체(쓰기 콜백 실패)는 기록되지 않는다, `BeforeEdit` 실패 편집은 기록이 없고 redo 목록이 남는다, Interactive Cancel 뒤 redo 목록이 남는다, 같은 값으로 빠진 객체는 기록이 없다, 재진입 편집(관찰자 안 편집)의 짝이 섞이지 않는다.
- 중첩: 안쪽 End는 닫지 않는다, 안쪽 범위 Cancel 뒤 바깥 범위 소멸이 아무것도 하지 않는다, 모르는 id의 End는 `InvalidArgument`, 토큰을 끝내지 않고 소멸하면 End와 경고.
- 취소: Cancel이 확정 기록을 되돌리고 redo를 되살린다(UE와 다른 점), drag 중 Cancel은 `Busy`이고 Transaction이 남는다, 기록 0개 Cancel은 `ApplyUndo`를 부르지 않는다.
- 적용: 새 Transaction이 redo를 지운다, 적용 중 편집은 기록되지 않는다, hook 안의 Reset·Undo·Begin은 `Busy`, Discard된 객체가 있는 undo가 나머지를 되돌린다, 한 번 실패한 대상이 다음 방향에서 옛 값을 받지 않는다(교환 상태), 적용 Failure가 undo 위치를 옮기지 않는다.
- 기록 실패: 한 객체의 한 필드만 기록 실패하면 나머지 필드는 되돌려진다, 실패만 있는 Transaction은 버려지고 로그가 남는다.
- 예산·장벽: 상자 수·Transaction 수 상한에서 가장 오래된 것부터 버린다, 버린 뒤 장벽 위치 보정, Reset이 장벽을 비운다.
- 공존: 기록부와 다른 관찰자(시험용 dirty 표시)가 같은 목록에서 둘 다 통지를 받는다. undo 뒤 패키지 dirty는 19.3절 fence 규칙을 따른다(시험은 19장 19.10절 ST4e1).
- 통지 순서: Started → Finalized / Canceled, UndoApplied·RedoApplied 뒤 HistoryChanged.

### 15.10 개정 기록

| 개정 | 내용 |
|---|---|
| 1 | 초안 |
| 2 | 교차 검증(리뷰어 1명, 필수 6·권장 6·참고 3) 반영: 잠정 기록과 확정·철회(쓰기 없이 끝난 편집이 기록으로 남아 redo를 지우던 문제), 편집 일련번호 코어 보강 SP-RF7, Transaction id와 취소된 id의 End 무동작(안쪽 Cancel 뒤 바깥 범위 소멸), Cancel의 drag 중 `Busy`·Failure 때 Transaction 유지·기록 0개면 적용 안 함·목록에서 뗀 뒤 적용, 대상별 교환 상태(일시 실패 뒤 방향 어긋남), 기록부 자체 적용 중 표시와 재진입 `Busy`(Reset이 적용 중 상자를 해제하던 문제), 예산 단위를 상자 수·Transaction 수로(바이트 크기 API 없음 — SP-RF8), 기록 실패 필드는 대상에서 뺌, 관찰자 목록 소유와 해제 순서, 개수 갱신은 적용 성공 때만, dirty 임시 규칙, 장벽 보정과 Reset, `TransactionToken`과 "drag는 열린 Transaction 안에서" 규칙, 시험 보강, 표현 정정 |
| 3 | ST4b 구현과 구현 리뷰(필수 1·권장 7·참고 6) 반영 — 15.12절 |
| 4 | ST4c 해소 표기: 15.4절 대상 순서(Outer 깊이 안정 정렬 구현 — 17장 개정 19), 15.6 (e)(같은 handle로 되살려 재매핑 없음) |
| 5 | 15.5절 dirty 임시 규칙·15.6 (d)·15.12절 `SetRewriteHandler`를 19장 19.3절로 대신함(ST4e1) |
| 6 | 편집 동반 필드(`EditBatch::companions` — CN-D31, 40장 40.9절 EF1)를 항목 필드와 같은 첫 기록 규칙으로 기록·확정, 15.6 (b) hook 쪽 해소 |
| 7 | reload remap(15.13절 — 40장 RM1, Sparks EI6f3): 교체 구간, `RemapObjects`(handle 교체·FieldId 다시 묶기·ended면 비움), 구조 단계 `RemapObjects`, 저장 중 `HoldBusy`, 15.6 (f) 해소 |
| 10 | RM1b 리뷰 반영(15.13절): 없음 쪽 항목의 owner가 pairs면 Destroyed(새 Outer 아래로는 같은 handle로 되살릴 수 없다), `StructuralStep::RemapObjects`가 `Result<bool>`(바꿨는지), 바뀐 것이 있을 때만 닫을 때 `HistoryChanged`, `InspectLifecycle`의 StaleHandle 밖 오류는 실패(비움), to가 ended에도 있음 InvalidArgument, 비우기가 이미 예약됐으면 바로 reset, 대상이 다 빠진 값 단계는 남김(적용이 건너뛴다), outcome 수 정의 |
| 9 | RM1a 리뷰 반영(15.13절): 열린 편집이 있으면 구간 열기 Busy, 지금 없는(hold) 대상은 다시 묶지 않음 |
| 8 | RM1 설계 교차검증 반영(15.13절): 다시 묶기는 값 형 레코드가 같을 때만(배치가 바뀐 값은 버림 — 변환은 RM2), 값 상자 안 weak 교체, ended는 값 대상 빼기·참조 null·루트만 비우기, 있음 고정 놓고 다시 잡기, `StructuralStep::RemapObjects` 순수 가상, 셸 순서에 `NotifyFrameEnd`, 입력 검사(to 중복·to가 from에), `HoldBusy` 뺌(모달 프레임은 셸 일을 돌리지 않음), Prune 미루기 대신 문서 Bump 미루기, handle 자리 목록 |
| 11 | 객체를 떠 두고 되쓰기 `CaptureObject`·`RestoreObject`(15.14절 — 머티리얼 편집기 ME6a) |
| 12 | 뜬 내용을 다른 객체에 쓰기 `CopyCapture`(15.14절 6 — 머티리얼 편집기 ME9d2) |
| 13 | 뜬 값의 뒤늦은 기록과 직접 되쓰기 `CaptureForRecord`·`RecordCaptured`·`RevertCaptured`(15.15절 — 에디터 버튼) |
| 14 | 없는 동안 형이 바뀐 대상을 되살린 뒤 묶음(15.13절 3 — `TransactionTarget::needsRebind`, `TransactionOutcome::droppedFields`) |
| 15 | 끝난 객체의 구조 기록은 그 항목만 빠짐(15.13절 3·4 — `StructuralStep::CollectDropped`, `ObjectRemapOutcome::droppedEntries`). 원형에서 노드 하나를 빼는 흔한 일에 기록부 전체가 비지 않게 한다 |
| 15 | 고른 거래를 거꾸로 쓰기 `PlanReversal`·`Reverse`(15.16절 — 에디터 에이전트의 Undo), 거래 수 상한 100 → 1000 |

### 15.11 UE와 다른 점(요약)

- Cancel이 기록한 변경을 되돌린다(UE는 기록만 버린다).
- 쓰기 없이 끝난 편집의 기록을 철회한다(UE는 `Modify` 시점에 기록하고 Transaction 단위로만 "변경 없음"을 판정한다).
- 모르는 id의 End, 열린 Transaction이 있는 Reset, 열린 Transaction 없는 편집, 적용 중 재진입을 드러낸다(UE는 조용히 넘기거나 경고만 한다).
- 실패한 적용이 undo 위치를 옮기지 않고, 대상마다 교환 상태를 둔다.
- 장벽 위치를 오래된 기록을 버릴 때 보정한다.
- 기록은 직렬화 스냅샷이 아니라 최상위 필드 상자 교환이다(CN-D28). 기록부는 전역(`GUndo`)이 아니라 Registry마다다.

### 15.12 구현 기록(ST4b)

- 모듈: `Engine/Source/Editor/EditorBackend`(첫 Editor 그룹 모듈, 이름공간 `rocks::editor`). 파일: `Transactions/Transaction`·`TransactionHistory`·`TransactionRecorder`·`TransactionScope`·`TransactionToken`·`TransactionListener`(`TransactionEventKind`·`TransactionEvent`), `RegistryEditing`(15.2절 관찰자 목록 소유와 해제 순서), `EditorBackendLog`. 시험: `Tests/TransactionHistoryTests.cpp` 14개(`EditorTests` — 06장 6.4절).
- 적용 결과 `TransactionOutcome`(Undo·Redo·Cancel): 객체별 결과 `objects`(`EditOutcome`), 방향이 맞지 않아 건너뛴 대상 수 `skipped`, 기록 불완전 `incomplete`. 로그와 함께 결과로도 알린다.
- 객체별 교환 결과는 기록기가 자기 적용 중 `OnUndoApplied`의 대상 순서 결과로 받는다. 그래서 관찰자 목록이 Registry에 걸려 있지 않으면 Undo·Redo는 `NotReady`다.
- dirty: ST4b의 임시 `SetRewriteHandler`는 ST4e1에서 지웠다. 기록부는 `SetPackageTracker(PackageDirtyTracker*)`로 패키지 dirty를 읽고 둔다(19장 19.3절 — 추적기 콜백 안에서 기록부 연산은 `Busy`).
- 상태 통지의 title은 발행마다 복사한다(구독자가 기록부를 바꿔도 뒤 구독자가 받는 값이 살아 있게).
- 취소된 id는 최근 `MaxRememberedCanceledIds`(64)개만 기억하고 Reset에도 남긴다(바깥 범위의 늦은 End가 오류가 되지 않게).
- 예산 기본값: `DefaultMaxTransactions`(100)·`DefaultMaxTransactionBoxes`(65536).
- 정책 `editor-backend-headless`(4.3절): `EditorBackend.Build.cs`의 의존 목록에 `Ui*`·`ToolElements`·`PlatformWindow`·그래픽 backend 모듈이 들어가면 거부한다(`PolicyChecks.EditorBackendHeadless`, self 시험 `Policy.EditorBackendHeadlessControls`).
- 리뷰에서 남긴 항목(후속):
  - 일시 실패(할당)로 기록하지 못한 필드가 같은 Transaction의 다음 편집에서 중간 값으로 기록될 수 있다. `incomplete` 표지는 철회된 편집의 실패도 남긴다.
  - `FindTarget`이 선형이다. 큰 다중 선택에서는 색인을 둔다.
  - drag 진행 중의 토큰 End는 경고하고 drag 기록을 버린다. 명령 계층은 끌기 중 그 문서의 다른 명령(End 포함)을 `Busy`로 막는다([18장](18-SelectionAndCommands/README.ko.md) 18.6절 2단계). 기록부 직접 호출은 지금 규칙 그대로다.
  - drag Cancel의 되쓰기 실패와 `ApplyUndo` Failure 때 Cancel이 Transaction을 유지하는 경로는 코어로 재현하기 어려워 시험이 없다.

### 15.13 reload remap(RM1 — 개정 7–10)

Sparks 저장 compile 뒤 레벨 편집 World 적용(ScriptRuntime [35장](../ScriptRuntime/35-EI6f.ko.md) 32.102–32.106절 f3-D5·f3-D6·S2)은 R3 재생성으로 옛 객체를 끝내고 같은 정체의 새 handle 객체를 만들며(짝 `pairs`, 짝 없이 끝난 `ended` — 의도한 버림 포함), R2 제자리 교체와 R3 모두 클래스의 새 TypeSchema revision을 등록한다(`revisedTypes`). 기록부는 기록을 비우지 않고 handle을 바꾸고 값 기록을 새 revision에 다시 묶는다([40장](40-PeerRequests.ko.md) 40.4절 RM1).

UE 근거: `UTransBuffer::OnObjectsReinstanced`(`Editor/UnrealEd/Private/EditorTransaction.cpp` 1220행 — 1187행에서 `FCoreUObjectDelegates::OnObjectsReinstanced`를 구독)는 reference collector로 버퍼가 쥔 옛 객체 참조를 새 객체로 바꾸고, 끝난 객체 참조는 null이 되며, 버퍼를 비우지 않는다. UE 기록 값은 직렬화(속성 이름)라 배치가 바뀌어도 읽힌다. Rocks 기록은 필드 스키마에 묶인 상자라 FieldId로 다시 묶고, 배치가 바뀐 값은 버린다(한계 — 변환은 후속 RM2, 9).

1. **형식(`EditorBackend/Transactions/ObjectRemap.h`).**
   - 짝은 코어 `ObjectReplacement{from, to}`(`Object/EditObjects.h` — `ReplaceReferences`와 같은 형)를 쓴다.
   - `ObjectRemapInput{Span<const ObjectReplacement> pairs; Span<const ObjectHandle> ended; Span<const TypeId> revisedTypes;}`. 셸이 Sparks가 모은 변경(2)에서 만든다(EditorBackend는 ScriptRuntime에 의존하지 않는다 — 4장).
   - `ObjectRemapOutcome{usize replaced; usize rebound; usize clearedReferences; usize droppedFields; usize droppedTargets; usize droppedTransactions; bool reset;}`: 값 기록에서 바꾼 handle 자리 수(대상 객체와 참조 기록·상자 안 weak — 구조·선택 단계의 자리는 세지 않는다), 다시 묶은 필드 기록 수(지금 형의 같은 필드에 그대로 묶인 것도 센다), ended라 null로 바꾼 참조 수, 버린 필드 기록 수, ended라 뺀 값 대상 수, 비어 뺀 Transaction 수, 기록부를 비웠는지다(개정 10).
2. **교체 구간 `ObjectReplaceScope`(같은 폴더, RAII — `TransactionHistory::BeginObjectReplace`·`EndObjectReplace`).**
   - 열기: `CheckIdle`이 성공해야 한다(아니면 그 오류 — Busy). 이미 열렸거나 열린 편집(관찰자 Before와 After 사이 — Transaction 없는 편집 포함)이 있으면 Busy(RM1a 리뷰).
   - 열린 동안: `CheckIdle`·`CheckCommandEntry`·`CheckStructuralEntry`, Begin·`BeginToken`·Undo·Redo·Reset·장벽·`DetachSelection`이 Busy다(옛 객체가 끝났는데 아직 잇지 않은 기록을 적용하지 않게). `RequestReset`은 예약만 한다. 기록부는 통지를 내지 않는다(그래서 선택 `Prune`도 돌지 않는다 — Prune은 기록부 통지와 선택 단계 적용에서만 돈다, 18.4절).
   - 문서 갱신 미루기: 구간 안의 남의 `ApplyUndo`(Sparks R3 `ReplaceReferences` → `EditDocument::OnUndoApplied` → `Bump` → `DocumentListener`)는 UI가 끝난 handle을 보는 통로다. 구간이 열린 동안 `EditDocument`는 Bump를 미루고 표시만 하며, 기록부는 구간 안에서 남의 적용을 보았는지 센다.
   - 닫기: 예약된 Reset(Remap의 reset 포함)이 있으면 비운다 — Reset이 자기 `HistoryChanged`를 낸다. 비우지 않았고 Remap이 무엇이든 바꿨거나(outcome의 수 하나라도 0이 아니거나 구조 단계 Remap이 참을 냈다 — 기록부가 쥐지 않은 객체만 바뀐 reload는 통지하지 않는다, 개정 10) 구간 안에서 남의 적용을 보았으면 `HistoryChanged`를 한 번 낸다(contentChanged 거짓 — 내용은 reload가 바꿨고 기록이 아니다). 둘을 겹쳐 내지 않는다. `EditDocument`는 그 통지에서 미룬 Bump를 한 번 한다.
   - 쓰는 순서(셸 Tick, Busy가 아닐 때마다 — Sparks 32.106절 S2를 이것으로 고친다): `CheckIdle` → 구간 열기 → `ScriptSession::ApplyPendingReload()` → `Runtime()->NotifyFrameEnd()`(R2 교체 대기 재시도가 객체 revision을 바꿀 수 있다) → Sparks가 지난 Remap 뒤의 변경(reload의 pairs·ended·revisedTypes와 재시도가 바꾼 revision)을 모아 넘김 → `RemapObjects` → `SelectionSet::Remap` → 구간 닫기 → host `Collect()` → 알림. 회수는 lease 수로 막히므로 `NotifyFrameEnd`가 Remap 앞에 와도 기록이 쥔 옛 레코드는 Remap이 놓은 뒤의 `Collect`에서야 회수된다. 변경이 없으면 `RemapObjects`·`SelectionSet::Remap`을 건너뛴다.
3. **`TransactionHistory::RemapObjects(const ObjectRemapInput&)` → `Result<ObjectRemapOutcome>`.**
   - 검사(실패하면 아무것도 바꾸지 않는다): 교체 구간 밖, pairs의 from·to가 null, from 중복, to 중복, to가 from 집합에 있음, from이 ended에도 있음, to가 ended에도 있음(개정 10 — 모순된 입력이면 옛 객체가 끝난 객체로 바뀐다), ended에 null은 InvalidArgument다(같은 객체가 한 단계의 두 대상이 되면 적용이 InvalidArgument가 된다). 빈 입력은 무동작 성공이다. 같은 구간에서 비우기가 이미 예약됐으면(앞 Remap의 reset 포함) 걷지 않고 reset 참으로 돌려준다(개정 10).
   - 조회 표 `ObjectRemapTable`: 정렬한 pairs·ended(`Fresh(old)` — 없으면 null, `IsEnded(handle)`).
   - 값 기록(값 단계의 대상마다, undo·redo 쪽 같은 규칙 — 교환 상태는 그대로다):
     - 대상 객체가 ended면 그 대상을 뺀다(droppedTargets — 되돌릴 객체가 없다).
     - 대상 객체가 pairs면 새 handle로 바꾼다.
     - 담은 handle: 참조 기록(`UndoReferenceValue::ReplaceTargets`)과 값 상자 안 weak(코어 `ReplaceUndoValueHandles`, CN-D32)를 pairs면 to로, ended면 null로 바꾼다(clearedReferences — UE collector가 끝난 객체를 지우는 것과 같다).
     - 살아 있는지: `InspectLifecycle`이 Alive면 살아 있고, StaleHandle(회수된 handle)이거나 상태가 Alive가 아니면(Unreachable 등) 지금 없다. 그 밖의 오류(WrongThread 등 계약 위반)는 실패다(아래 비우기 — 개정 10).
     - 다시 묶기: 대상이 살아 있고(지금 없는 쪽 — 구조 단계 hold — 대상은 묶을 형이 없으므로 표시만 한다. 개정 14: 구조 단계가 되살린 뒤 적용이 값 단계를 쓰기 직전에 같은 규칙으로 묶는다. 맞지 않는 필드 기록은 버리고 `TransactionOutcome::droppedFields`와 Info 로그로 알리며, 남은 필드는 쓴다. 전에는 묶지 않은 상자를 그대로 적용해, 지운 Actor의 클래스를 reload하고 삭제를 되돌리면 그 앞의 편집 undo가 모두 TypeMismatch로 실패했다) 대상이 바뀌었거나 그 형이 revisedTypes에 들면 필드마다 코어 `RebindUndoValue`·`RebindUndoReferences`(CN-D32)로 지금 형의 같은 FieldId 필드에 묶는다. 필드가 없거나(NotFound) 값 형 레코드가 다르면(TypeMismatch — 배치가 바뀐 Sparks struct·enum 포함) 그 필드 기록을 버린다(droppedFields).
     - 줄이기: 필드가 다 빠진 대상을 뺀다. 대상이 다 빠진 값 단계는 남긴다(적용이 대상 0을 건너뛴다 — 개정 10). 확정 기록이 하나도 남지 않은 Transaction은 목록에서 빼고(장벽은 15.7절 버리기처럼 보정한다) 센다(droppedTransactions).
     - 버리거나 지운 것이 있으면 Info `The object replacement dropped {Fields} recorded field value(s) and {Targets} recorded object(s) and cleared {References} reference(s) to ended objects; {Transactions} undo step(s) became empty and were removed`.
   - 구조 단계: `StructuralStep::RemapObjects(table)`(4). 이을 수 없게 된 항목은 단계가 뺀다(개정 15). 뺀 수는 `droppedEntries`이고 Warning 한 번을 남긴다. 남은 항목이 없는 단계는 `HasEffect`가 거짓이 되어 위의 줄이기가 Transaction을 뺀다. 항목만 뺄 수 없는 단계는 Destroyed를 내고(Level이 끝남, `AssetSubobjectStep`), 그때는 기록부 전체를 비운다(구간 끝 Reset, Info, reset 참).
   - 본 걷기 앞에 `CollectDropped(table, out)`로 뺄 항목의 노드를 모아 표의 ended에 더한다(개정 15). 더 늘지 않을 때까지 되풀이한다. 뺀 객체는 다시 만들어지지 않는데, 더한 Component의 삭제를 빼면 앞의 추가 기록과 참조 끊기에 그 handle이 남기 때문이다.
   - 고정: 단계 Remap이 덮개 목록을 다시 만들고 있음 고정을 놓은 뒤 끝에 `RefreshAllPins`로 새 handle에 다시 잡는다(옛 객체 고정이 풀려 회수된다 — f3-D9 "살아 있는 instance 0"을 막지 않는다).
   - 그 밖의 실패(할당·lease·handle 교체·구조 단계의 다른 오류)는 일부 교체가 남을 수 있으므로 기록부 전체를 비운다(Warning, reset 참). 결과는 Success다 — 빈 기록부는 일관된다.
4. **구조 단계 계약 `virtual Result<bool> StructuralStep::RemapObjects(const ObjectRemapTable&) = 0`.** 참은 쥔 handle을 하나라도 바꿨거나 뺐다는 뜻이다(개정 10 — 닫을 때 통지 판단, 2). 17장 17.6절 인터페이스에 더한다(17장은 500줄 한도라 여기 적는다). 순수 가상이다 — `TouchesObjects()`로 가르지 않는다(`SelectionStep`은 거짓인데 handle을 쥔다). 단계는 쥔 handle을 모두 바꾼다. 구현:
   - `SubtreeRecord`: 항목의 root·owner, 부착 기록의 child·parent, orders(부모·자식), `orderedChildren`, imports·strongImports를 바꾼다. 있음 쪽 nodes(Prepare가 다시 구한다)는 바꾸고 ended는 목록에서 뺀다. 루트나 owner가 ended인 항목은 뺀다(개정 15). Actor 루트의 Level이면 Destroyed다. ended인 import는 타입을 쥔 채 null이 되어 그 참조만 비운 채 되살아난다(`SnapshotImports`). 없음 쪽 항목의 owner(되살릴 Outer)가 pairs여도 뺀다(개정 10, 15 — 붙잡은 슬롯은 (Outer, 이름)으로 맞춰 되살리므로 새 Outer 아래에서는 같은 handle로 되살릴 수 없다. 있음 쪽 항목은 적용이 지울 때 새 Outer로 슬롯을 붙잡으므로 바꾼다). hold(없음 쪽 슬롯)는 바꾸지 않는다 — 없음 쪽 루트는 살아 있지 않아 pairs에 없다. 덮개 목록(`objects_`·`covered_`)을 새 handle로 다시 만들고 `presentPin`·`pins`를 놓는다(`RefreshAllPins`가 다시 잡는다 — 유효한 고정은 다시 잡지 않으므로 놓아야 옛 객체가 풀린다). 스냅샷 byte 안 내부 참조는 graph 안 번호라 바꿀 것이 없다. 스냅샷 안 Sparks 형 노드는 되살릴 때 지금 revision으로 FieldId로 읽힌다(레벨 로드와 같다 — 기반이 바뀐 R3 형이면 그때 로드 실패로 알린다, 한계).
   - `AttachRecord`: 항목의 child·parent. 하나라도 ended면 그 항목을 뺀다(개정 15). 지금 없는 child의 전 부모만 ended면 부모 없이 없애기 직전의 World 자리로 되살아나게 바꾼다. `RootRecord`: actor·before·after. 하나라도 ended면 기록을 비운다.
   - `SelectionStep`: 앞·뒤 목록의 handle을 바꾸고 ended는 목록에서 뺀다(선택은 내용이 아니다 — Destroyed를 내지 않는다).
   - `GraphPatchStep`·시험 단계: 명시적 무동작 성공(World 객체 handle을 쥐지 않는다).
5. **저장 중 재진입은 없다(f3-D5 nit 4 답).** 막는 작업의 모달 프레임(진행 보고 UI pump)은 진행 창 여닫기만 하고 셸 Tick 일(창 Tick·원천 감시·자동 저장)을 부르지 않는다(`EditorFrameworkModule` `SetModalFrameUpdate` — [28장](28-ProgressAndElementTree.ko.md) 28.5절 6). `EditorLevelSession::Save`는 동기이고 `WorldDocument::SaveLevel`은 `CheckIdle`을 요구한다. 그래서 저장 중 reload 적용이 끼어들 길이 없고 별도 hold를 두지 않는다(개정 7의 `HoldBusy`는 뺐다).
6. **World 끝 전 놓기(f3-D9).** 레벨 세션은 이미 문서(기록부·선택)를 먼저 부순 뒤 World를 Shutdown한다(`Teardown`: 문서 해제 → `ReleaseWorld` → `worldEnded` hook). 그래서 hook 시점에 기록부 고정·선택이 없다. 바꾸지 않고 시험으로 지킨다.
7. **handle을 쥐는 자리(빠짐없음 확인).** 기록부가 쥐는 자리는 값 단계(대상 객체·참조 기록·값 상자 안 weak)와 구조 단계(4)·선택 단계뿐이다. `TransactionPackage`는 AssetId다. `CutReceipt`·`removedRedo_`·`removedOld_`·`reservedSteps_`·`revived_`/`removed_`는 열린 Transaction이나 적용 동안만 있으므로 `CheckIdle` 뒤 연 구간에서는 비어 있다. 기록부는 WorldDocument마다 있다.
8. **시험(EditorTests).**
   - handle 교체: 값 기록(값·참조 필드·상자 안 weak)·생성·삭제·부착·루트·선택 단계가 있는 기록부에서 옛→새 pairs → undo·redo가 새 객체에 적용되고 고정이 새 handle을 쥐며 옛 객체는 회수된다(있음 고정 포함).
   - 다시 묶기: `TypeRegistry::RegisterRevision`으로 시험 클래스 v2(필드 하나 지움·하나 형 바꿈·하나 그대로)를 등록하고 v2 새 객체로 pairs → 그대로인 필드만 undo로 되돌고 droppedFields 2, 필드가 다 빠진 Transaction은 빠진다(droppedTransactions, 장벽 보정). 같은 TypeId struct를 새 revision으로 바꾼 필드도 버린다.
   - ended: 값 대상이 ended면 그 대상만 빠지고, ended를 가리키는 참조·weak는 null이 되며(clearedReferences) 기록부는 남는다. 있음 쪽 nodes의 ended는 빠진다. 루트·부착이 ended면 그 항목만 빠진다(droppedEntries). 선택 단계만 가리키면 목록에서 뺀다.
   - 교체 구간: 열린 동안 Begin·Undo·Redo·`CheckIdle` Busy, 구간 안 남의 ApplyUndo는 문서 Bump를 닫을 때 한 번으로 미룸, 닫힐 때 `HistoryChanged` 한 번(Reset과 겹쳐 두 번 내지 않음), 구간 밖 `RemapObjects` InvalidArgument, 열린 Transaction이 있으면 열기 Busy.
   - 입력 오류: null·from 중복·to 중복·to가 from에 있음·ended에도 든 from — 아무것도 바뀌지 않는다.
   - World 끝 hook 시점에 세션 문서가 없다.
   - 실제 Sparks R2·R3 왕복은 Sparks EI6f3c(셸 끝까지 시험)가 본다.
9. **한계와 후속.** 배치가 바뀐 값(같은 TypeId의 새 revision struct·enum 필드, 형이 바뀐 필드)은 버린다. UE처럼 FieldId 태그로 옛 값을 새 배치로 옮기는 변환은 후속 RM2다(코어 값 상자 태그 직렬화가 필요하다).
10. **나눔.** RM1a: 코어 CN-D32(다시 묶기·상자 handle 교체), 형식·교체 구간·문서 Bump 미루기. RM1b: `RemapObjects`·구조 단계 Remap·`SelectionSet::Remap`·시험. 끝나면 Sparks에 알린다(EI6f3b가 쓴다).

### 15.14 객체를 떠 두고 되쓰기(개정 11 — 머티리얼 편집기의 Apply)

에셋 편집기가 "적용하지 않은 변경 버리기"를 한다([MaterialEditor 12장](../MaterialEditor/12-ApplyAndLiveUpdate.ko.md) 12.4절). UE는 편집용 사본 객체를 고치고 버리면 되지만, 우리는 문서 객체를 바로 고치므로 그 객체를 떠 둔 내용으로 되쓴다. 기록부는 모든 에셋이 함께 쓰므로 그 지점까지 undo하는 방법은 쓰지 않는다(다른 창의 편집까지 되돌린다).

1. **`CaptureObject(object, ObjectCapture&)`.** `RecordObject`와 같은 필드(저장되는 최상위 필드)를 같은 상자로 뜨고, 패키지의 dirty와 저장 수를 함께 적는다. 참조하던 객체는 모두 고정한다. 기록부의 단계가 덮는 객체도 고정한다(사본이 그 단계보다 오래 살 수 있다). 기록부는 바꾸지 않는다. 열린 Transaction 안에서도 뜰 수 있고, 적용 중이거나 열린 편집이 있으면 Busy다.
2. **`RestoreObject(ObjectCapture&, title)`.** 뜬 내용을 "다시 할 쪽"으로 담은 값 단계 하나를 새 Transaction에 넣고 다시 하기 방향으로 적용한 뒤 닫는다. 적용이 상자와 패키지 기록을 되쓰기 전 상태로 맞바꾸므로, 닫힌 것은 보통의 실행 취소 단계다. 그 앞의 단계도 이어서 undo할 수 있다.
3. **dirty는 19.3절 fence 그대로다.** 뜬 때 깨끗했고 그 뒤 저장하지 않았으면 깨끗해진다. 아니면 dirty다. undo하면 되쓰기 전의 dirty로 돌아온다.
4. **실패.** 되쓰지 못하면 객체·기록부(redo 목록 포함)·dirty·사본이 모두 그대로다. 사본은 성공했을 때만 빈다.
5. **reload.** 사본은 `RemapObjects`의 대상이 아니다. 뜬 객체가 바뀌었으면 되쓰기가 오류로 끝난다. 지금 쓰는 쪽(머티리얼·머티리얼 함수)은 Sparks 형이 아니라 바뀌지 않는다.
6. **`CopyCapture(ObjectCapture&, to)`(개정 12).** 뜬 내용을 다른 임시 객체에도 쓴다. 다른 편집기가 붙잡은 에셋의 적용한 판을 읽을 때 쓴다([MaterialEditor 15장](../MaterialEditor/15-InstancesAndFunctions.ko.md) MED118). 상자는 복사할 수 없으므로 `AssignDetachedValues`로 값을 to에 옮긴 뒤 to에서 다시 뜬다. 기록과 통지는 없다. 다시 뜨지 못하면 옮긴 값을 되돌린다.
7. **시험(EditorTests `ObjectCapture_`).** 여러 번 고친 뒤 되쓰기와 undo·redo 왕복, 뜬 때의 dirty와 그 뒤 저장, 거부(빈 사본·열린 Transaction·기록할 수 없는 필드·끝난 객체 — redo 목록이 남음), 할당 실패마다 그대로인지.

### 15.15 떠 둔 값으로 뒤늦게 기록하기(개정 13 — 에디터 버튼)

에디터 버튼의 함수는 무엇을 바꿀지 미리 말하지 않는다. 그래서 바뀔지 모르는 객체를 먼저 떠 두고, 함수가 끝난 뒤 달라진 필드만 기록한다. 부르는 명령은 `EditCommands::PressButton`이고 규칙의 까닭은 [ScriptRuntime 55장](../ScriptRuntime/55-EI13.ko.md) 55.4절에 있다.

1. **`CaptureForRecord(object, ObjectCapture&)`.** 15.14절 1과 같은 내용을 뜬다. 열린 편집·적용·추적기 콜백 안에서도 뜬다. 추적기가 있는데 패키지가 없는 객체면 사본을 비우고 성공한다.
2. **`ObjectCapture::DropField(field)`.** 바뀌지 않은 필드를 버린다. 남은 필드가 없으면 사본이 빈다.
3. **`RecordCaptured(id, captures)`.** 빈 것을 뺀 사본들을 "되돌릴 쪽" 값 단계 하나로 묶어 열린 Transaction의 맨 앞에 넣는다. 참조는 15.4절 규칙으로 다시 고정하고, 패키지는 뜬 때의 저장 상태로 적은 뒤 dirty로 둔다. 이미 적힌 패키지는 그대로 둔다. 관찰자는 부르지 않는다. 부르기 전에 `ShareFirstPackages`로 같은 패키지의 사본들이 그 패키지의 맨 앞 상태(열린 Transaction이 적은 것, 없으면 맨 앞 사본의 것)를 갖게 한다. 열린 Transaction의 번호가 id와 다르면 `InvalidArgument`, 확보한 구조 단계 자리가 남았으면 Busy다. 실패하면 기록부와 사본이 그대로다.
4. **`RevertCaptured(captures, title, othersChanged)`.** 사본들을 기록 없이 객체에 되쓴다. 목록에 없는 Transaction 하나를 되돌리는 방향으로 적용하므로 통지와 dirty는 실행 취소와 같다. `othersChanged`가 참이면(뜨지 못한 변경이 남음) 패키지를 모두 dirty로 둔다. 적용을 시작하지 못하면 객체와 사본이 그대로다.
5. **`HoldOpen(id)`·`HoldRefused()`·`ReleaseHold()`.** 남의 코드를 Transaction 안에서 부르는 동안 그것을 붙잡는다. 깊이 1의 `End`와 모든 `Cancel`이 Busy이고, 거절했는지를 기억한다. 겹쳐 연 범위의 `End`는 된다.
6. **`CollectOpenFields(out)`.** 열린 Transaction의 확정된 값 기록이 담은 (객체, 필드) 목록이다.
7. **시험(EditorTests `PressButton_`·`RecordCaptured_`·`RevertCaptured_`·`HoldOpen_`·`PressSparksButton_`).** 직접 쓴 값과 함수 안의 편집이 섞인 기록의 undo·redo 왕복, 참조 대상의 고정, 만들거나 없앤 객체, 패키지의 앞 상태, 실패의 되돌리기, 거부, 할당 실패마다 값과 기록이 어긋나지 않는지, 실제 편집 World의 Sparks 버튼.

### 15.16 고른 거래를 거꾸로 쓰기(개정 15 — 에디터 에이전트의 Undo)

에이전트가 한 차례에 한 일만 되돌리고 그 뒤에 사용자가 한 일은 남긴다. UE의 undo는 끝에서부터만 되돌리므로 대응하는 기능이 없다.

```text
앞:  [나 A] [차례 1] [차례 2] [나 B]
뒤:  [나 A] [차례 1] [차례 2] [나 B] [Undo Assistant Changes]
```

1. **단계를 함께 쥔다.** `Transaction`의 단계는 `TransactionStepLink{SharedPtr<TransactionStep> step; bool reversed;}`이다. 새 거래는 원래 거래의 단계를 `reversed`로 쥐고, 적용할 때 방향을 뒤집는다. 새 거래를 적용하는 것은 원래 단계를 되돌리는 것과 같다. 교환 상태(값의 `redoSide`, 구조 단계의 항목별 표시)는 단계가 하나만 가지므로 둘이 어긋나지 않는다. 기록은 순서대로만 오가므로 원래 거래는 새 거래를 먼저 되돌린 뒤에만 다시 적용된다. 일부만 실패해도 15.5절의 건너뛰기 규칙이 그대로 맞는다.
2. **일부 필드만 되돌리기.** 값 단계에서 되돌릴 필드와 남길 필드가 섞이면 원래 거래의 단계를 둘로 나누고 한쪽만 함께 쥔다. (객체, 필드)는 한 단계에 한 번만 있으므로 나누어도 뜻이 같다. 구조 단계는 나누지 않는다.
3. **순서.** 새 거래의 단계는 고른 거래의 가장 늦은 단계부터 적는다.
4. **충돌은 값이 아니라 기록으로 본다.** 단계가 쓰는 자리는 `StepClaim{object, field, kind}`다.
   - 값 단계: (객체, 필드)를 쓰고(Write), 참조 기록이 담은 객체에 기댄다(Use). 뒤에 남는 단계는 지금 필드가 가리키는 객체에도 기댄다.
   - 구조 단계: `StructuralStep::VisitClaims`로 말한다. 만들기와 지우기는 노드의 있음(Exists)을 쓰고 owner 안에 있다(Inside). 부착은 child의 `relativeTransform`과 부착 자리를 쓰고 앞뒤 부모에 기댄다. 루트 지정은 Actor의 루트 자리를 쓰고 두 루트에 기댄다. 재정의하지 않은 내용 단계는 패키지 기준 객체와 만든 객체(`CreatedObjects`)의 있음을 쓴다고 본다. 에셋 안 객체처럼 목록과 함께 되돌아가야 하는 만들기와 지우기는 목록 필드의 쓰기(Write)도 말한다(UI 세션의 63장 AssetSubobjects 63.4절).
   - 기대는 것(Use, Inside)은 있음하고만 겹친다. 두 자리가 겹치는 때: 같은 객체이고, 어느 한쪽이 있음이거나, 둘 다 쓰면서 필드가 같을 때다.
   - 늦은 단계부터 걸으며, 되돌리지 않고 남는 단계의 자리를 모은다. 고른 단계가 그것과 겹치면 남기고 그 자리도 더한다.
   - 내용이 아닌 단계(선택, 숨김, 현재 폴더)는 세지 않고 되돌리지도 않는다.
5. **이미 되돌린 것.** 앞서 만든 되돌리기 거래와 그것이 뒤집은 단계는 서로 지워진 것으로 보고 둘 다 건너뛴다. 그래서 차례 2를 되돌린 뒤 차례 1도 되돌릴 수 있다. 같은 단계를 두 번 고르면 두 번째는 "이미 되돌림"이다. 한 단계를 여러 거래가 함께 쥐면(앞으로, 거꾸로, 다시 앞으로 …) 고른 거래 가운데 단계가 지금 놓인 방향의 것이 반대 방향의 것보다 많을 때만 되돌린다. 그래서 되돌리기 거래를 골라 다시 적용할 수도 있고, 다시 적용된 차례를 또 되돌릴 수도 있다.
6. **만든 객체를 남기면 그 안의 편집도 남긴다.** 만들기를 남겨야 하면 그 노드들의 고른 편집과 거기에 더한 Component도 모두 남기고 다시 견준다. 그 만들기가 담는 목록이라고 말한 자리(`StepClaim::holdsObjects`, 에셋 안 객체)의 고른 편집도 남긴다. 그러지 않으면 객체가 어느 목록에도 없이 남는다(63.4절). 거기에 붙인 다른 Actor는 되돌린다. 기본값으로 돌아간 반쪽 Actor를 남기지 않기 위해서다.
7. **`PlanReversal(ids, filter, plan)`**은 아무것도 쓰지 않는다. (객체, 필드)마다 되돌릴지와 남기는 까닭(`EditedLater`, `AlreadyReversed`, `Excluded`, `CreatedObjectKept`)을 준다. 구조 단계는 필드가 0인 항목이다. 고른 거래가 기록에 없거나(밀려남, Reset), 되돌린 쪽에 있거나, undo 장벽 앞이면 거래마다 그 까닭을 준다.
8. **`Reverse(ids, filter, title)`**은 같은 계획을 세우고 새 거래 하나로 적용한다. 되돌릴 것이 없으면 거래를 만들지 않는다. 하나라도 쓰지 못하면 취소한다. 결과의 `canceled`가 참이면 아무것도 되돌리지 않은 것이다. 통지는 Started, Finalized(되살린·없앤 객체와 contentChanged를 싣는다), HistoryChanged다. 들어온 패키지는 dirty가 되고 undo하면 앞 상태로 돌아간다.
   - 명령으로는 `EditCommands::Reverse(header, ids, filter, title, outcome)`다. `Undo`와 같은 검사(문서, 읽기 전용, revision, Remote 허락)를 받는다. 결과의 `transactionId`가 새 거래다.
   - `AppendReversals(ids, out)`는 고른 거래의 단계를 거꾸로 쥔 채 지금 적용되어 있는 거래의 번호를 준다. 그것을 다시 `Reverse`하면 되돌리기를 취소한다. 기록의 맨 끝이 아니어도 된다.
9. **예산과 보관.** 함께 쥔 단계는 원래 거래가 기록에 있는 동안 그쪽에서만 센다. 원래 거래가 밀려나도 단계는 산다. 에셋 bulk 보관은 가장 오래된 거래 번호로 정하므로, 되돌리기 거래는 원래 거래 가운데 가장 오래된 번호를 자기 것으로 알린다.
10. **reload remap.** 함께 쥔 단계는 한 번만 바꾼다.
11. **거래 수 상한**은 1000이다. 에이전트의 거래가 사용자의 기록을 밀어내지 않게 한다. 상자와 byte 예산은 그대로다.
12. **한계.** 되돌린 패키지는 디스크와 같아져도 dirty로 남는다. 지운 Actor를 되살릴 때 그 사이 같은 Level의 Actor 수가 바뀌었으면 목록의 자리가 조금 다를 수 있다.
13. **시험(EditorTests `TransactionReversal_`).** 값·만들기·지우기·붙이기를 섞은 거래와 사용자의 편집을 번갈아 하고 필드마다 견준다. undo·redo로 끝까지 오간다. 부분 필드, 이미 되돌린 것, 만든 객체를 남기는 때, 거부의 까닭, 원래 거래가 밀려난 뒤의 왕복, remap, 할당 실패마다 그대로인지 본다.
