#pragma once

#include <Base/Compiler.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Delegate.h>
#include <Core/Memory/UniquePtr.h>
#include <EditorBackend/Documents/PackageDirtyTracker.h>
#include <EditorBackend/Transactions/CopiedObject.h>
#include <EditorBackend/Transactions/ObjectCapture.h>
#include <EditorBackend/Transactions/ObjectRemap.h>
#include <EditorBackend/Transactions/StructuralStep.h>
#include <EditorBackend/Transactions/Transaction.h>
#include <EditorBackend/Transactions/TransactionClosingListener.h>
#include <EditorBackend/Transactions/TransactionClosingOrder.h>
#include <EditorBackend/Transactions/TransactionListener.h>
#include <EditorBackend/Transactions/TransactionRecorder.h>
#include <EditorBackend/Transactions/TransactionToken.h>
#include <EditorBackend/Transactions/UnrecordedEditScope.h>
#include <EditorBackend/Transactions/ReversalPlan.h>
#include <EditorBackend/Transactions/TransactionOutcome.h>
#include <Object/EditObjects.h>
#include <Object/ObjectAccessContext.h>

#if !ROCKS_WITH_EDITOR_DATA
#error "EditorBackend needs ROCKS_WITH_EDITOR_DATA: build it only into editor targets"
#endif

namespace rocks::editor {

// 예산의 기본값이다(15.5절 — 바이트 크기 API가 없어 Transaction 수·상자 수로 센다, SP-RF8).
inline constexpr usize DefaultMaxTransactions = 1000;
inline constexpr usize DefaultMaxTransactionBoxes = 65536;
// 구조 기록 스냅샷 byte 예산의 기본값이다(17.8절 — 상자 수와 따로 센다). UE의 undo 버퍼와 같은
// 256 MiB다. 넘는 Transaction 하나는 undo할 수 있지만 다음 편집이 버린다.
inline constexpr usize DefaultMaxTransactionSnapshotBytes = usize(256) * 1024 * 1024;
// 저장 뒤 실행 취소가 되찾도록 패키지가 쥔 bulk의 상한이다(Docs/Design/AssetSystem 23.4절 3). 큰
// 메시 하나가 스냅샷 예산을 넘겨 방금 한 편집까지 밀어내지 않게 따로 둔다.
inline constexpr uint64 DefaultMaxRetainedBulkBytes = uint64(1024) * 1024 * 1024;
// 동시에 열린 편집(관찰자 OnBeforeEdit와 OnAfterEdit 사이) 수의 상한이다. 편집 중첩은 hook·관찰자
// 안의 재귀라 얕다 — 넘으면 Fatal(관찰자 재귀 폭주, 17.11절 ST4c3b).
inline constexpr usize MaxNestedEdits = 64;

// 취소된 id를 기억하는 수다(바깥 범위의 늦은 End를 받아 주는 창 — 넘으면 오래된 것부터 잊는다).
inline constexpr usize MaxRememberedCanceledIds = 64;

// 기록부 예산이다(에디터 설정으로 바꿀 수 있다). 새 Transaction을 열 때 넘었으면 가장 오래된
// Transaction부터 버린다(열린 Transaction은 끊지 않는다).
struct TransactionLimits {
    usize maxTransactions = DefaultMaxTransactions;
    usize maxBoxes = DefaultMaxTransactionBoxes;
    usize maxSnapshotBytes = DefaultMaxTransactionSnapshotBytes;
    uint64 maxRetainedBulkBytes = DefaultMaxRetainedBulkBytes;
};

// 강한 참조 끊기의 영수증이다(TransactionHistory::CutStrongReferences가 채우고 RevertCut이
// 되돌린다 — Docs/Design/RocksStrata/17-StructuralChanges.ko.md 17.11절 c2 리뷰). 끊은 (owner,
// 필드)와 끊기 전 기록을 가리킨다: 열린 Transaction에 새로 넣은 기록은 그 기록을, 첫 기록 규칙으로
// Transaction이 받지 않은 기록은 영수증이 쥔다. 같은 열린 Transaction에서만 쓰고 그 Transaction보다
// 먼저 부순다. 소유 스레드 전용이다.
//
// 사용 예(삭제 진입점):
//   CutReceipt receipt(history.GetAllocator());
//   auto cut = history.CutStrongReferences(doomed, &SkipLedger, &AcrossRoots, &context, &receipt);
//   ...
//   if (!snapshotted) { (void)history.RevertCut(receipt); }   // 끊기만 남지 않게
class ROCKS_EDITORBACKEND_API CutReceipt {
public:
    explicit CutReceipt(Allocator& allocator) noexcept;

    CutReceipt(const CutReceipt&) = delete;
    CutReceipt& operator=(const CutReceipt&) = delete;

    // 끊어 기록한 (owner, 필드) 수다(되돌리면 0).
    usize Count() const noexcept {
        return entries_.Size();
    }

private:
    friend class TransactionHistory;

    // 영수증 기록이 없음(Transaction 기록을 가리킨다)이다.
    static constexpr usize NoSpare = IndexNone;

    struct Entry {
        ObjectHandle owner{};
        Guid field{};
        // spares_ 색인 또는 NoSpare(열린 값 단계의 기록).
        usize spare = NoSpare;
        // 끊은 뒤 owner의 변경 마커다(ObjectRegistry::MutationStamp — 원소 struct 배열의 값 멤버
        // 변경은 handle 비교로 드러나지 않는다). 읽지 못했으면 0이다.
        uint64 stamp = 0;
    };

    Array<Entry> entries_;
    Array<UniquePtr<UndoReferenceValue>> spares_;
    // entries_와 같은 순서의 끊은 뒤 내용이다(찍지 못했으면 null — 되돌리기 전 hook 변경 감지).
    Array<UniquePtr<UndoReferenceValue>> cutStates_;
    // 기록이 든 값 단계와 열린 Transaction id다.
    TransactionStep* step_ = nullptr;
    uint64 transaction_ = 0;
};

// undo·redo를 지금 할 수 있는지와 아니면 그 이유다(메뉴 항목의 비활성 툴팁 — 15.7절).
struct TransactionAvailability {
    bool allowed = false;
    // 거부 오류(열린 Transaction·진행 중 drag·적용 중 Busy, 장벽 Unsupported, 없음 NotFound)다.
    ErrorCode error = ErrorCode::None;
    StringView reason{};
};

// Registry 하나의 undo/redo 기록부다(UE UTransBuffer —
// Docs/Design/RocksStrata/15-Transactions.ko.md). 편집
// 진입점(EditObjects·EditField·InteractiveEdit)을 부르지 않고 관찰만 한다: 편집 관찰자 목록에
// 기록기(TransactionRecorder)를 걸어 열린 Transaction에 (객체, 최상위 필드) 상자를 기록하고, undo·
// redo는 ApplyUndo로 상자와 객체 값을 맞바꾼다. 소유 스레드(게임 스레드)에서만 쓴다.
//
// 수명: Registry보다 먼저 부순다(상자가 ObjectAllocator와 type lease를 쥔다). 소멸자가 기록기를
// 관찰자 목록에서 뗀다(목록은 이 객체보다 오래 산다 — RegistryEditing이 순서를 지킨다).
//
// 사용 예:
//   TransactionHistory history(allocator, registry, access, observers);
//   if (auto started = history.Start(); !started) { ... }
//   {
//       TransactionScope scope(history, "Set Level");
//       (void)EditField(registry, access, selected, levelPath, value, EditChangeKind::Committed,
//                       EditOrigin::User);
//   }                                     // 닫히면 undo 하나
//   auto undone = history.Undo();
class ROCKS_EDITORBACKEND_API TransactionHistory {
public:
    TransactionHistory(Allocator& allocator, ObjectRegistry& registry,
                       const ObjectAccessContext& access, EditObservers& observers,
                       TransactionLimits limits = {}) noexcept;
    ~TransactionHistory() noexcept;

    TransactionHistory(const TransactionHistory&) = delete;
    TransactionHistory& operator=(const TransactionHistory&) = delete;

    // 기록기를 관찰자 목록에 건다(할당 실패 OutOfMemory, 이미 걸었으면 InvalidArgument). 목록은
    // 이 Registry에 걸려 있어야 undo·redo가 객체별 결과를 받는다(아니면 Undo가 NotReady).
    Result<void> Start() noexcept;

    // Transaction을 연다(15.3절 1). 깊이 0 → 1이면 새 Transaction(redo 목록과 예산 초과분을 떼어
    // 둔다, Started), 아니면 바깥 Transaction의 id다. 오류: 적용 중 Busy, 할당 실패 OutOfMemory.
    Result<uint64> Begin(StringView title, StringView context = {}) noexcept;

    // id의 Transaction을 닫는다(15.3절 2). 깊이 1 → 0이면 먼저 닫기 직전 구독자를 부르고
    // (TransactionClosingListener — 40장 40.16절 1, 그 안의 기록은 이 Transaction에 든다) 닫는다:
    // 확정된 기록이 없으면 버리고 떼어 둔 것을 되살린다(Canceled), 있으면 Finalized·HistoryChanged.
    // 이미 취소된 id는 아무것도 하지 않는다. 오류: 적용 중·StepRecorded 통지 중·닫기 직전 통지 안
    // (같은 Transaction 깊이 1)·Spawn 준비 구간 안 Busy, 열린 적 없는 id InvalidArgument. 통지가 연
    // 중첩 Transaction·Interactive 편집·준비 구간·배타 상호작용을 닫지 않고 돌아오면 Fatal이다.
    // 붙잡힌 Transaction(HoldOpen)을 끝내는 것(깊이 1)은 Busy다.
    Result<void> End(uint64 id) noexcept;

    // id의 바깥 Transaction 전체를 취소하고 확정된 기록을 되돌린다(15.3절 3 — UE와 달리 되쓴다).
    // 닫기 직전 구독자는 부르지 않는다. 오류: 닫기 직전 통지 안·Spawn 준비 구간 안 Busy(40장
    // 40.16절 1), 진행 중 InteractiveEdit·편집 관찰자 안(열린 편집)·적용 중 Busy(Transaction 유지),
    // 구조 단계를 지금 적용할 수 없으면(StructuralStep::CheckApply) 그 오류(Transaction 유지),
    // 모르는 id InvalidArgument, 첫 단계를 쓰기 전 Failure는 그 오류(Transaction 유지).
    // 대상별·단계별 실패는 결과로 알린다. 구조 단계가 실패하면 Transaction을 버리지 않고 닫힌
    // Transaction으로 남긴다
    // ("없음" 쪽 hold를 잃어 삭제가 영구가 되지 않게 — 17.11절, Finalized). 그 id는 취소된 id로
    // 기억되어 같은 id의 End·Cancel은 아무것도 하지 않는 성공이다. 붙잡힌 Transaction(HoldOpen)은
    // 깊이와 상관없이 Busy다.
    Result<TransactionOutcome> Cancel(uint64 id) noexcept;

    // 여러 프레임에 걸친 작업(drag)의 Transaction을 연다(15.3절 5). 오류는 Begin과 같다.
    Result<TransactionToken> BeginToken(StringView title, StringView context = {}) noexcept;

    // 가장 최근의 되돌리지 않은 Transaction을 되돌린다 / 가장 최근에 되돌린 것을 다시 한다(15.5절).
    // 단계는 undo면 뒤에서부터, redo면 앞에서부터 적용한다(17.11절 ST4c3b). 오류는 CanUndo·
    // CanRedo의 거부 이유, 관찰자 목록이 Registry에 걸려 있지 않으면 NotReady, 이번 방향의 구조
    // 단계를 지금 적용할 수 없으면(StructuralStep::CheckApply) 그 오류, 첫 단계를 쓰기 전 Failure는
    // 그 오류(모두 위치 그대로). 첫 단계를 쓴 뒤의 오류와 대상별 실패는 결과로 알린다.
    Result<TransactionOutcome> Undo() noexcept;
    Result<TransactionOutcome> Redo() noexcept;

    // 고른 거래들을 거꾸로 쓰면 무엇이 되돌아가고 무엇이 남는지를 plan에 채운다(15.16절). 아무것도
    // 쓰지 않는다. 뒤의 고르지 않은 거래가 같은 자리를 바꿨으면 그 자리는 남는다. 되돌릴 수 없는
    // 거래는 plan.refused에 까닭과 함께 들고 나머지로 계획한다. ids의 순서와 중복은 상관없다.
    //
    // 오류: 열린 Transaction·적용 중·준비 구간·열린 편집 Busy, 할당 실패(plan은 비어 있다).
    //
    // 사용 예(단추에 "Undo 26 of 28"을 보인다):
    //   ReversalPlan plan(allocator);
    //   if (history.PlanReversal(turnTransactions.View(), {}, plan)) {
    //       label = FormatCounts(plan.reversible, plan.items.Size());
    //   }
    Result<void> PlanReversal(Span<const uint64> ids, const ReversalFilter& filter,
                              ReversalPlan& plan) noexcept;
    // 고른 거래들을 거꾸로 쓰는 새 거래 하나를 기록 끝에 더하고 적용한다. 그 뒤의 다른 거래는
    // 그대로이고, 새 거래는 보통의 undo 한 단계다. 원래 거래의 단계를 함께 쥐므로 원래 거래가
    // 예산으로 밀려나도 undo할 수 있다. 되돌릴 것이 없으면 거래를 만들지 않고 성공한다(transaction
    // 0). 하나라도 쓰지 못하면 취소하고 canceled로 알린다.
    //
    // 오류: PlanReversal의 오류, 배타 상호작용 중 Busy, 아무것도 쓰기 전의 적용 오류(World가 Tick
    // 중이면 Busy 등). 실패하면 객체와 기록은 그대로다.
    //
    // 사용 예:
    //   auto undone = history.Reverse(turnTransactions.View(), {}, "Undo Assistant Changes");
    //   if (undone && undone.Value().transaction != 0) { ... Ctrl+Z로 취소할 수 있다 ... }
    Result<ReversalOutcome> Reverse(Span<const uint64> ids, const ReversalFilter& filter,
                                    StringView title, StringView context = {}) noexcept;
    // 고른 거래의 단계를 거꾸로 쥔 채 적용되어 있는 거래의 번호를 out 뒤에 이른 것부터 붙인다.
    // 그것을 Reverse하면 되돌리기를 취소한다. 기록의 끝에 있지 않아도 된다. 오류: 할당 실패(out은
    // 그대로).
    //
    // 사용 예:
    //   Array<uint64> reversals(allocator);
    //   if (history.AppendReversals(turnTransactions.View(), reversals)) {
    //       (void)history.Reverse(reversals.View(), {}, "Redo Assistant Changes");
    //   }
    Result<void> AppendReversals(Span<const uint64> ids, Array<uint64>& out) const noexcept;
    TransactionAvailability CanUndo() const noexcept;
    TransactionAvailability CanRedo() const noexcept;

    // 모든 기록과 장벽을 비운다(15.7절). 열린 Transaction이 있거나 적용 중·통지 발행 중이면 Busy.
    Result<void> Reset() noexcept;

    // 기록을 지금 비울 수 없을 때(열린 Transaction·적용·통지 중) 비우기를 예약한다. 쉬고 있으면
    // 바로 비우고, 아니면 End·Cancel·Undo·Redo가 끝나 기록부가 쉬게 되는 때 비운다. 기록 단계가
    // 더는 적용될 수 없게 된 쪽(Docs/Design/NodeGraph 8.7절 등록표 변경·고장 세션)이 부른다 —
    // 그 단계가 공유 기록부의 undo를 막는 시간을 줄인다. Reset이 성공하면 예약이 풀린다.
    void RequestReset() noexcept;

    // 예약된 비우기(RequestReset)를 기록부가 쉬고 있으면 한다(쉬지 않으면 다시 미룬다). 기록부는
    // End·Cancel·Undo·Redo·교체 구간 닫기 끝에 스스로 부른다. 기록부 밖에서 바쁜 구간을 끝낸
    // 진입점(SpawnActorRecorded prepare — 40장 40.15절 3)이 기록·정리를 마친 뒤 부른다.
    void ResetIfRequested() noexcept;

    bool ResetRequested() const noexcept {
        return resetRequested_;
    }

    // owner를 가리키는 구조 단계(StructuralStep::DetachFrom)와 objects의 값 기록을 모든 기록(닫힌
    // 것·redo 목록·열린 Transaction·열린 동안 떼어 둔 것)에서 뗀다. owner나 objects가 곧 사라질 때
    // 부른다: 닫는 문서의 선택 집합(Docs/Design/RocksStrata/19-EditDocuments.ko.md 19.5절), 끝난
    // 메시 도구와 그 설정 객체(Docs/Design/MeshModeling 2.4절). owner는 단계를 넣은 쪽과 같은
    // 타입의 포인터다. null이면 값 기록만 뺀다. 열린 Transaction이 없으면 그 결과 효과 있는 단계가
    // 하나도 없는 닫힌 Transaction을 목록에서 빼고(장벽은 15.7절 버리기처럼 보정한다)
    // HistoryChanged를 알린다. 열려 있으면 떼기만 한다(열린 동안 떼어 둔 목록·장벽과 섞이지 않게 —
    // 빈 기록은 남는다). 오류: 적용 중·통지 발행 중·추적기 콜백 안 Busy, objects를 줬는데 편집이
    // 열려 있어도 Busy다(아무것도 바꾸지 않는다).
    //
    // 사용 예(문서 소멸 전):
    //   if (auto detached = history.DetachSteps(&document.Selection()); !detached) { ... }
    Result<void> DetachSteps(const void* owner, Span<const ObjectHandle> objects = {}) noexcept;

    // 지금 기록부가 쉬는지다(19.5절 저장·닫기 앞검사): 열린 Transaction, 적용 중(기록부·Registry
    // undo), 통지 발행 중, 추적기 콜백 안, 기록 없는 편집 구간(40.17절 2)이면 Busy다.
    Result<void> CheckIdle() const noexcept;

    // 객체 교체 구간을 연다·닫는다(Docs/Design/RocksStrata/15-Transactions.ko.md 15.13절 2 — Sparks
    // reload가 옛 객체를 끝내고 새 객체를 만든 뒤 기록부가 그것을 다시 잇기까지, UE
    // OnObjectsReinstanced 처리 구간). 보통 ObjectReplaceScope로 쓴다. 열린 동안 CheckIdle·
    // CheckCommandEntry·CheckStructuralEntry, Begin·BeginToken·Undo·Redo·Reset·장벽·
    // DetachSteps가 Busy이고(아직 잇지 않은 기록을 적용하지 않게) RequestReset은 예약만 한다.
    // 구간 안의 남의 undo 적용(코어 ReplaceReferences 등)은 세어 둔다 — 문서는 그동안 revision
    // 올리기를 미룬다(EditDocument). 기록부 변경은 RemapObjects가 표시한다. 닫으면 예약된 비우기를
    // 하고(그 통지가 나간다), 비우지 않았는데 기록부가 바뀌었거나 남의 적용을 보았으면
    // HistoryChanged를 한 번 낸다(contentChanged 거짓). 오류(열기): 이미 열림·열린 편집(Before와
    // After 사이) Busy, CheckIdle의 오류. 열지 않은 구간 닫기는 계약 위반이다(Fatal).
    //
    // 사용 예(셸 Tick — 15.13절 2 순서):
    //   if (auto opened = history.BeginObjectReplace(); opened) {
    //       ... reload 적용 → RemapObjects → SelectionSet::Remap ...
    //       history.EndObjectReplace();
    //   }
    Result<void> BeginObjectReplace() noexcept;
    void EndObjectReplace() noexcept;

    // 기록을 reload가 바꾼 객체에 다시 잇는다(Docs/Design/RocksStrata/15-Transactions.ko.md 15.13절
    // 3 — UE UTransBuffer::OnObjectsReinstanced). 교체 구간 안에서만 부른다. 값 기록은 대상마다:
    // ended 대상은 빼고, pairs 대상은 새 handle로 바꾸고, 살아 있는 대상이 바뀌었거나 그 형이
    // revisedTypes에 들면 필드마다 지금 형에 다시 묶으며(코어 RebindUndoValue·RebindUndoReferences
    // — 필드가 없거나 값 형이 다르면 그 필드 기록을 버린다), 지금 없는 대상은 되살린 뒤 적용할 때
    // 묶게 표시만 하며, 참조 기록과 값 상자 안 weak의 handle을
    // pairs면 새 handle로, ended면 null로 바꾼다. 구조 단계는 StructuralStep::RemapObjects로
    // 바꾼다. 비어 효과가 없어진 Transaction은 뺀다(장벽 보정). 끝에 고정을 새 handle로 다시
    // 잡는다(옛 객체 고정이 풀려 회수된다).
    //
    // 구조 단계가 Destroyed를 내면(되살리거나 다시 이을 객체가 끝났다 — Info) 또는 그 밖의
    // 실패(할당·lease·수명 조회·handle 교체 — Warning)면 기록부 전체를 구간 끝에 비운다
    // (outcome.reset 참, 결과는 Success — 빈 기록부는 일관된다). 빈 입력은 무동작 성공이고, 같은
    // 구간에서 비우기가 이미 예약됐으면 걷지 않고 reset 참을 돌려준다. 기록부가 쥔 것이 바뀌었을
    // 때만 구간을 닫을 때 HistoryChanged를 낸다(outcome 수는 ObjectRemapOutcome 참고).
    //
    // 오류(아무것도 바꾸지 않는다): 구간 밖·pairs의 null·from 중복·to 중복·to가 from에 있음·from이
    // ended에도 있음·to가 ended에도 있음·ended의 null InvalidArgument.
    //
    // 사용 예(셸 — 15.13절 2 순서):
    //   ObjectReplaceScope scope(history);
    //   ... reload 적용 ...
    //   auto remapped = history.RemapObjects(input);
    Result<ObjectRemapOutcome> RemapObjects(const ObjectRemapInput& input) noexcept;

    bool IsReplacingObjects() const noexcept {
        return replacing_;
    }

    // 기록 Spawn의 준비 구간을 연다·닫는다(Docs/Design/RocksStrata/40-PeerRequests.ko.md 40.15절 3
    // — UE SpawnActorDeferred와 FinishSpawning 사이의 설정). 보통 SpawnActorRecorded(…,
    // SpawnPrepare) 진입점만 쓴다. 열린 동안 CheckStructuralEntry(열린 Transaction이 없어도 —
    // NotFound보다 먼저 본다)·CheckCommandEntry·CheckIdle, Begin·BeginToken·Undo·Redo·Reset·장벽·
    // DetachSteps·BeginObjectReplace가 Busy다 — prepare 안의 기록 진입점과 명령은 Busy로
    // 돌아온다. 값 편집(EditObjects·EditField)은 관찰자가 거부할 수 없으므로(코어 EditObserver는
    // void) 기록하지 않고 Error 로그로 알리며 위반을 표시한다(그 객체의 패키지는 기록 없는
    // 변경으로 모은다 — prepare는 새 Actor의 필드를 직접 쓴다). 출처가 Undo인 편집(기록부 밖 코어
    // 적용)도 같은 위반이고, 확보한 기록 자리를 쓰는 RecordStructural도 Busy다. 구간 동안 미룬
    // 비우기(RequestReset)는 닫을 때 하지 않는다 — 진입점이 끝날 때 ResetIfRequested로 한다.
    //
    // 오류: 이미 열렸으면 Busy(열기), 구간에 값 편집 위반이 있었으면 Busy(닫기 — 구간은 닫힌다,
    // 진입점은 Actor째 정리한다). 열지 않은 구간 닫기는 계약 위반이다(Fatal).
    //
    // 사용 예(진입점 안):
    //   if (auto opened = history.BeginSpawnPrepare(); opened) {
    //       auto prepared = prepare.function(world, actor, prepare.user);
    //       auto closed = history.EndSpawnPrepare();   // 위반이면 Busy
    //   }
    Result<void> BeginSpawnPrepare() noexcept;
    Result<void> EndSpawnPrepare() noexcept;

    bool IsPreparingSpawn() const noexcept {
        return preparing_;
    }

    // undo 장벽이다(에셋 편집기를 연 동안 — 장벽 시점보다 앞으로는 undo하지 않는다, 중첩). 오류:
    // 적용 중·열린 Transaction이 있으면 Busy(닫힐 때 되살리는 장벽과 섞이지 않게), 할당 실패
    // OutOfMemory, 장벽 없는 Pop InvalidArgument.
    Result<void> PushUndoBarrier() noexcept;
    Result<void> PopUndoBarrier() noexcept;

    // 다음 undo·redo의 제목(없으면 빈 값), 되돌릴 수 있는 수·다시 할 수 있는 수, 상자 수다.
    // 번호의 거래 제목이다. 기록에 없으면 비어 있다. 기록이 바뀔 때까지 유효하다.
    StringView TitleOf(uint64 transaction) const noexcept;
    StringView NextUndoTitle() const noexcept;
    StringView NextRedoTitle() const noexcept;
    usize UndoCount() const noexcept;
    usize RedoCount() const noexcept;
    usize BoxCount() const noexcept;
    // 모든 Transaction의 구조 단계가 쥔 스냅샷 byte 합이다(17.11절 c2 예산).
    usize SnapshotBytes() const noexcept;

    // package를 건드린 Transaction(되돌린 것·예산으로 떼어 둔 것 포함)의 가장 오래된 id와 가장 새
    // id다(AssetSystem 23.4절 2 — 저장이 bulk를 남길지 정한다). 없으면 거짓이고 값을 쓰지 않는다.
    // 패키지 추적기(SetPackageTracker)가 걸린 동안의 기록만 안다. 패키지를 다 적지 못한
    // Transaction(할당 실패)은 모든 패키지를 건드린 것으로 본다.
    bool PackageRange(AssetId package, uint64& oldest, uint64& newest) const noexcept;

    // 실행 취소·다시 하기·Cancel로 기록을 객체에 적용한 횟수다(늘기만 한다 — Reset도 되돌리지
    // 않는다).
    uint64 AppliedCount() const noexcept {
        return appliedCount_;
    }

    // 가장 오래 남은 Transaction id를 받아 그 기록들이 되찾을 수 있는 bulk byte 수를 주는 함수를
    // 건다(비면 뗀다). 새 Transaction을 열 때 그 값이 TransactionLimits::maxRetainedBulkBytes를
    // 넘으면 오래된 것부터 버린다. 함수 안에서 기록부를 바꾸면 안 된다.
    using RetainedBulkQuery = Delegate<uint64(uint64)>;
    void SetRetainedBulkQuery(RetainedBulkQuery&& query) noexcept {
        retainedBulk_ = Move(query);
    }

    // 기록부가 기록을 담는 allocator다(구조 진입점이 기록을 같은 allocator로 만든다).
    Allocator& GetAllocator() const noexcept {
        return allocator_;
    }

    // 기록하는 Registry다(구조 진입점이 World Registry와 같은지 본다).
    ObjectRegistry& Registry() const noexcept {
        return registry_;
    }

    // 기록부의 접근 문맥이다(명령 계층이 같은 문맥으로 검증·편집한다).
    const ObjectAccessContext& Access() const noexcept {
        return access_;
    }

    // 열린 범위 깊이다(0이면 열린 Transaction이 없다 — 명령 범위 규칙, 18.6절).
    uint32 Depth() const noexcept {
        return depth_;
    }

    // 구조 진입점의 첫 검사다(17.11절 ST4c3b — World를 바꾸기 전에 부른다). 오류: 열린
    // Transaction 없음 NotFound, 적용 중·열린 편집(관찰자 Before와 After 사이)·진행 중
    // InteractiveEdit·배타 상호작용 Busy, 객체 교체·Spawn 준비 구간 Busy(NotFound보다 먼저), 그
    // 밖의 코어 편집 진입 거부(CheckEditEntry)는 그 오류.
    Result<void> CheckStructuralEntry() const noexcept;

    // 명령 진입 검사다(18.6절 1·2단계 — 명령 계층이 Transaction을 열기 전에 부른다). 코어 편집 진입
    // 거부(CheckEditEntry — 스레드·문맥은 그 오류)를 먼저 보고, 적용 중·Registry undo 적용 중·기록
    // 통지 중·열린 편집(관찰자 Before와 After 사이)·배타 상호작용은 Busy다. allowInteractive면 진행
    // 중인 InteractiveEdit와 그 열린 편집을 빼고 본다(끌기 자신의 갱신 — 18.6절 2단계 예외).
    // allowExclusive면 배타 상호작용을 빼고 본다(그 상호작용 자신의 갱신).
    Result<void> CheckCommandEntry(bool allowInteractive = false,
                                   bool allowExclusive = false) const noexcept;

    // 배타 상호작용을 세운다·내린다(Docs/Design/NodeGraph 8.7절 그래프 bracket — 열린 Transaction이
    // 여러 프레임 동안 남고 그 사이 다른 명령이 그 안에 섞이면 안 된다). 서 있는 동안
    // CheckCommandEntry(allowExclusive 거짓)·CheckStructuralEntry가 Busy다. CheckIdle은 열린
    // Transaction으로 이미 Busy다. 오류: 이미 서 있으면 Busy. 내리기는 서 있지 않아도 아무것도 하지
    // 않는다.
    Result<void> BeginExclusiveInteraction() noexcept;
    void EndExclusiveInteraction() noexcept;

    bool ExclusiveInteractionOpen() const noexcept {
        return exclusive_;
    }

    // 열린 Interactive 편집 수다(Before와 After 사이 — 저장 전 hook 재검사가 hook 전과 견준다,
    // 40장 40.17절 1).
    usize OpenEditCount() const noexcept {
        return openEditCount_;
    }

    // 구조 단계 steps개를 더할 자리(단계 칸·단계 목록 자리 — 구조 진입 사이 hook이 여는 값 단계
    // 하나 몫까지)를 미리 확보한다(17.11절 c2 리뷰). 진입점은 World를 바꾸기 전에 부른다 — 확보한
    // 칸이 남아 있는 동안 RecordStructural은 진입 검사를 다시 하지 않고(열린 Transaction만 본다)
    // 할당하지 않는다(중첩 진입이 자리를 먼저 썼으면 늘린다). 남은 칸은 다음 기록이 쓴다. 오류:
    // steps 0 InvalidArgument, CheckStructuralEntry의 오류, 할당 실패 OutOfMemory(아무것도 바꾸지
    // 않는다).
    Result<void> ReserveStructural(usize steps = 1) noexcept;
    // 확보한 칸 steps개를 돌려놓는다(진입점이 확보 뒤 기록 없이 실패할 때 — 남은 칸이 다음 기록의
    // 진입 검사를 건너뛰게 하지 않는다). 남은 칸보다 많으면 모두 버린다.
    void CancelReservation(usize steps) noexcept;

    // 열린 Transaction 끝에 구조 단계를 더한다(앞 값 단계는 봉인되고 이후 편집은 새 값 단계를
    // 연다). 기록부 전체에서 step이 덮는 handle의 고정을 놓고(참조 기록·다른 구조 단계의 import
    // 고정 — 그리고 step 자신의 고정 중 다른 구조 단계가 덮는 것) step->Finish()를 부른다. 성공하면
    // step의 소유가 넘어가고, 실패하면 step은 호출자에게 그대로 남는다(진입점이 World를 되돌린다).
    // ReserveStructural 뒤에는 열린 Transaction 없음(NotFound — 그 사이 hook이 닫음)·적용 중
    // Busy·자리를 다시 늘리는 할당 실패만 있다. 오류: 빈 step InvalidArgument,
    // CheckStructuralEntry의 오류, 할당 실패 OutOfMemory.
    //
    // 사용 예:
    //   UniquePtr<StructuralStep> step = ...;   // World를 바꾼 기록
    //   if (auto recorded = history.RecordStructural(step); !recorded) { ... step으로 되돌린다 ...
    //   }
    Result<void> RecordStructural(UniquePtr<StructuralStep>& step) noexcept;

    // 구조 단계 step이 덮는 handle의 고정을 기록부 전체에서 놓는다(값 기록 고정, 다른 구조 단계의
    // 고정, step 자신의 고정 중 다른 구조 단계가 덮는 것). RecordStructural·적용이 부르고, 진입점은
    // 기록하지 못한 단계를 되돌리기 전에 부른다(지운 노드가 기록의 고정 때문에 회수되지 않아
    // 되살리지 못하는 일을 막는다 — 17.11절 c2 재검토).
    void ReleaseCoveredPins(StructuralStep& step) noexcept;
    // 기록부 전체의 참조 기록과 구조 단계 고정을 지금 덮개로 다시 잡는다(덮던 단계를 버린 뒤 —
    // 기록하지 못한 단계를 되돌린 진입점도 부른다).
    void RefreshAllPins() noexcept;

    // 기록부의 어느 구조 단계(열린·되돌린·떼어 둔 Transaction 모두)가 handle을 덮는지다(참조 기록·
    // import 고정에서 뺀다 — 17.11절 c2 리뷰).
    bool IsCovered(ObjectHandle handle) const noexcept;

    // 강한 참조 끊기의 거르기다(CutStrongReferences — 참이면 그 항목을 끊는다).
    using ReferrerFilter = bool (*)(void* user, const StrongReferenceField& entry) noexcept;
    // 간선 하나(owner의 필드 안 target handle)의 거르기다(참이면 끊는다 — 여러 루트를 함께 지울 때
    // 같은 루트 안 간선을 남기고 루트 사이 간선만 끊는다).
    using EdgeFilter = bool (*)(void* user, ObjectHandle owner, ObjectHandle target) noexcept;

    // targets를 강한 참조로 가리키는 필드를 null로 끊고 끊기 전 내용을 열린 Transaction에 확정
    // 기록으로 넣는다(17.11절 ST4c3c — 삭제 1단계, UE 강제 삭제의 참조 null 쓰기). 찾기는
    // CollectStrongReferrers이고 filter(nullptr이면 모두)를 통과한 항목의 handle 중
    // edge(nullptr이면 모두)가 받은 것만 끊는다 — 진입점이 World 장부 간선(Level actors 등)과 같이
    // 지우는 부분 트리 안의 참조를 거른다. 끊을 handle이 없는 필드·owner는 쓰지도 기록하지도
    // 않는다. 쓰기는 편집 진입점이 아니라 참조 기록의 되쓰기(ApplyUndo — ReadOnly·CanEdit·검증
    // hook을 보지 않는다)이고, 쓰인 owner의 기록을 열린 값 단계에 넣는다((owner, 필드)의 기록이
    // 이미 있으면 그 옛 기록을 둔다 — 첫 기록 규칙). 적용 동안 targets를 고정한다(기록으로만 남는
    // 동안 회수되지 않게). 결과는 끊은 handle 수다(null로 바꾼 handle — 쓰인 owner만).
    //
    // 관찰자는 끊기를 다른 되쓰기처럼 OnUndoApplied(origin Undo)로 받는다(dirty는 기록부가 owner의
    // 패키지 기록과 함께 켠다 — 19장 19.3절). 끊을 handle이 남은 Required 필드는 저장이 null을
    // 거부하므로 받지 않는다.
    //
    // receipt를 주면(빈 영수증이어야 한다 — 아니면 InvalidArgument) 쓴 기록을 남겨 RevertCut이
    // 되돌릴 수 있게 한다(자리는 쓰기 전에 확보한다).
    //
    // pairs를 주면 targets 가운데 짝(from)이 있는 것은 null 대신 to로 바꾼다. 그 필드는
    // Required여도 받는다. 지울 것을 새로 만든 것으로 갈아 끼우는 명령이 쓴다. to는 살아 있고 그
    // 자리에 들어갈 수 있는 형이어야 한다(아니면 그 owner의 쓰기가 실패하고 아무것도 쓰지 않는다).
    // from이 겹치면 InvalidArgument다.
    //
    // 오류: CheckStructuralEntry의 오류, 찾기 오류(생성 트랜잭션 진행 중 Busy 등), 거른 항목 중
    // 끊을 수 없는 모양(None)이나 끊을 handle이 남은 Required 필드가 있으면 Unsupported, 할당 실패,
    // ApplyUndo의 Failure(모두 아무것도 쓰지 않는다). 대상별 쓰기 실패는 쓰인 owner를 기록으로
    // 되돌린 뒤 첫 오류로 실패한다(아무것도 쓰지 않은 것과 같다 — 진입점은 삭제를 멈춘다). 되돌리지
    // 못한 owner만 Error 로그와 함께 기록으로 남아 Transaction의 undo·Cancel이 되돌린다.
    //
    // 사용 예(삭제 진입점):
    //   auto cut = history.CutStrongReferences(doomed, &SkipLedger, &AcrossRoots, &context);
    //   if (!cut) { return cut.Error(); }   // 아무것도 지우지 않는다
    Result<usize> CutStrongReferences(Span<const ObjectHandle> targets, ReferrerFilter filter,
                                      EdgeFilter edge, void* user, CutReceipt* receipt = nullptr,
                                      Span<const ObjectReplacement> pairs = {}) noexcept;

    // object의 저장되는 최상위 필드(Transient와 이벤트를 뺀 모두)의 지금 내용을 열린 Transaction에
    // 확정 기록으로 넣는다(UE Modify — Docs/Design/MeshEditor 10.9절). 편집 진입점을 거치지 않고
    // 객체를 통째로 고치는 도구(재임포트)가 고치기 직전에 부른다. 하위 객체는 따라가지 않는다. 같은
    // 값 단계에 이미 기록된 필드는 그 옛 기록을 둔다(첫 기록 규칙). 객체의 패키지를 적고 dirty로
    // 둔다. 관찰자는 부르지 않는다 — 고친 쪽이 끝난 뒤 스스로 다시 읽게 알린다.
    //
    // 오류: CheckStructuralEntry의 오류(열린 Transaction 없음 NotFound, 적용 중·열린 편집·준비
    // 구간 Busy), 죽은 객체 StaleHandle, 기록할 수 없는 필드의 오류(필드 이름을 Error 로그에
    // 남긴다), 할당 실패. 실패하면 Transaction과 dirty는 그대로다 — 호출자는 객체를 고치지 않는다.
    //
    // 사용 예(재임포트):
    //   TransactionScope scope(history, title);
    //   for (const ObjectHandle output : outputs) {
    //       if (auto recorded = history.RecordObject(output); !recorded) { return recorded; }
    //   }
    //   ... 임포터가 output의 필드를 바로 고친다 ...
    Result<void> RecordObject(ObjectHandle object) noexcept;

    // 준비한 값을 객체와 맞바꿔 쓰고 기록한다. 편집 진입점을 거치지 않으므로 ReadOnly와 CanEdit를
    // 보지 않고, 관찰자는 OnUndoApplied(origin Undo)로 받는다(CutStrongReferences와 같다). 참조를
    // 한 번에 옮기는 명령이 쓴다. edits는 owner마다 연속이고 (owner, field)가 겹치지 않아야 한다.
    //
    // 성공하면 상자들은 쓰기 전 값을 담는다. 같은 Transaction에서 같은 edits로 한 번 더 부르면
    // 되돌아간다. 같은 값 단계에 이미 기록된 필드는 그 옛 기록을 둔다(첫 기록 규칙).
    //
    // 오류: 차례나 겹침 InvalidArgument, RecordObject의 오류, 할당 실패, ApplyUndo의 오류. 대상
    // 하나라도 쓰지 못하면 쓴 것을 되돌리고 첫 오류로 실패한다. 되돌리지 못한 owner는 Error 로그를
    // 남기고 Transaction의 undo와 Cancel이 되돌린다. 실패해도 바뀌지 않은 필드의 기록과 dirty는
    // 남을 수 있다.
    //
    // 사용 예:
    //   auto collected = CollectWeakEdits(registry, access, table, nullptr, nullptr, edits,
    //   refused); auto written = history.SwapRecorded(edits.View()); if (written && !rest()) {
    //   (void)history.SwapRecorded(edits.View()); }   // 되돌린다
    Result<void> SwapRecorded(Span<FieldValueEdit> edits) noexcept;

    // object의 저장되는 최상위 필드의 지금 내용과 패키지 저장 상태를 capture에 뜬다(Docs/Design/
    // RocksStrata/15-Transactions.ko.md 15.14절). 기록부와 객체는 바꾸지 않는다. 하위 객체는
    // 따라가지 않는다. capture에 있던 것은 성공했을 때만 바뀐다.
    //
    // 오류: 적용 중·열린 편집 Busy(반쯤 쓴 값을 뜨지 않게), 죽은 객체 StaleHandle, 기록할 수 없는
    // 필드의 오류(필드 이름을 Error 로그에 남긴다), 할당 실패.
    Result<void> CaptureObject(ObjectHandle object, ObjectCapture& capture) noexcept;

    // capture에 뜬 내용을 다른 객체 to에도
    // 쓴다(Docs/Design/RocksStrata/15-Transactions.ko.md 15.14절 6 — 붙잡은 에셋의 적용한 판을 읽는
    // 사본). capture는 그대로 되쓰는 데 쓸 수 있다. 실행 취소 기록과 통지는 없으므로 to는 기록하지
    // 않는 임시 객체여야 한다.
    //
    // 오류: 빈 capture·to가 뜬 객체 자신 InvalidArgument, 적용 중·열린 편집 Busy, 타입이 다른 to와
    // 죽은 객체의 오류, 할당 실패. 실패하면 to와 capture는 그대로다. 되돌리는 일까지 실패하면 Error
    // 로그를 남기고 capture가 빈다.
    //
    // 사용 예:
    //   if (auto copied = history.CopyCapture(applied, snapshot); !copied) { return copied; }
    Result<void> CopyCapture(ObjectCapture& capture, ObjectHandle to) noexcept;

    // capture를 뜬 객체를 그 내용으로 되쓴다. title의 실행 취소 단계 하나가 되고(undo하면 되쓰기
    // 전으로 돌아간다), 다른 Transaction은 그대로다. 관찰자는 다시 하기처럼 OnUndoApplied(origin
    // Undo)로 받고, 통지는 보통 Transaction처럼 Started·Finalized·HistoryChanged다. 패키지는 뜬 때
    // 깨끗했고 그 뒤 저장하지 않았으면 깨끗해지고, 아니면 dirty다. 성공하면 capture는 빈다.
    //
    // 오류: 빈 capture InvalidArgument, 쉬고 있지 않으면(열린 Transaction·적용·통지 중) Busy,
    // 되쓰지 못하면(객체가 죽음·hook이 거부) 그 오류다. 실패하면 객체·기록부·capture는 그대로다.
    //
    // 사용 예: ObjectCapture 참고.
    Result<TransactionOutcome> RestoreObject(ObjectCapture& capture, StringView title) noexcept;

    // 바꿀 객체를 미리 알 수 없는 함수(에디터 버튼)가 도는 동안, 곧 바뀔지 모르는 object를 뜬다
    // (Docs/Design/ScriptRuntime/55-EI13.ko.md b2b-D4). 뜨는 것은 CaptureObject와 같다. 다른 점은
    // 둘이다: 열린 편집·적용·추적기 콜백 안에서도 뜨고, 저장하지 않는 객체(추적기가 있는데
    // 패키지가 없음)면 capture를 비우고 성공한다. 부르는 쪽은 객체가 처음 바뀌기 전에 부른다.
    //
    // 오류: 죽은 객체 StaleHandle, 기록할 수 없는 필드의 오류(필드 이름을 Error 로그에 남긴다),
    // 할당 실패. 실패하면 capture는 그대로다.
    Result<void> CaptureForRecord(ObjectHandle object, ObjectCapture& capture) noexcept;

    // 뜬 값들을 열린 Transaction id의 앞 값으로 기록한다(b2b-D2). captures의 객체들을 값 단계
    // 하나로 묶어 맨 앞에 넣는다: 뜬 뒤 그 Transaction에 기록된 편집보다 앞선 값이기 때문이다. 빈
    // capture는 건너뛴다. 객체의 패키지를 뜬 때의 저장 상태로 적고(이미 적혀 있으면 앞선 기록을
    // 둔다) dirty로 둔다. 관찰자는 부르지 않는다. 성공하면 captures는 모두 빈다.
    //
    // 오류: CheckStructuralEntry의 오류(열린 Transaction 없음 NotFound, 적용 중·열린 편집 Busy),
    // 다른 Transaction이 열려 있음 InvalidArgument, 확보한 구조 단계 자리가 남음 Busy, 할당 실패.
    // 실패하면 기록부와 captures의 값은 그대로다.
    //
    // 사용 예(누르기 명령):
    //   ... 함수가 도는 동안 CaptureForRecord로 뜬다 → 안 바뀐 필드는 DropField ...
    //   if (auto recorded = history.RecordCaptured(id, captures); !recorded) { ... 되돌린다 ... }
    Result<void> RecordCaptured(uint64 id, Span<ObjectCapture> captures) noexcept;

    // 뜬 값들을 기록 없이 객체에 되쓴다(b2b-D8 — 실패한 누르기의 되돌리기). 관찰자는 실행 취소처럼
    // OnUndoApplied(origin Undo)로 받고, 패키지는 뜬 때의 dirty로 돌아간다(그 뒤 저장했으면 dirty).
    // othersChanged면 뜨지 못한 변경이 남아 있다는 뜻이라 패키지를 모두 dirty로 둔다. title은
    // 로그에 쓴다. 성공하면 captures는 비고, 대상별 실패는 결과로 알린다.
    //
    // 오류: 적용·통지 중, 열린 편집, 교체·준비 구간 Busy, 할당 실패, 첫 객체를 쓰기 전의 적용
    // 오류. 실패하면 객체와 captures는 그대로다.
    Result<TransactionOutcome> RevertCaptured(Span<ObjectCapture> captures, StringView title,
                                              bool othersChanged = false) noexcept;

    // 같은 패키지의 captures가 모두 그 패키지의 맨 앞 상태(그때 dirty였는지·저장 수)를 갖게 한다.
    // 열린 Transaction이 적은 패키지면 그 기록이고, 아니면 맨 앞 것의 상태다. 여러 객체를 차례로
    // 뜨는 동안 앞선 변경이 패키지를 dirty로 만들었을 수 있어, 그 Transaction을 닫거나 취소하기
    // 전, DropField로 앞 것이 비기 전에 부른다. captures는 뜬 순서다. 오류: 할당 실패(그때 일부만
    // 맞췄다).
    Result<void> ShareFirstPackages(Span<ObjectCapture> captures) const noexcept;

    // 열린 Transaction의 확정된 값 기록이 담은 (객체, 필드)를 out에 더한다(같은 것이 여러 단계에
    // 있으면 여러 번). 열린 Transaction이 없으면 더하지 않는다. 오류: 할당 실패.
    Result<void> CollectOpenFields(Array<RecordedFieldId>& out) const noexcept;

    // 열린 Transaction이 건드린 객체를 out에 더한다: 확정된 값 기록의 객체와, 내용을 바꾸는 구조
    // 단계의 Objects와 패키지 기준(VisitPackageAnchors)이다. 같은 객체가 여러 번 들 수 있고, 지운
    // 객체의 handle과 Level도 든다. 지운 Component는 소유 Actor가 기준으로 온다. 고르기만 바꾼
    // 단계는 넣지 않는다. 열린 Transaction이 없으면 더하지 않는다. 오류: 할당 실패.
    //
    // 사용 예(닫기 직전 구독자가 이 Transaction이 바꾼 Actor를 찾는다):
    //   Array<ObjectHandle> touched(allocator);
    //   if (auto listed = history.CollectOpenObjects(touched); !listed) { return; }
    Result<void> CollectOpenObjects(Array<ObjectHandle>& out) const noexcept;

    // 복제한 객체의 짝을 열린 Transaction에 남긴다(Docs/Design/RocksStrata/59-ActorDuplicate.ko.md
    // 59.11절). sources와 copies는 크기가 같고 같은 자리가 짝이다. 복제하는 함수가 부른다. 닫거나
    // 취소하면 버리고 undo와 redo에는 없다. 열린 Transaction이 없으면 아무것도 하지 않는다. 오류
    // (남기지 않는다): 크기가 다르면 InvalidArgument, 할당 실패.
    Result<void> NoteCopies(Span<const ObjectHandle> sources,
                            Span<const ObjectHandle> copies) noexcept;

    // 열린 Transaction에서 복제한 객체의 짝을 복제한 차례로 out에 더한다. 액터와 컴포넌트와 그
    // 하위 객체가 모두 든다. 그 뒤에 지운 객체도 들어 있으므로 쓰는 쪽이 살아 있는지 본다. 열린
    // Transaction이 없으면 더하지 않는다. 오류: 할당 실패.
    //
    // 사용 예(닫기 직전 구독자가 복제한 바위에 딸린 자료도 복사한다):
    //   Array<CopiedObject> copies(allocator);
    //   if (auto listed = history.CollectOpenCopies(copies); !listed) { return; }
    //   for (const CopiedObject& pair : copies) { CopyAttachedData(pair.source, pair.copy); }
    Result<void> CollectOpenCopies(Array<CopiedObject>& out) const noexcept;

    // 열린 Transaction id를 붙잡는다. 놓을 때까지 그것을 끝내는 End(깊이 1)와 Cancel이 Busy다.
    // 겹쳐 연 범위의 End는 된다. 남의 코드(버튼 함수)를 Transaction 안에서 부르는 명령이, 그
    // 코드가 Transaction을 끝내 앞뒤 기록이 갈라지지 않게 쓴다. 겹쳐 붙잡지 않는다.
    //
    // 오류: 열린 Transaction이 id가 아니거나 깊이가 1이 아니면 InvalidArgument, 이미 붙잡혔으면
    // Busy.
    //
    // 사용 예:
    //   if (auto held = history.HoldOpen(id); !held) { ... }
    //   CallUserCode();
    //   const bool intact = !history.HoldRefused();   // 끝내거나 취소하려 하지 않았다
    //   history.ReleaseHold();
    Result<void> HoldOpen(uint64 id) noexcept;

    // 붙잡은 것을 놓는다(붙잡지 않았으면 아무것도 하지 않는다).
    void ReleaseHold() noexcept {
        held_ = false;
    }

    // 마지막 HoldOpen 뒤에 End나 Cancel을 거절한 적이 있는지다.
    bool HoldRefused() const noexcept {
        return holdRefused_;
    }

    // receipt의 끊기를 되돌린다: 끊기 전 기록으로 되쓰고(ApplyUndo — 관찰자는 origin Undo로 받는다)
    // 그 끊기가 새로 넣은 기록을 Transaction에서 뺀다. 되돌리지 못한 owner는 Error 로그와 함께
    // 기록으로 남는다(Transaction의 undo·Cancel이 되돌린다). 끝나면 영수증은 빈다. 끊긴 대상이
    // 살아 있어야 한다(지우기 전에 부른다). 그 사이 hook이 그 Transaction을 Cancel했으면 이미
    // 되돌려졌으니 무동작 성공이고, End로 닫았으면(가장 최근 Transaction) 그 기록으로 되돌리고 비면
    // 버린다(17.11절 c2 재검토). 오류: 그 뒤 다른 Transaction이 열렸거나 더해졌으면
    // InvalidArgument, 적용 중 Busy, 할당 실패 OutOfMemory(그때 아무것도 쓰지 않는다), ApplyUndo의
    // Failure.
    Result<void> RevertCut(CutReceipt& receipt) noexcept;

    // 열린 Transaction의 마지막 단계가 구조 단계면 그것이다(값 단계가 뒤에 있거나 열린
    // Transaction이 없으면 null — 18.7절 선택 단계 합치기). 포인터는 그 단계가 버려질 때까지
    // 유효하다.
    StructuralStep* LastOpenStep() const noexcept;

    // 열린 Transaction 없이 World를 바꾼 구조 진입이 부른다: TransactionEventKind::Unrecorded
    // (contentChanged 참, packages = 그 앞 MarkPackages의 패키지)를 발행한다(18.3절 — 기록이 없어도
    // 문서 revision이 오른다).
    void NoteUnrecorded() noexcept;
    // package의 내용을 이 기록부 밖에서 통째로 바꿨다(열린 에셋을 덮어쓴 임포트 — 19.5절):
    // package를 실은 Unrecorded를 발행해, 그것을 보이는 문서와 화면이 다시 읽게 한다. dirty는
    // 바꾸지 않는다(바꾼 쪽이 이미 저장했거나 표시했다). 앞의 기록은 그대로이므로 맞지 않게 됐으면
    // 먼저 RequestReset을 부른다.
    void NoteReplaced(AssetId package) noexcept;

    // 기록하지 않는 변경(열린 Transaction 없음·기록 실패 뒤 되돌리기)이 바꿀 객체의 패키지를 기록
    // 없이 dirty로 둔다(19.3절 — UE Modify의 bAlwaysMarkDirty). 지울 객체는 패키지를 찾을 수 있게
    // 바꾸기 전에 부른다. 찾은 패키지는 다음 NoteUnrecorded의 통지에 싣는다. 추적기가 없으면
    // 아무것도 하지 않는다.
    void MarkPackages(Span<const ObjectHandle> objects) noexcept;
    // step의 기준 객체(StructuralStep::VisitPackageAnchors)로 MarkPackages와 같이 한다(기록하지
    // 못한 구조 단계 — 기준 객체는 지운 뒤에도 살아 있다).
    void MarkStepPackages(const StructuralStep& step) noexcept;

    // 열린 Transaction이 있는지와 그 id(없으면 0)다.
    bool IsOpen() const noexcept {
        return depth_ > 0;
    }

    uint64 OpenId() const noexcept {
        return depth_ > 0 ? openId_ : 0;
    }

    // 열린 Transaction의 구조 단계들이 새로 만든 객체를 만든 순서로 out 끝에 더한다
    // (StructuralStep::CreatedObjects). 열린 Transaction이 없으면 아무것도 더하지 않는다. 같은
    // Transaction에서 만든 뒤 지운 객체도 들어 있으므로 쓰는 쪽이 살아 있는지 본다. undo와 redo로
    // 되살린 객체와 로드한 객체는 들지 않는다. 실패는 할당 오류이고 out은 일부만 찼을 수 있다.
    //
    // 사용 예(닫기 직전에 새 component를 마저 설정한다):
    //   void OnTransactionClosing(TransactionHistory& history, uint64) noexcept override {
    //       Array<ObjectHandle> created(allocator);
    //       if (auto listed = history.AppendCreated(created); listed) { ... }
    //   }
    Result<void> AppendCreated(Array<ObjectHandle>& out) const noexcept;

    // 편집이 쓰기 전의 값을 기록하지 못한 수(필드마다 하나, 줄지 않는다)와 마지막 까닭이다. 쓰는
    // 함수가 편집 앞뒤의 수를 견줘, undo로 돌릴 수 없는 쓰기를 그만둔다(18.6절 EditFields).
    uint64 RecordFailures() const noexcept {
        return recordFailures_;
    }

    ErrorCode LastRecordError() const noexcept {
        return lastRecordError_;
    }

    // 기록부 자신이 적용 중인지다(재진입 연산은 Busy).
    bool IsApplying() const noexcept {
        return applying_;
    }

    // 패키지 dirty 추적기를 건다(19.3절 — null이면 뗀다). 걸면 기록부가 기록과 함께 패키지
    // dirty를 켜고, 적용 전에 fence 규칙(새 dirty = 기록 때 dirty || 저장 수가 바뀜)으로 정하고,
    // 적용 뒤 되쓰지 못한 객체·기록 없는 패키지를 dirty로 둔다. 기록이 빈 때(시작 직후·Reset 뒤)
    // 건다 — 그 전 기록의 적용은 패키지 기록이 없어 객체마다 Warning과 함께 dirty로 둔다.
    void SetPackageTracker(PackageDirtyTracker* tracker) noexcept {
        tracker_ = tracker;
    }

    // 패키지 dirty 추적기가 걸려 있는지다(40.17절 3 — 없으면 MarkPackages가 아무것도 하지
    // 않는다).
    bool HasPackageTracker() const noexcept {
        return tracker_ != nullptr;
    }

    // object가 속한 패키지의 dirty 상태를 state에 두고 참이다. 추적기가 없거나 추적하지 않는
    // 객체면 거짓이다. 기록하지 않는 변경을 한 쪽이 그 뒤 저장했는지를 저장 수로 안다.
    //
    // 사용 예:
    //   PackageDirtyState state;
    //   if (history.FindPackageState(component, state) && state.saves == savesAtChange) {
    //       // 바꾼 뒤 아직 저장하지 않았다.
    //   }
    bool FindPackageState(ObjectHandle object, PackageDirtyState& state) noexcept;

    // 기록 없는 편집 구간을 연다(Docs/Design/RocksStrata/40-PeerRequests.ko.md 40.17절 2 —
    // UnrecordedEditScope). 열린 동안 Transaction 밖 편집은 Warning 없이 패키지만 dirty로 두고,
    // NoteUnrecorded는 닫을 때 한 번으로 모은다. 통지 구독자(UndoApplied·RedoApplied·Canceled·
    // Finalized — 적용이 끝나고 Transaction이 닫힌 뒤) 안에서도 열 수 있다. 구간 안에서 연
    // Interactive 편집은 닫기 전에 끝낸다(남으면 닫을 때 Fatal). 오류: 열린 Transaction·적용 중·
    // 추적기 콜백 안·준비 구간·객체 교체 구간·열린 Interactive 편집(Before와 After 사이)·이미 열린
    // 구간 Busy. 수명: 구간은 이 기록부보다 먼저 닫는다(열린 채 기록부가 끝나면 Fatal).
    Result<UnrecordedEditScope> BeginUnrecorded() noexcept;

    // 기록 없는 편집 구간이 열렸는지다.
    bool IsUnrecordedOpen() const noexcept {
        return unrecorded_;
    }

    // 상태 구독자다(15.7절 — 발행 중 추가는 다음부터, 제거는 즉시). 오류: 이미 있으면
    // InvalidArgument, 할당 실패 OutOfMemory.
    Result<void> AddListener(TransactionListener& listener) noexcept;
    void RemoveListener(TransactionListener& listener) noexcept;

    // 닫기 직전 구독자다(Docs/Design/RocksStrata/40-PeerRequests.ko.md 40.16절 1 —
    // TransactionClosingListener). order가 앞인 것이 모두 끝난 뒤 뒤의 것이 불린다. 통지 중 추가는
    // 다음 닫기부터, 제거는 즉시다. 오류: 이미 있으면 InvalidArgument, 할당 실패 OutOfMemory.
    Result<void>
    AddClosingListener(TransactionClosingListener& listener,
                       TransactionClosingOrder order = TransactionClosingOrder::Write) noexcept;
    void RemoveClosingListener(TransactionClosingListener& listener) noexcept;

    // 열린 Transaction이 object의 필드를 실제로 바꿨는지다. 쓰지 않은 편집, 아직 확정하지 않은
    // 끌기, 구조 단계는 세지 않는다. 열린 Transaction이 없으면 거짓이다. 닫기 직전 구독자가 자기
    // 객체의 편집만 골라 덧붙일 때 쓴다(기록부는 여러 문서가 나눠 쓴다).
    //
    // 사용 예:
    //   void OnTransactionClosing(TransactionHistory& history, uint64) noexcept override {
    //       if (history.HasOpenEdit(object_)) { NormalizeObject(); }
    //   }
    bool HasOpenEdit(ObjectHandle object) const noexcept;

    // 만들 때 받은 기록부 예산이다(40.16절 2 — 바뀌지 않는다). 큰 편집 앞에서 기록 예산을 보는
    // 쪽(지형 sink)이 쓴다.
    const TransactionLimits& Limits() const noexcept {
        return limits_;
    }

private:
    friend class TransactionRecorder;
    friend class UnrecordedEditScope;

    // 닫기 직전 구독자 하나다. 통지 중에 뺀 것은 listener가 null이다.
    struct ClosingEntry {
        TransactionClosingListener* listener = nullptr;
        TransactionClosingOrder order = TransactionClosingOrder::Write;
    };

    // 기록기 콜백이다(15.4절).
    void RecordBefore(const EditBatch& batch) noexcept;
    void ResolveAfter(const EditBatch& batch) noexcept;
    void WithdrawEdit(const EditBatch& batch) noexcept;
    void CollectApplied(const EditBatch& batch) noexcept;

    Transaction* Open() noexcept;
    // 열린 값 단계(마지막 단계가 값 단계일 때)다(없으면 nullptr — 첫 기록 찾기는 이것만 본다).
    // object의 최상위 필드 fields를 기록한다(RecordObject와 같다). fields가 비면 저장되는 모든
    // 필드다.
    Result<void> RecordFields(ObjectHandle object, Span<const Guid> fields) noexcept;
    static TransactionStep* OpenValueStep(Transaction& transaction) noexcept;
    // step에서 object의 기록을 찾는다(없으면 nullptr).
    static TransactionTarget* FindTarget(TransactionStep& step, ObjectHandle object) noexcept;
    // transaction의 단계를 방향 순서로 적용한다: redoSide == wantRedoSide인 값 대상만 적용하고
    // 쓰인 것의 방향을 뒤집는다. 구조 단계는 늘 적용한다(항목별 교환 상태 — 17.11절 ST4c3b 실패
    // 계약·c2 리뷰).
    Result<TransactionOutcome> Apply(Transaction& transaction, bool wantRedoSide) noexcept;
    // 거꾸로 쓸 단계를 고르는 계산이다(TransactionHistoryReverse.cpp).
    struct ReversalWork;
    // 계획하거나 거꾸로 쓸 수 있게 쉬고 있는지 본다(아니면 Busy 등).
    Result<void> CheckReversalEntry() const noexcept;
    // End다. 닫는 거래가 적용으로 되살리거나 없앤 객체를 Finalized에 싣는다.
    Result<void> EndApplied(uint64 id, Span<const ObjectHandle> revived,
                            Span<const ObjectHandle> removed, bool contentChanged) noexcept;
    // reload 때 없던 대상(needsRebind)의 필드 기록을 지금 형에 묶고, 맞지 않는 기록은 버린다. 버린
    // 수를 돌려준다. 일시 오류(할당 등)로 묶지 못한 필드가 있으면 표시를 남긴다 — 이번 적용은 그
    // 대상의 실패로 알려지고 다음 적용이 다시 해 본다.
    usize RebindRevived(TransactionTarget& target) noexcept;
    // 구조 단계가 뺄 항목의 객체를 table의 끝난 것에 더한다(StructuralStep::CollectDropped). 오류:
    // 할당 실패.
    Result<void> AddDroppedObjects(ObjectRemapTable& table) const noexcept;
    // 참조 기록의 handle을 다시 고정하고(null·기록부 구조 단계가 덮는 것·중복 제외) 예산 계수를
    // 서로 다른 handle 수로 다시 센다. 실패는 Warning이다.
    // 고정하지 못한 대상이 있으면 Warning을 남기고 처음 오류를 돌려준다.
    Result<void> PinReferences(const Transaction& transaction, TransactionField& field) noexcept;
    // 적용할 대상들의 참조 필드 지금 내용(교환 뒤 기록에 들어올 handle)을 out에 고정한다(적용
    // 동안의 다리 고정). 오류: 할당 실패(그때 아무것도 쓰지 않았다).
    Result<void> PinCurrentReferences(Transaction& transaction,
                                      Span<TransactionTarget* const> chosen,
                                      Array<RootRef<Object>>& out) noexcept;
    // 열린 편집 serial 목록이다(관찰자 Before에서 넣고 After·Cancelled에서 뺀다).
    void TrackEdit(uint64 serial, bool interactive) noexcept;
    void UntrackEdit(uint64 serial) noexcept;
    // 잠정 기록을 모두 철회한다(닫거나 취소할 때 남은 drag 기록).
    void DropProvisional(Transaction& transaction) noexcept;
    // 닫거나 취소한 Transaction의 떼어 둔 것을 되살린다 / 버린다.
    void RestoreRemoved() noexcept;
    void ReleaseRemoved() noexcept;
    // 닫기 직전 구독자를 등록 순으로 부른다(40.16절 1 — End 깊이 1, 확정 전).
    void NotifyClosing(uint64 id) noexcept;
    // 기록 없는 편집 구간을 닫는다(UnrecordedEditScope — 바뀐 것이 있었으면 NoteUnrecorded 한
    // 번).
    void EndUnrecorded() noexcept;
    // 다음 NoteUnrecorded의 통지에 실을 패키지를 더한다(이미 있으면 그대로, 할당 실패면 "모름").
    void AddUnrecordedPackage(AssetId package) noexcept;
    void Emit(TransactionEventKind kind, uint64 id, StringView title,
              Span<const ObjectHandle> revived = {}, Span<const ObjectHandle> removed = {},
              bool contentChanged = false, Span<const AssetId> packages = {},
              Span<const TransactionPackage> records = {}) noexcept;
    // object의 패키지를 표시한다(19.3절): transaction이 있으면 그 패키지의 첫 기록을 남기고(지금
    // dirty·저장 수), dirty를 켠다. 추적기가 없거나 추적하지 않는 객체면 아무것도 하지 않는다. 기록
    // 할당 실패는 Warning이고 dirty는 켠다(적용 뒤 처리가 그 패키지를 dirty로 둔다).
    void NotePackage(Transaction* transaction, ObjectHandle object) noexcept;
    // object의 저장되는 필드와 패키지 상태를 capture에 뜬다(CaptureObject·CaptureForRecord의 몸통 —
    // 진입 검사는 부르는 쪽이 한다).
    Result<void> CaptureInto(ObjectHandle object, ObjectCapture& capture) noexcept;
    // 기록하지 않은 변경이 package를 바꿨다. 이미 있는 기록이 그 패키지를 깨끗하다고 되돌리지
    // 못하게 한다(되돌린 상태에도 그 변경이 없는 디스크와 다르다 — 19.3절).
    void MarkRecordsDirty(AssetId package) noexcept;
    // transaction에 package의 기록이 있는지다.
    static bool HasPackage(const Transaction& transaction, AssetId package) noexcept;
    // 적용 전 fence 규칙이다: 기록마다 새 dirty를 두고 지금 값을 기록에 넣는다. previous에 바꾸기
    // 전 기록(되돌리기용 — 쓰기 전 실패)을 남긴다(확보돼 있어야 한다).
    // 적용 중이거나 추적기 콜백 안이다(기록부 연산 Busy).
    bool Reentered() const noexcept {
        return applying_ || trackerCalls_ > 0;
    }

    // 추적기 호출(깊이를 세어 콜백 안 재진입을 Busy로 막는다).
    bool TrackerPackageOf(ObjectHandle object, AssetId& package) noexcept;
    bool TrackerState(AssetId package, PackageDirtyState& state) noexcept;
    void TrackerSetDirty(AssetId package, bool dirty) noexcept;

    void ApplyPackageFence(Transaction& transaction, Array<TransactionPackage>& previous) noexcept;
    // 쓰기 전 실패로 적용을 멈추면 fence를 되돌린다(dirty와 기록).
    void RevertPackageFence(Transaction& transaction,
                            Span<const TransactionPackage> previous) noexcept;
    // 적용 뒤 처리다: object의 패키지를 dirty로 둔다(되쓰지 못함·기록 없음). warnUnrecorded면
    // 기록이 없을 때 Warning이다.
    void MarkAfterApply(Transaction& transaction, ObjectHandle object,
                        bool warnUnrecorded) noexcept;
    // 확정 기록 0건으로 버리는 Transaction의 패키지 dirty를 기록 때로 되돌린다(19.3절 빈
    // Transaction — 저장 수가 같고 기록 실패가 없을 때만).
    void RestorePackagesOnDiscard(const Transaction& transaction) noexcept;
    // 단계가 있고 그 모두가 효과 없는 Transaction인지다(뗀 단계·대상 없는 값 단계 — 19.5절).
    static bool HasNoEffect(const Transaction& transaction) noexcept;
    // 적용된 transactions_[at]을 빼기 전에 그 패키지 기록을 뒤의 적용된 Transaction 중 같은
    // 패키지를 기록한 첫 것에 넘긴다(그 기록의 wasDirty·saves를 앞 것으로 — 둘을 차례로 undo한 것과
    // 같게). 넘길 곳이 없으면 dirty를 그대로 둔다(사이의 기록 밖 변경을 모르므로 보수적으로).
    void HandOverPackages(usize at) noexcept;
    // 깊이 0에서 효과 없는 닫힌 Transaction을 뒤에서부터 뺀다(DetachSteps, 그리고 End·Cancel이
    // 깊이 0으로 돌아온 모든 경로 — 열린 동안 뗀 기록을 남기지 않는다)(적용된 것은 HandOverPackages
    // 뒤 장벽을 내리고, redo 목록의 것은 redo 수를 줄인다). 뺀 수를 낸다(통지는 부른 쪽이 한다).
    usize DropNoEffect() noexcept;
    TransactionAvailability Availability(bool undo) const noexcept;

    Allocator& allocator_;
    ObjectRegistry& registry_;
    ObjectAccessContext access_;
    EditObservers& observers_;
    TransactionLimits limits_;
    TransactionRecorder recorder_;
    bool started_ = false;
    // 오래된 것부터의 Transaction 목록이다. 끝의 undone_개는 되돌린 것(redo 목록), 열린
    // Transaction은 열린 동안 끝에 있다.
    Array<UniquePtr<Transaction>> transactions_;
    usize undone_ = 0;
    // 새 Transaction을 열 때 떼어 둔 redo 목록·예산 초과분과 그때의 장벽이다(닫힐 때 버리거나
    // 되살린다).
    Array<UniquePtr<Transaction>> removedRedo_;
    Array<UniquePtr<Transaction>> removedOld_;
    usize removedUndone_ = 0;
    Array<usize> savedBarriers_;
    // undo 장벽이다(적용된 Transaction 수 — 그보다 앞으로는 undo하지 않는다).
    Array<usize> barriers_;
    uint32 depth_ = 0;
    uint64 openId_ = 0;
    uint64 nextId_ = 1;
    // 취소된 id다(바깥 범위가 안쪽 Cancel 뒤 End를 불러도 아무것도 하지 않게).
    Array<uint64> canceledIds_;
    bool applying_ = false;
    uint64 recordFailures_ = 0;
    ErrorCode lastRecordError_ = ErrorCode::None;
    // 배타 상호작용이 서 있다(BeginExclusiveInteraction).
    bool exclusive_ = false;
    // 쉬게 되면 비운다(RequestReset).
    bool resetRequested_ = false;
    // 객체 교체 구간이 열렸다(BeginObjectReplace — 15.13절 2).
    bool replacing_ = false;
    // 구간 안에서 기록부가 바뀌었는지(RemapObjects)·남의 undo 적용을 보았는지다(닫을 때 통지).
    bool replaceChanged_ = false;
    bool replaceSawApply_ = false;
    // 기록 Spawn 준비 구간이 열렸는지(BeginSpawnPrepare — 40장 40.15절 3)와 그 안에 값 편집이
    // 있었는지다(닫을 때 Busy).
    bool preparing_ = false;
    bool prepareViolated_ = false;
    // 열린 Transaction이 붙잡혔는지(HoldOpen)와 그동안 End·Cancel을 거절했는지다.
    bool held_ = false;
    bool holdRefused_ = false;
    // RemapObjects를 부른 수다(TransactionStep::remapPass).
    uint64 remapPass_ = 0;
    // 마지막 적용이 문서 내용을 바꿨는지다(값 객체를 썼거나 내용 구조 단계가 바꿈 — 18.7절).
    bool contentApplied_ = false;
    // ReserveStructural이 만들어 둔 단계 칸이다(RecordStructural이 뒤에서부터 쓴다).
    Array<SharedPtr<TransactionStep>> reservedSteps_;
    // 마지막 적용에서 구조 단계가 되살린·없앤 객체다(통지 목록 — 발행 전에 지역 목록으로 옮긴다).
    Array<ObjectHandle> revived_;
    Array<ObjectHandle> removed_;
    // 기록부 자신의 적용에서 OnUndoApplied로 받은 객체별 결과다(대상 순서).
    Array<EditObjectResult> appliedResults_;
    bool appliedReceived_ = false;
    // 열린 편집의 serial이다(구조 진입 Busy 판정 — 17.11절 ST4c3b).
    uint64 openEdits_[MaxNestedEdits] = {};
    // 열린 편집이 InteractiveEdit의 것인지다(openEdits_와 같은 순서 — 명령 진입의 끌기 예외).
    bool openInteractive_[MaxNestedEdits] = {};
    usize openEditCount_ = 0;
    // 패키지 dirty 추적기(19.3절)와 다음 Unrecorded 통지의 패키지다(MarkPackages가 모은다 —
    // 할당 실패면 unrecordedUnknown_로 "모름" 통지).
    PackageDirtyTracker* tracker_ = nullptr;
    RetainedBulkQuery retainedBulk_;
    uint64 appliedCount_ = 0;
    Array<AssetId> unrecordedPackages_;
    bool unrecordedUnknown_ = false;
    Array<TransactionListener*> listeners_;
    uint32 emitting_ = 0;
    // StepRecorded 통지 깊이다(통지 동안 Begin·End·Cancel·구조 진입이 Busy — 18.7절).
    uint32 recordNotifying_ = 0;
    // 추적기 콜백 깊이다(콜백 안의 기록부 연산은 Busy — 19.3절).
    uint32 trackerCalls_ = 0;
    bool listenerRemoved_ = false;
    // 닫기 직전 구독자와 통지 중인지·통지 중 제거가 있었는지다(40.16절 1 — 통지 동안 같은
    // Transaction의 End(깊이 1)·Cancel은 Busy).
    Array<ClosingEntry> closingListeners_;
    bool closing_ = false;
    bool closingRemoved_ = false;
    // 기록 없는 편집 구간이 열렸는지와 그 안에서 바뀐 것(Transaction 밖 편집·NoteUnrecorded)이
    // 있었는지다(40.17절 2 — 닫을 때 Unrecorded 통지 하나).
    bool unrecorded_ = false;
    bool unrecordedTouched_ = false;
};

} // namespace rocks::editor
