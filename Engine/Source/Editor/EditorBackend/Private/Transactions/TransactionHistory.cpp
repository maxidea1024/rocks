#include <EditorBackend/EditorBackendLog.h>
#include <EditorBackend/Transactions/TransactionHistory.h>
#include <EditorBackend/Transactions/TransactionToken.h>

#include <Core/Algorithms.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Object/ObjectRegistry.h>
#include <Platform/Fatal.h>

#include "TransactionCapture.h"

namespace rocks::editor {

namespace {

// Outer 사슬 길이를 셀 때의 상한이다(깨진 사슬 방어 — 넘으면 이 값으로 센다).
constexpr uint32 MaxOuterDepth = 1024;

// 값 단계 대상의 적용 순서 열쇠다(15.4절 대상 순서).
struct TargetOrder {
    uint32 depth = 0;
    uint32 index = 0;
};

// target의 지금 필드 기록을 네 배열 자리에 처음부터 다시 쓰고 그 view를 담은 적용 대상을 돌려준다.
// 자리는 줄기 전 필드 수만큼 있다(기록을 버린 뒤 부른다 — RebindRevived).
UndoTarget RefillTarget(TransactionTarget& target, Guid* fields, DetachedValue** values,
                        Guid* referenceFields, UndoReferenceValue** references) noexcept {
    usize valueCount = 0;
    usize referenceCount = 0;
    for (TransactionField& field : target.fields) {
        if (field.reference.Get() != nullptr) {
            referenceFields[referenceCount] = field.field;
            references[referenceCount++] = field.reference.Get();
        } else {
            fields[valueCount] = field.field;
            values[valueCount++] = field.box.Get();
        }
    }

    return UndoTarget{target.object, Span<const Guid>(fields, valueCount),
                      Span<DetachedValue* const>(values, valueCount),
                      Span<const Guid>(referenceFields, referenceCount),
                      Span<UndoReferenceValue* const>(references, referenceCount)};
}

// object의 Outer 사슬 길이다(Outer 없음이면 0, 읽지 못하면 그때까지).
uint32 OuterDepth(const ObjectRegistry& registry, const ObjectAccessContext& access,
                  ObjectHandle object) noexcept {
    uint32 depth = 0;
    ObjectHandle current = object;
    while (depth < MaxOuterDepth) {
        auto outer = registry.GetOuter(access, current);
        if (!outer || outer.Value().IsNull()) {
            break;
        }

        current = outer.Value();
        ++depth;
    }

    return depth;
}

bool HasId(const Array<uint64>& ids, uint64 id) noexcept {
    for (const uint64 value : ids) {
        if (value == id) {
            return true;
        }
    }

    return false;
}

bool IsWritten(const EditObjectResult& result) noexcept {
    return result.write != EditWriteState::NotWritten && !result.cancelled;
}

// target에서 pred가 참인 필드를 뺀다(상자는 함께 해제된다). 뺀 수를 돌려준다.
template <class Pred>
usize RemoveFields(TransactionTarget& target, Pred&& pred) noexcept {
    usize removed = 0;
    for (usize index = target.fields.Size(); index > 0; --index) {
        if (pred(target.fields[index - 1])) {
            (void)target.fields.TryRemoveAt(index - 1, 1);
            ++removed;
        }
    }

    return removed;
}

// 빈 대상을 step에서 뺀다.
void RemoveEmptyTargets(TransactionStep& step) noexcept {
    for (usize index = step.targets.Size(); index > 0; --index) {
        if (step.targets[index - 1]->fields.IsEmpty()) {
            (void)step.targets.TryRemoveAt(index - 1, 1);
        }
    }
}

// objects의 기록을 step에서 뺀다. 상자와 고정도 함께 놓인다.
void RemoveTargets(TransactionStep& step, Span<const ObjectHandle> objects) noexcept {
    for (usize index = step.targets.Size(); index > 0; --index) {
        for (const ObjectHandle object : objects) {
            if (step.targets[index - 1]->object == object) {
                (void)step.targets.TryRemoveAt(index - 1, 1);
                break;
            }
        }
    }
}

// 구조 진입 확보가 단계 수 위에 더 잡는 단계 자리다(진입 사이 hook 편집이 열 수 있는 값 단계 하나).
constexpr usize ReservedHookSlots = 1;

// transactions 중 구조 단계가 있는 것이 있는지다(버릴 때 기록부 전체를 다시 고정할지).
bool HasStructuralIn(const Array<UniquePtr<Transaction>>& transactions) noexcept {
    for (const UniquePtr<Transaction>& transaction : transactions) {
        if (transaction->HasStructural()) {
            return true;
        }
    }

    return false;
}

// 참조 기록 둘이 같은 handle 목록을 담는지다(끊기 뒤 hook 변경 감지 — 할당 실패면 같다고 본다).
bool SameHandles(Allocator& allocator, const UndoReferenceValue& left,
                 const UndoReferenceValue& right) noexcept {
    Array<ObjectHandle> first(allocator);
    Array<ObjectHandle> second(allocator);
    if (!left.AppendHandles(first) || !right.AppendHandles(second)) {
        return true;
    }

    if (first.Size() != second.Size()) {
        return false;
    }

    for (usize index = 0; index < first.Size(); ++index) {
        if (!(first[index] == second[index])) {
            return false;
        }
    }

    return true;
}

void Merge(EditOutcome& total, const EditOutcome& step) noexcept {
    total.written += step.written;
    total.partial += step.partial;
    total.failed += step.failed;
    total.unchanged += step.unchanged;
    if (total.firstError == ErrorCode::None) {
        total.firstError = step.firstError;
    }
}

} // namespace

// --- CutReceipt ---

CutReceipt::CutReceipt(Allocator& allocator) noexcept
    : entries_(allocator), spares_(allocator), cutStates_(allocator) {
}

// --- TransactionHistory ---

TransactionHistory::TransactionHistory(Allocator& allocator, ObjectRegistry& registry,
                                       const ObjectAccessContext& access, EditObservers& observers,
                                       TransactionLimits limits) noexcept
    : allocator_(allocator), registry_(registry), access_(access), observers_(observers),
      limits_(limits), recorder_(*this), transactions_(allocator), removedRedo_(allocator),
      removedOld_(allocator), savedBarriers_(allocator), barriers_(allocator),
      canceledIds_(allocator), reservedSteps_(allocator), revived_(allocator), removed_(allocator),
      appliedResults_(allocator), unrecordedPackages_(allocator), listeners_(allocator),
      closingListeners_(allocator) {
}

TransactionHistory::~TransactionHistory() noexcept {
    // 남은 구간 객체가 나중에 놓이면 부서진 기록부에 닿는다(40장 40.17절 2, 개정 36).
    if (unrecorded_) {
        platform::Fatal("Transaction history ended while an unrecorded edit scope was still open");
    }

    if (started_) {
        observers_.Remove(recorder_);
    }
}

Result<void> TransactionHistory::Start() noexcept {
    if (started_) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (auto added = observers_.Add(recorder_); !added) {
        return added;
    }

    started_ = true;
    return Result<void>::Success();
}

Transaction* TransactionHistory::Open() noexcept {
    return depth_ > 0 ? transactions_[transactions_.Size() - 1].Get() : nullptr;
}

TransactionStep* TransactionHistory::OpenValueStep(Transaction& transaction) noexcept {
    if (transaction.steps_.IsEmpty()) {
        return nullptr;
    }

    // 함께 쥔 단계에는 새 기록을 더하지 않는다(원래 거래의 것이다 — 15.16절).
    const TransactionStepLink& last = transaction.steps_[transaction.steps_.Size() - 1];
    return last->IsStructural() || last.reversed ? nullptr : last.Get();
}

TransactionTarget* TransactionHistory::FindTarget(TransactionStep& step,
                                                  ObjectHandle object) noexcept {
    for (const UniquePtr<TransactionTarget>& target : step.targets) {
        if (target->object == object) {
            return target.Get();
        }
    }

    return nullptr;
}

Result<void> TransactionHistory::CheckStructuralEntry() const noexcept {
    // 적용 중이면 Transaction이 없어도 막는다(적용 도중 진입이 기록 없이 World를 바꾸지 않게 —
    // 18.7절). 기록 통지 중이면 진입점이 아직 돌아가지 않았다(18.7절 StepRecorded).
    if (Reentered() || registry_.IsApplyingUndo() || recordNotifying_ > 0 || exclusive_ ||
        replacing_ || preparing_) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    if (depth_ == 0) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    // 열린 편집 중이면 봉인이 잠정 기록을 가른다(17.11절 ST4c3b).
    if (openEditCount_ != 0) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    return registry_.CheckEditEntry(access_);
}

Result<void> TransactionHistory::CheckCommandEntry(bool allowInteractive,
                                                   bool allowExclusive) const noexcept {
    if (auto entered = registry_.CheckEditEntry(access_, allowInteractive); !entered) {
        return entered;
    }

    if (Reentered() || registry_.IsApplyingUndo() || recordNotifying_ > 0 || replacing_ ||
        preparing_ || (exclusive_ && !allowExclusive)) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    for (usize index = 0; index < openEditCount_; ++index) {
        if (!allowInteractive || !openInteractive_[index]) {
            return Result<void>::Failure(ErrorCode::Busy);
        }
    }

    return Result<void>::Success();
}

Result<void> TransactionHistory::BeginExclusiveInteraction() noexcept {
    if (exclusive_) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    exclusive_ = true;
    return Result<void>::Success();
}

void TransactionHistory::EndExclusiveInteraction() noexcept {
    exclusive_ = false;
}

Result<void> TransactionHistory::ReserveStructural(usize steps) noexcept {
    if (steps == 0) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (auto entered = CheckStructuralEntry(); !entered) {
        return entered;
    }

    // 단계 칸은 확보 풀에 쌓는다(중첩 진입이 먼저 써도 바깥 몫이 남는다).
    if (auto room = reservedSteps_.TryReserve(reservedSteps_.Size() + steps); !room) {
        return room;
    }

    // 실패하면 이번에 넣은 칸을 돌려놓는다(아무것도 바꾸지 않는다 — 남은 칸이 진입 검사를 건너뛰게
    // 하지 않게, 17.11절 c2 재검토 하 2).
    const usize before = reservedSteps_.Size();
    Result<void> reserved = Result<void>::Success();
    for (usize index = 0; reserved && index < steps; ++index) {
        auto made = SharedPtr<TransactionStep>::TryMake(allocator_, allocator_);
        reserved = made ? reservedSteps_.TryPushBack(Move(made.Value()))
                        : Result<void>::Failure(made.Error());
    }

    if (reserved) {
        Transaction& transaction = *Open();
        reserved =
            transaction.steps_.TryReserve(transaction.steps_.Size() + steps + ReservedHookSlots);
    }

    if (!reserved) {
        CancelReservation(reservedSteps_.Size() - before);
    }

    return reserved;
}

void TransactionHistory::CancelReservation(usize steps) noexcept {
    const usize dropped = steps < reservedSteps_.Size() ? steps : reservedSteps_.Size();
    (void)reservedSteps_.TryRemoveAt(reservedSteps_.Size() - dropped, dropped);
}

Result<void> TransactionHistory::RecordStructural(UniquePtr<StructuralStep>& step) noexcept {
    if (step.Get() == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 확보한 진입은 진입 검사를 다시 하지 않는다(그 사이 hook이 연 InteractiveEdit 등이 이미 바꾼
    // World의 기록을 막지 않게 — 17.11절 c2 재검토). 열린 Transaction은 있어야 한다.
    if (reservedSteps_.IsEmpty()) {
        if (auto entered = CheckStructuralEntry(); !entered) {
            return entered;
        }
    } else if (Reentered() || recordNotifying_ > 0 || preparing_) {
        // 준비 구간 안이면 확보한 자리는 바깥 Spawn의 것이다(40장 40.15절 3).
        return Result<void>::Failure(ErrorCode::Busy);
    } else if (depth_ == 0) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    Transaction& transaction = *Open();
    SharedPtr<TransactionStep> slot;
    if (!reservedSteps_.IsEmpty()) {
        auto popped = reservedSteps_.TryPopBack();
        slot = popped ? Move(popped.Value()) : SharedPtr<TransactionStep>();
    }

    if (slot.Get() == nullptr) {
        auto made = SharedPtr<TransactionStep>::TryMake(allocator_, allocator_);
        if (!made) {
            return Result<void>::Failure(made.Error());
        }

        slot = Move(made.Value());
    }

    // 확보한 자리면 할당하지 않는다(중첩 진입이 자리를 먼저 썼으면 늘린다).
    if (auto reserved = transaction.steps_.TryReserve(transaction.steps_.Size() + 1); !reserved) {
        (void)reservedSteps_.TryPushBack(Move(slot));
        return reserved;
    }

    slot->structural = Move(step);
    StructuralStep& added = *slot->structural;
    (void)transaction.steps_.TryPushBack(Move(slot));
    // 기록부 전체에서 덮인 고정을 놓아야 회수가 된다(17.11절 c2 리뷰). 객체를 건드리지 않는
    // 단계(선택)는 덮개가 없다 — 기록부 전체를 훑지 않는다(18.7절).
    if (added.TouchesObjects()) {
        ReleaseCoveredPins(added);
    }

    added.Finish();
    // 바꾼 패키지를 기록하고 dirty로 둔다(19.3절 — World를 바꾼 뒤지만 dirty는 기록부만 켜므로 지금
    // 상태가 이 Transaction의 첫 표시 전 값이다).
    if (added.ChangesContent() && tracker_ != nullptr) {
        struct Noter final : PackageAnchorVisitor {
            Noter(TransactionHistory& owner, Transaction& open) noexcept
                : history(owner), transaction(open) {
            }

            void Visit(ObjectHandle anchor) noexcept override {
                history.NotePackage(&transaction, anchor);
            }

            TransactionHistory& history;
            Transaction& transaction;
        };

        Noter noter(*this, transaction);
        added.VisitPackageAnchors(noter);
    }

    // World는 이미 바뀌었다 — Transaction이 끝나기 전에 문서 revision이 오르게 알린다(18.7절).
    // 진입점이 돌아가기 전이므로 통지 동안 Begin·End·Cancel·구조 진입은 Busy다(구독자가 방금 한
    // 변경을 되돌려 진입점이 거짓 성공을 내지 않게).
    if (added.ChangesContent()) {
        ++recordNotifying_;
        Emit(TransactionEventKind::StepRecorded, transaction.Id(), transaction.Title(), {}, {},
             true, {}, transaction.packages_.View());
        --recordNotifying_;
    }

    return Result<void>::Success();
}

StructuralStep* TransactionHistory::LastOpenStep() const noexcept {
    if (depth_ == 0 || transactions_.IsEmpty()) {
        return nullptr;
    }

    const Transaction& transaction = *transactions_[transactions_.Size() - 1];
    if (transaction.steps_.IsEmpty()) {
        return nullptr;
    }

    const TransactionStepLink& last = transaction.steps_[transaction.steps_.Size() - 1];
    return last->IsStructural() && !last.reversed ? last->structural.Get() : nullptr;
}

void TransactionHistory::NoteUnrecorded() noexcept {
    // 기록 없는 편집 구간 안이면 닫을 때 한 번으로 모은다(40.17절 2).
    if (unrecorded_) {
        unrecordedTouched_ = true;
        return;
    }

    // 모은 패키지가 없거나 모으지 못했으면 "모름"(빈 목록)이다.
    const Array<AssetId> packages = Move(unrecordedPackages_);
    const bool unknown = unrecordedUnknown_;
    unrecordedUnknown_ = false;
    Emit(TransactionEventKind::Unrecorded, 0, {}, {}, {}, true,
         unknown ? Span<const AssetId>() : packages.View());
}

void TransactionHistory::NoteReplaced(AssetId package) noexcept {
    AddUnrecordedPackage(package);
    NoteUnrecorded();
}

void TransactionHistory::AddUnrecordedPackage(AssetId package) noexcept {
    for (const AssetId& existing : unrecordedPackages_) {
        if (existing == package) {
            return;
        }
    }

    if (!unrecordedPackages_.TryPushBack(package)) {
        unrecordedUnknown_ = true;
    }
}

bool TransactionHistory::TrackerPackageOf(ObjectHandle object, AssetId& package) noexcept {
    ++trackerCalls_;
    const bool found = tracker_->PackageOf(object, package);
    --trackerCalls_;
    return found;
}

bool TransactionHistory::TrackerState(AssetId package, PackageDirtyState& state) noexcept {
    ++trackerCalls_;
    const bool open = tracker_->State(package, state);
    --trackerCalls_;
    return open;
}

void TransactionHistory::TrackerSetDirty(AssetId package, bool dirty) noexcept {
    ++trackerCalls_;
    tracker_->SetDirty(package, dirty);
    --trackerCalls_;
}

Result<void> TransactionHistory::AppendCreated(Array<ObjectHandle>& out) const noexcept {
    if (depth_ == 0) {
        return Result<void>::Success();
    }

    const Transaction& open = *transactions_[transactions_.Size() - 1];
    for (const TransactionStepLink& step : open.steps_) {
        if (!step->IsStructural()) {
            continue;
        }

        if (auto added = out.TryAppend(step->structural->CreatedObjects()); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

bool TransactionHistory::FindPackageState(ObjectHandle object, PackageDirtyState& state) noexcept {
    AssetId package;
    return tracker_ != nullptr && TrackerPackageOf(object, package) && TrackerState(package, state);
}

void TransactionHistory::MarkPackages(Span<const ObjectHandle> objects) noexcept {
    // 열린 Transaction 안의 기록 밖 변경이다 — 그 Transaction을 버려도 dirty를 되돌리지 않고
    // 적용 fence가 dirty로 둔다(19.3절).
    if (Transaction* open = Open(); open != nullptr && !objects.IsEmpty()) {
        open->outsideChange_ = true;
    }

    if (tracker_ == nullptr) {
        return;
    }

    for (const ObjectHandle object : objects) {
        AssetId package;
        if (!TrackerPackageOf(object, package)) {
            continue;
        }

        TrackerSetDirty(package, true);
        MarkRecordsDirty(package);
        AddUnrecordedPackage(package);
    }
}

void TransactionHistory::MarkStepPackages(const StructuralStep& step) noexcept {
    if (tracker_ == nullptr) {
        return;
    }

    struct Marker final : PackageAnchorVisitor {
        explicit Marker(TransactionHistory& owner) noexcept : history(owner) {
        }

        void Visit(ObjectHandle anchor) noexcept override {
            const ObjectHandle one[] = {anchor};
            history.MarkPackages(one);
        }

        TransactionHistory& history;
    };

    Marker marker(*this);
    step.VisitPackageAnchors(marker);
}

void TransactionHistory::NotePackage(Transaction* transaction, ObjectHandle object) noexcept {
    if (tracker_ == nullptr) {
        return;
    }

    AssetId package;
    if (!TrackerPackageOf(object, package)) {
        return;
    }

    if (transaction != nullptr && !HasPackage(*transaction, package)) {
        PackageDirtyState state;
        if (TrackerState(package, state)) {
            if (auto pushed = transaction->packages_.TryPushBack(
                    TransactionPackage{package, state.dirty || state.unsaved, state.saves});
                !pushed) {
                transaction->packagesLost_ = true;
                Log::Warning(LogEditorBackend,
                             "Transaction '{Title}' could not record a package for dirty tracking "
                             "({Error}); the package stays dirty after undo",
                             transaction->Title(), ErrorCodeName(pushed.Error()));
            }
        }
    }

    TrackerSetDirty(package, true);
    if (transaction == nullptr) {
        MarkRecordsDirty(package);
    }
}

void TransactionHistory::MarkRecordsDirty(AssetId package) noexcept {
    const Array<UniquePtr<Transaction>>* lists[] = {&transactions_, &removedOld_, &removedRedo_};
    for (const Array<UniquePtr<Transaction>>* list : lists) {
        for (const UniquePtr<Transaction>& transaction : *list) {
            if (!transaction) {
                continue;
            }

            for (TransactionPackage& record : transaction->packages_) {
                record.wasDirty = record.wasDirty || record.package == package;
            }
        }
    }
}

bool TransactionHistory::HasPackage(const Transaction& transaction, AssetId package) noexcept {
    for (const TransactionPackage& record : transaction.packages_) {
        if (record.package == package) {
            return true;
        }
    }

    return false;
}

bool TransactionHistory::PackageRange(AssetId package, uint64& oldest,
                                      uint64& newest) const noexcept {
    bool found = false;
    const Array<UniquePtr<Transaction>>* lists[] = {&transactions_, &removedOld_, &removedRedo_};
    for (const Array<UniquePtr<Transaction>>* list : lists) {
        for (const UniquePtr<Transaction>& transaction : *list) {
            if (!transaction ||
                (!transaction->packagesLost_ && !HasPackage(*transaction, package))) {
                continue;
            }

            const uint64 id = transaction->Id();
            oldest = math::Min(found ? oldest : id, transaction->oldestSource_);
            newest = found ? math::Max(newest, id) : id;
            found = true;
        }
    }

    return found;
}

void TransactionHistory::ApplyPackageFence(Transaction& transaction,
                                           Array<TransactionPackage>& previous) noexcept {
    previous.Clear();
    if (tracker_ == nullptr) {
        return;
    }

    for (TransactionPackage& record : transaction.packages_) {
        PackageDirtyState state;
        if (!TrackerState(record.package, state)) {
            continue;
        }

        (void)previous.TryPushBack(record);
        // UE FTransaction::Apply(bFlip): 기록 뒤 저장했으면 되돌린 상태는 디스크와 다르다. 기록하지
        // 못한 변경(incomplete·기록 밖 변경)이 있으면 되돌려도 디스크와 다를 수 있다.
        TrackerSetDirty(record.package, record.wasDirty || record.saves != state.saves ||
                                            transaction.incomplete_ || transaction.outsideChange_);
        record.wasDirty = state.dirty || state.unsaved;
        record.saves = state.saves;
    }
}

void TransactionHistory::RevertPackageFence(Transaction& transaction,
                                            Span<const TransactionPackage> previous) noexcept {
    if (tracker_ == nullptr) {
        return;
    }

    for (const TransactionPackage& old : previous) {
        for (TransactionPackage& record : transaction.packages_) {
            if (record.package == old.package) {
                // 맞바꾼 지금 값이 적용 전 dirty다.
                TrackerSetDirty(record.package, record.wasDirty);
                record = old;
            }
        }
    }
}

void TransactionHistory::MarkAfterApply(Transaction& transaction, ObjectHandle object,
                                        bool warnUnrecorded) noexcept {
    if (tracker_ == nullptr) {
        return;
    }

    AssetId package;
    if (!TrackerPackageOf(object, package)) {
        return;
    }

    if (warnUnrecorded) {
        if (HasPackage(transaction, package)) {
            return;
        }

        Log::Warning(LogEditorBackend,
                     "Object #{Slot} was rewritten by transaction '{Title}' without a package "
                     "record; its package is marked dirty",
                     object.slot, transaction.Title());
    }

    TrackerSetDirty(package, true);
}

void TransactionHistory::RestorePackagesOnDiscard(const Transaction& transaction) noexcept {
    if (tracker_ == nullptr || transaction.incomplete_ || transaction.outsideChange_) {
        return;
    }

    for (const TransactionPackage& record : transaction.packages_) {
        PackageDirtyState state;
        if (TrackerState(record.package, state) && state.saves == record.saves) {
            TrackerSetDirty(record.package, record.wasDirty);
        }
    }
}

bool TransactionHistory::HasNoEffect(const Transaction& transaction) noexcept {
    if (transaction.steps_.IsEmpty()) {
        return false;
    }

    for (const TransactionStepLink& step : transaction.steps_) {
        if (step->IsStructural() ? step->structural->HasEffect() : !step->targets.IsEmpty()) {
            return false;
        }
    }

    return true;
}

void TransactionHistory::HandOverPackages(usize at) noexcept {
    const Transaction& removed = *transactions_[at];
    const usize applied = transactions_.Size() - undone_;
    const bool unsure = removed.incomplete_ || removed.outsideChange_;
    for (const TransactionPackage& record : removed.packages_) {
        for (usize next = at + 1; next < applied; ++next) {
            Transaction& later = *transactions_[next];
            TransactionPackage* match = nullptr;
            for (TransactionPackage& each : later.packages_) {
                match = each.package == record.package ? &each : match;
            }

            if (match == nullptr) {
                continue;
            }

            match->wasDirty = record.wasDirty;
            match->saves = record.saves;
            // 앞 것이 되돌리지 못한 변경을 남겼으면 뒤 것의 undo도 dirty를 지우지 않는다.
            later.outsideChange_ = later.outsideChange_ || unsure;
            break;
        }
    }
}

void TransactionHistory::RefreshAllPins() noexcept {
    for (UniquePtr<Transaction>& transaction : transactions_) {
        for (TransactionStepLink& step : transaction->steps_) {
            if (step->IsStructural()) {
                step->structural->RefreshPins(*this);
                continue;
            }

            for (const UniquePtr<TransactionTarget>& target : step->targets) {
                for (TransactionField& field : target->fields) {
                    if (field.reference.Get() != nullptr) {
                        (void)PinReferences(*transaction, field);
                    }
                }
            }
        }
    }
}

bool TransactionHistory::IsCovered(ObjectHandle handle) const noexcept {
    auto covers = [handle](const Array<UniquePtr<Transaction>>& transactions) noexcept {
        for (const UniquePtr<Transaction>& transaction : transactions) {
            for (const TransactionStepLink& step : transaction->steps_) {
                if (step->IsStructural() && step->structural->Covers(handle)) {
                    return true;
                }
            }
        }

        return false;
    };

    return covers(transactions_) || covers(removedRedo_) || covers(removedOld_);
}

Result<void> TransactionHistory::PinReferences(const Transaction& transaction,
                                               TransactionField& field) noexcept {
    field.pins.Clear();
    if (field.reference.Get() == nullptr) {
        return Result<void>::Success();
    }

    Array<ObjectHandle> handles(allocator_);
    Result<void> pinned = field.reference->AppendHandles(handles);
    if (pinned) {
        algo::Sort(handles.View(), &ObjectHandleLess);
        pinned = field.pins.TryReserve(handles.Size());
    }

    usize failed = 0;
    ErrorCode firstError = pinned ? ErrorCode::None : pinned.Error();
    for (usize index = 0; pinned && index < handles.Size(); ++index) {
        const ObjectHandle handle = handles[index];
        if (handle.IsNull() || (index > 0 && handles[index - 1] == handle) || IsCovered(handle)) {
            continue;
        }

        auto pin = registry_.TryPin<Object>(access_, handle);
        if (!pin) {
            ++failed;
            firstError = firstError == ErrorCode::None ? pin.Error() : firstError;
            continue;
        }

        (void)field.pins.TryPushBack(Move(pin.Value()));
    }

    // 예산 계수는 지금 기록이 담은 서로 다른 handle 수다(적용 뒤 반대쪽으로 바뀌면 다시 센다 —
    // 할당 실패면 앞 계수를 둔다).
    if (pinned) {
        usize distinct = 0;
        for (usize index = 0; index < handles.Size(); ++index) {
            if (!handles[index].IsNull() &&
                (index == 0 || !(handles[index - 1] == handles[index]))) {
                ++distinct;
            }
        }

        field.weight = distinct > 1 ? distinct : 1;
    }

    if (!pinned || failed != 0) {
        // 고정하지 못한 대상은 회수될 수 있다 — 그때 적용이 그 객체의 실패로 알린다.
        Log::Warning(LogEditorBackend,
                     "Transaction '{Title}' could not keep {Count} referenced object(s) of a "
                     "reference record alive ({Error}); undoing it may fail for that object",
                     transaction.Title(), pinned ? failed : handles.Size(),
                     ErrorCodeName(firstError));
        return Result<void>::Failure(firstError);
    }

    return Result<void>::Success();
}

void TransactionHistory::ReleaseCoveredPins(StructuralStep& step) noexcept {
    auto release = [&step](Array<UniquePtr<Transaction>>& transactions) noexcept {
        for (UniquePtr<Transaction>& transaction : transactions) {
            for (TransactionStepLink& each : transaction->steps_) {
                if (each->IsStructural()) {
                    if (each->structural.Get() != &step) {
                        each->structural->ReleaseCoveredPins(step);
                        step.ReleaseCoveredPins(*each->structural);
                    }

                    continue;
                }

                for (const UniquePtr<TransactionTarget>& target : each->targets) {
                    for (TransactionField& field : target->fields) {
                        for (usize index = field.pins.Size(); index > 0; --index) {
                            if (step.Covers(field.pins[index - 1].Handle())) {
                                (void)field.pins.TryRemoveAtSwap(index - 1, 1);
                            }
                        }
                    }
                }
            }
        }
    };

    release(transactions_);
    release(removedRedo_);
    release(removedOld_);
}

namespace {

// owner 하나의 끊기 판정이다(UndoReferenceValue::ReplaceTargets의 replace 문맥).
struct CutMatch {
    Span<const ObjectHandle> targets{};
    // from 오름차순의 짝이다.
    Span<const ObjectReplacement> pairs{};
    ObjectHandle owner{};
    TransactionHistory::EdgeFilter edge = nullptr;
    void* user = nullptr;
    // null로 바꾼 수다.
    usize nulled = 0;
};

const ObjectReplacement* FindPair(Span<const ObjectReplacement> pairs,
                                  ObjectHandle handle) noexcept {
    usize low = 0;
    usize high = pairs.Size();
    while (low < high) {
        const usize middle = low + (high - low) / 2;
        if (ObjectHandleLess(pairs[middle].from, handle)) {
            low = middle + 1;
        } else {
            high = middle;
        }
    }

    return low < pairs.Size() && pairs[low].from == handle ? &pairs[low] : nullptr;
}

// 정렬된 대상 집합에 handle이 있고 간선 거르기가 받으면 짝으로 바꾼다. 짝이 없으면 끊는다(null로
// 바꾼다).
ObjectHandle CutInTargets(void* user, ObjectHandle handle) noexcept {
    auto& match = *static_cast<CutMatch*>(user);
    const bool cut =
        algo::BinarySearch(match.targets, handle, &ObjectHandleLess) != algo::NotFound &&
        (match.edge == nullptr || match.edge(match.user, match.owner, handle));
    if (!cut) {
        return handle;
    }

    if (const ObjectReplacement* pair = FindPair(match.pairs, handle)) {
        return pair->to;
    }

    ++match.nulled;
    return ObjectHandle{};
}

} // namespace

Result<usize>
TransactionHistory::CutStrongReferences(Span<const ObjectHandle> targets, ReferrerFilter filter,
                                        EdgeFilter edge, void* user, CutReceipt* receipt,
                                        Span<const ObjectReplacement> pairs) noexcept {
    if (auto entered = CheckStructuralEntry(); !entered) {
        return Result<usize>::Failure(entered.Error());
    }

    if (receipt != nullptr && receipt->Count() != 0) {
        return Result<usize>::Failure(ErrorCode::InvalidArgument);
    }

    Array<StrongReferenceField> found(allocator_);
    if (auto collected = CollectStrongReferrers(registry_, access_, targets, found); !collected) {
        return Result<usize>::Failure(collected.Error());
    }

    // 거른 항목만 앞으로 모은다(owner마다 연속인 순서는 그대로). 끊을 수 없는 모양이 하나라도
    // 남으면 아무것도 쓰지 않는다(끊지 못한 참조를 남긴 채 지우지 않는다).
    usize kept = 0;
    for (usize index = 0; index < found.Size(); ++index) {
        if (filter != nullptr && !filter(user, found[index])) {
            continue;
        }

        if (found[index].shape == UndoReferenceShape::None) {
            Log::Warning(
                LogEditorBackend,
                "Object #{Slot} holds {Count} strong reference(s) to a deleted object in a "
                "shape that cannot be recorded for undo; the delete is refused",
                found[index].owner.slot, found[index].edgeCount);
            return Result<usize>::Failure(ErrorCode::Unsupported);
        }

        found[kept++] = found[index];
    }

    (void)found.TryResize(kept);
    if (kept == 0) {
        return Result<usize>::Success(0);
    }

    Array<ObjectHandle> sorted(allocator_);
    Array<ObjectReplacement> sortedPairs(allocator_);
    Result<void> ready = sorted.TryAppend(targets);
    if (ready) {
        algo::Sort(sorted.View(), &ObjectHandleLess);
        ready = sortedPairs.TryAppend(pairs);
    }

    if (ready) {
        algo::Sort(sortedPairs.View(),
                   [](const ObjectReplacement& left, const ObjectReplacement& right) noexcept {
                       return ObjectHandleLess(left.from, right.from);
                   });
        for (usize index = 1; index < sortedPairs.Size(); ++index) {
            if (sortedPairs[index - 1].from == sortedPairs[index].from) {
                return Result<usize>::Failure(ErrorCode::InvalidArgument);
            }
        }
    }

    // owner 구간(found 안 begin부터)과 그 기록 자리(records 안 [recordBegin, recordBegin +
    // count))다. 새 대상·새 값 단계는 미리 만들어 두고 쓰인 뒤에 넣는다 — 쓰인 끊기를 기록하지
    // 못하는 일이 없도록 모든 할당을 적용 전에 한다.
    struct CutOwner {
        usize begin = 0;
        usize recordBegin = 0;
        usize count = 0;
        TransactionTarget* target = nullptr;
        UniquePtr<TransactionTarget> created;
    };

    Transaction& transaction = *Open();
    TransactionStep* step = OpenValueStep(transaction);
    SharedPtr<TransactionStep> newStep;
    Array<CutOwner> owners(allocator_);
    Array<UniquePtr<UndoReferenceValue>> records(allocator_);
    Array<Guid> referenceFields(allocator_);
    Array<UndoReferenceValue*> references(allocator_);
    Array<uint32> nulled(allocator_);
    Array<UndoTarget> undoTargets(allocator_);
    Array<RootRef<Object>> bridge(allocator_);
    Array<usize> reverted(allocator_);
    usize ownerCount = 0;
    for (usize index = 0; index < kept; ++index) {
        ownerCount += index == 0 || !(found[index - 1].owner == found[index].owner) ? 1 : 0;
    }

    if (ready) {
        ready = owners.TryReserve(ownerCount);
    }

    if (ready) {
        ready = records.TryReserve(kept);
    }

    if (ready) {
        ready = referenceFields.TryReserve(kept);
    }

    if (ready) {
        ready = references.TryReserve(kept);
    }

    if (ready) {
        ready = nulled.TryReserve(kept);
    }

    if (ready) {
        ready = undoTargets.TryReserve(ownerCount);
    }

    if (ready) {
        ready = bridge.TryReserve(sorted.Size());
    }

    if (ready) {
        ready = reverted.TryReserve(ownerCount);
    }

    if (ready) {
        appliedResults_.Clear();
        ready = appliedResults_.TryReserve(ownerCount);
    }

    if (ready && receipt != nullptr) {
        ready = receipt->entries_.TryReserve(kept);
        if (ready) {
            ready = receipt->spares_.TryReserve(kept);
        }

        if (ready) {
            ready = receipt->cutStates_.TryReserve(kept);
        }
    }

    if (ready && step == nullptr) {
        auto made = SharedPtr<TransactionStep>::TryMake(allocator_, allocator_);
        ready = made ? transaction.steps_.TryReserve(transaction.steps_.Size() + 1)
                     : Result<void>::Failure(made.Error());
        if (ready) {
            newStep = Move(made.Value());
        }
    }

    // 할당이 모두 성공했을 때만 쓴다(그때 둘 중 하나는 null이 아니다).
    TransactionStep* into = step != nullptr ? step : newStep.Get();
    usize newTargets = 0;
    for (usize begin = 0; ready && begin < kept;) {
        usize end = begin + 1;
        while (end < kept && found[end].owner == found[begin].owner) {
            ++end;
        }

        // 기록을 찍고 끊을 handle만 null로 바꾼다(적용하면 객체는 끊긴 내용, 기록은 끊기 전 내용).
        // 간선 거르기가 모두 뺀 필드는 기록하지 않는다.
        CutOwner owner;
        owner.begin = begin;
        owner.recordBegin = records.Size();
        CutMatch match{sorted.View(), sortedPairs.View(), found[begin].owner, edge, user};
        for (usize index = begin; ready && index < end; ++index) {
            auto record =
                UniquePtr<UndoReferenceValue>::TryMake(allocator_, registry_.ObjectAllocator());
            ready = record ? CaptureUndoReferences(registry_, access_, found[index].owner,
                                                   found[index].field, *record.Value())
                           : Result<void>::Failure(record.Error());
            if (!ready) {
                break;
            }

            match.nulled = 0;
            const usize count = record.Value()->ReplaceTargets(&CutInTargets, &match);
            if (count == 0) {
                continue;
            }

            // Required 필드를 null로 끊으면 owner의 패키지를 저장할 수 없게 된다 — 지우기 전에
            // 사용자가 참조를 바꾸게 한다(17.11절 c1 리뷰, 간선 거르기가 남긴 handle만 본다).
            // 짝으로 바꾼 것은 null이 아니라 저장할 수 있다.
            if (found[index].required && match.nulled != 0) {
                Log::Warning(LogEditorBackend,
                             "Object #{Slot} holds {Count} strong reference(s) to a deleted object "
                             "in a Required field; the delete is refused (change the reference "
                             "first)",
                             found[index].owner.slot, match.nulled);
                ready = Result<void>::Failure(ErrorCode::Unsupported);
                break;
            }

            (void)referenceFields.TryPushBack(found[index].field);
            (void)references.TryPushBack(record.Value().Get());
            (void)nulled.TryPushBack(static_cast<uint32>(count));
            (void)records.TryPushBack(Move(record.Value()));
        }

        owner.count = records.Size() - owner.recordBegin;
        if (!ready || owner.count == 0) {
            begin = end;
            continue;
        }

        owner.target = FindTarget(*into, found[begin].owner);
        if (owner.target == nullptr) {
            auto made = UniquePtr<TransactionTarget>::TryMake(allocator_, allocator_);
            ready = made ? Result<void>::Success() : Result<void>::Failure(made.Error());
            if (ready) {
                owner.created = Move(made.Value());
                owner.created->object = found[begin].owner;
                owner.target = owner.created.Get();
                ++newTargets;
            }
        }

        if (ready) {
            ready = owner.target->fields.TryReserve(owner.target->fields.Size() + owner.count);
        }

        if (ready) {
            (void)undoTargets.TryPushBack(UndoTarget{
                found[begin].owner,
                {},
                {},
                Span<const Guid>(referenceFields.Data() + owner.recordBegin, owner.count),
                Span<UndoReferenceValue* const>(references.Data() + owner.recordBegin,
                                                owner.count)});
            (void)owners.TryPushBack(Move(owner));
        }

        begin = end;
    }

    if (ready) {
        ready = into->targets.TryReserve(into->targets.Size() + newTargets);
    }

    if (!ready) {
        return Result<usize>::Failure(ready.Error());
    }

    // 간선 거르기가 모두 뺐다 — 쓸 것이 없다(새 값 단계는 버린다).
    if (owners.IsEmpty()) {
        return Result<usize>::Success(0);
    }

    // 끊긴 대상은 적용 뒤 기록에만 남는다 — 다시 고정하기 전까지 회수되지 않게 적용 동안 고정한다.
    for (usize index = 0; index < sorted.Size(); ++index) {
        if (index > 0 && sorted[index - 1] == sorted[index]) {
            continue;
        }

        auto pin = registry_.TryPin<Object>(access_, sorted[index]);
        if (!pin) {
            Log::Warning(LogEditorBackend,
                         "Object #{Slot} could not be kept alive while its references are cut "
                         "({Error})",
                         sorted[index].slot, ErrorCodeName(pin.Error()));
            continue;
        }

        (void)bridge.TryPushBack(Move(pin.Value()));
    }

    applying_ = true;
    appliedReceived_ = false;
    auto result = ApplyUndo(registry_, access_, undoTargets.View());
    applying_ = false;
    if (!result) {
        return Result<usize>::Failure(result.Error());
    }

    // 기록기가 대상별 결과를 받지 못하면 어느 owner가 끊겼는지 모른다 — 기록 없는 끊기가 남을 수
    // 있으므로 계약 위반이다(관찰자 목록은 Apply 진입에서 확인했다).
    if (!(appliedReceived_ && appliedResults_.Size() == owners.Size())) {
        platform::Fatal("Transaction history did not receive per-object results for a reference "
                        "cut (edit observer contract violation)");
    }

    // 하나라도 끊지 못했으면 쓰인 owner를 기록으로 되돌린다(기록은 지금 끊기 전 내용을 담는다) —
    // 실패는 "아무것도 쓰지 않음"이다(진입점은 삭제를 멈춘다, 17.11절 c1 리뷰). 되돌리지 못한
    // owner만 기록으로 남아 Transaction의 undo·Cancel이 되돌린다.
    ErrorCode firstError = ErrorCode::None;
    for (usize index = 0; index < owners.Size(); ++index) {
        if (!IsWritten(appliedResults_[index])) {
            const ErrorCode error = appliedResults_[index].result;
            firstError = firstError == ErrorCode::None ? error : firstError;
            Log::Warning(LogEditorBackend,
                         "References in object #{Slot} to a deleted object could not be cut "
                         "({Error})",
                         found[owners[index].begin].owner.slot, ErrorCodeName(error));
        } else {
            (void)reverted.TryPushBack(index);
        }
    }

    if (firstError != ErrorCode::None && !reverted.IsEmpty()) {
        // 쓰인 owner의 대상을 앞으로 모아 한 번에 되돌린다(자리는 확보돼 있다).
        for (usize at = 0; at < reverted.Size(); ++at) {
            undoTargets[at] = undoTargets[reverted[at]];
        }

        applying_ = true;
        appliedResults_.Clear();
        appliedReceived_ = false;
        auto undone = ApplyUndo(registry_, access_,
                                Span<const UndoTarget>(undoTargets.Data(), reverted.Size()));
        applying_ = false;
        if (undone && !(appliedReceived_ && appliedResults_.Size() == reverted.Size())) {
            platform::Fatal("Transaction history did not receive per-object results for a "
                            "reference cut rollback (edit observer contract violation)");
        }

        // 되돌린 owner는 기록하지 않는다. 되돌리지 못한 owner만 남긴다.
        usize kept = 0;
        for (usize at = 0; at < reverted.Size(); ++at) {
            const bool restored = undone && IsWritten(appliedResults_[at]);
            if (!restored) {
                Log::Error(LogEditorBackend,
                           "Cut references in object #{Slot} could not be restored after a "
                           "failed cut; they stay recorded in transaction '{Title}'",
                           found[owners[reverted[at]].begin].owner.slot, transaction.Title());
                reverted[kept++] = reverted[at];
            }
        }

        (void)reverted.TryResize(kept);
    }

    usize cut = 0;
    for (const usize index : reverted) {
        CutOwner& owner = owners[index];
        if (owner.created.Get() != nullptr) {
            (void)into->targets.TryPushBack(Move(owner.created));
        }

        for (usize offset = 0; offset < owner.count; ++offset) {
            const usize at = owner.recordBegin + offset;
            cut += nulled[at];
            bool recorded = false;
            for (const TransactionField& existing : owner.target->fields) {
                recorded = recorded || existing.field == referenceFields[at];
            }

            // (객체, 필드)의 옛 기록이 Transaction 전 내용을 담는다 — 새 기록은 버린다(영수증이
            // 있으면 되돌리기용으로 영수증이 쥔다).
            if (recorded) {
                if (receipt != nullptr) {
                    (void)receipt->entries_.TryPushBack(CutReceipt::Entry{
                        found[owner.begin].owner, referenceFields[at], receipt->spares_.Size()});
                    (void)receipt->spares_.TryPushBack(Move(records[at]));
                }

                continue;
            }

            if (receipt != nullptr) {
                (void)receipt->entries_.TryPushBack(CutReceipt::Entry{
                    found[owner.begin].owner, referenceFields[at], CutReceipt::NoSpare});
            }

            TransactionField made(allocator_);
            made.field = referenceFields[at];
            made.reference = Move(records[at]);
            made.confirmed = true;
            (void)owner.target->fields.TryPushBack(Move(made));
            (void)PinReferences(transaction, owner.target->fields[owner.target->fields.Size() - 1]);
        }

        // 끊은 owner의 패키지를 기록하고 dirty로 둔다(19.3절 — 관찰자 통지는 origin Undo다).
        NotePackage(&transaction, found[owner.begin].owner);
    }

    if (newStep.Get() != nullptr && !newStep->targets.IsEmpty()) {
        (void)transaction.steps_.TryPushBack(Move(newStep));
    }

    if (receipt != nullptr) {
        receipt->step_ = into;
        receipt->transaction_ = transaction.Id();
        // 끊은 뒤 내용을 찍어 둔다 — 되돌리기 전에 그 사이 hook이 같은 필드를 바꿨는지 본다(찍지
        // 못한 항목은 보지 않는다).
        for (CutReceipt::Entry& entry : receipt->entries_) {
            const auto stamp = registry_.MutationStamp(access_, entry.owner);
            entry.stamp = stamp ? stamp.Value() : 0;
            auto state =
                UniquePtr<UndoReferenceValue>::TryMake(allocator_, registry_.ObjectAllocator());
            if (state && !CaptureUndoReferences(registry_, access_, entry.owner, entry.field,
                                                *state.Value())) {
                state.Value().Reset();
            }

            if (!state || state.Value().Get() == nullptr) {
                Log::Warning(LogEditorBackend,
                             "References cut in object #{Slot} could not be recorded for change "
                             "detection; a later revert does not warn about hook edits to them",
                             entry.owner.slot);
            }

            (void)receipt->cutStates_.TryPushBack(state ? Move(state.Value())
                                                        : UniquePtr<UndoReferenceValue>());
        }
    }

    if (firstError != ErrorCode::None) {
        return Result<usize>::Failure(firstError);
    }

    return Result<usize>::Success(cut);
}

Result<void> TransactionHistory::RevertCut(CutReceipt& receipt) noexcept {
    if (receipt.entries_.IsEmpty()) {
        return Result<void>::Success();
    }

    if (Reentered() || registry_.IsApplyingUndo()) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    if (receipt.step_ == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 그 사이 hook이 Transaction을 Cancel했으면 Cancel이 끊기를 이미 되돌렸다(17.11절 c2 재검토
    // 중 1). End로 닫았으면 그 Transaction이 가장 최근이라 그 기록으로 되돌린다. 다른 Transaction이
    // 열렸거나 더해졌으면 InvalidArgument다.
    if (HasId(canceledIds_, receipt.transaction_)) {
        receipt.entries_.Clear();
        receipt.spares_.Clear();
        receipt.cutStates_.Clear();
        receipt.step_ = nullptr;
        receipt.transaction_ = 0;
        return Result<void>::Success();
    }

    if (transactions_.IsEmpty() ||
        transactions_[transactions_.Size() - 1]->Id() != receipt.transaction_ ||
        (depth_ > 0 && receipt.transaction_ != openId_)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // owner마다 연속인 (owner, 필드) 기록을 모아 한 번에 되쓴다(끊기 전 내용 — 교환 뒤 기록은 끊긴
    // 내용을 담는다).
    TransactionStep& step = *receipt.step_;
    const usize count = receipt.entries_.Size();
    usize ownerCount = 0;
    for (usize index = 0; index < count; ++index) {
        ownerCount +=
            index == 0 || !(receipt.entries_[index - 1].owner == receipt.entries_[index].owner) ? 1
                                                                                                : 0;
    }

    Array<Guid> fields(allocator_);
    Array<UndoReferenceValue*> references(allocator_);
    Array<UndoTarget> undoTargets(allocator_);
    Array<usize> ownerBegins(allocator_);
    Result<void> ready = fields.TryReserve(count);
    if (ready) {
        ready = references.TryReserve(count);
    }

    if (ready) {
        ready = undoTargets.TryReserve(ownerCount);
    }

    if (ready) {
        ready = ownerBegins.TryReserve(ownerCount);
    }

    if (ready) {
        appliedResults_.Clear();
        ready = appliedResults_.TryReserve(ownerCount);
    }

    if (!ready) {
        return ready;
    }

    // 끊은 뒤 hook이 같은 필드를 바꿨으면 되돌리기가 그 값을 덮는다 — 알린다.
    for (usize index = 0; index < count && index < receipt.cutStates_.Size(); ++index) {
        const CutReceipt::Entry& entry = receipt.entries_[index];
        if (receipt.cutStates_[index].Get() == nullptr) {
            continue;
        }

        // 기록을 찍기 전에 읽는다(찍기는 변경 마커를 올리지 않지만 순서에 기대지 않는다).
        const auto stamp = registry_.MutationStamp(access_, entry.owner);
        UndoReferenceValue current(registry_.ObjectAllocator());
        if (!CaptureUndoReferences(registry_, access_, entry.owner, entry.field, current)) {
            continue;
        }

        if (!SameHandles(allocator_, current, *receipt.cutStates_[index])) {
            Log::Warning(LogEditorBackend,
                         "References in object #{Slot} changed after they were cut for a failed "
                         "delete; restoring them discards that change",
                         entry.owner.slot);
        } else if ((current.Shape() == UndoReferenceShape::StructArray ||
                    current.Shape() == UndoReferenceShape::Struct) &&
                   stamp && stamp.Value() != entry.stamp) {
            // struct의 값 멤버는 handle에 드러나지 않고 마커는 객체 전체의 것이라 "바뀌었을 수
            // 있다"까지만 안다.
            Log::Warning(
                LogEditorBackend,
                "Object #{Slot} changed after references in its structs were cut for a failed "
                "delete; restoring them discards any change to those structs",
                entry.owner.slot);
        }
    }

    for (usize begin = 0; begin < count;) {
        usize end = begin + 1;
        while (end < count && receipt.entries_[end].owner == receipt.entries_[begin].owner) {
            ++end;
        }

        const usize start = fields.Size();
        for (usize index = begin; index < end; ++index) {
            const CutReceipt::Entry& entry = receipt.entries_[index];
            UndoReferenceValue* record = nullptr;
            if (entry.spare != CutReceipt::NoSpare) {
                record = receipt.spares_[entry.spare].Get();
            } else if (TransactionTarget* target = FindTarget(step, entry.owner)) {
                for (TransactionField& field : target->fields) {
                    record = field.field == entry.field ? field.reference.Get() : record;
                }
            }

            // 영수증이 가리키는 기록이 없으면 끊은 뒤 기록이 바뀌었다(계약 위반).
            if (record == nullptr) {
                platform::Fatal("A cut receipt points at a reference record that is gone");
            }

            (void)fields.TryPushBack(entry.field);
            (void)references.TryPushBack(record);
        }

        const usize size = fields.Size() - start;
        (void)undoTargets.TryPushBack(
            UndoTarget{receipt.entries_[begin].owner,
                       {},
                       {},
                       Span<const Guid>(fields.Data() + start, size),
                       Span<UndoReferenceValue* const>(references.Data() + start, size)});
        (void)ownerBegins.TryPushBack(begin);
        begin = end;
    }

    applying_ = true;
    appliedReceived_ = false;
    auto result = ApplyUndo(registry_, access_, undoTargets.View());
    applying_ = false;
    if (!result) {
        return Result<void>::Failure(result.Error());
    }

    if (!(appliedReceived_ && appliedResults_.Size() == ownerCount)) {
        platform::Fatal("Transaction history did not receive per-object results for a reference "
                        "cut revert (edit observer contract violation)");
    }

    // 되쓴 owner의 새 기록을 Transaction에서 뺀다. 되돌리지 못한 owner는 기록으로 남긴다.
    for (usize owner = 0; owner < ownerCount; ++owner) {
        const usize begin = ownerBegins[owner];
        const ObjectHandle handle = receipt.entries_[begin].owner;
        if (!IsWritten(appliedResults_[owner])) {
            Log::Error(LogEditorBackend,
                       "Cut references in object #{Slot} could not be restored after a failed "
                       "delete ({Error}); they stay recorded in the transaction",
                       handle.slot, ErrorCodeName(appliedResults_[owner].result));
            continue;
        }

        TransactionTarget* target = FindTarget(step, handle);
        for (usize index = begin; index < count && receipt.entries_[index].owner == handle;
             ++index) {
            const CutReceipt::Entry& entry = receipt.entries_[index];
            if (entry.spare == CutReceipt::NoSpare && target != nullptr) {
                (void)RemoveFields(*target, [&entry](const TransactionField& field) noexcept {
                    return field.field == entry.field;
                });
            }
        }
    }

    // 되돌린 owner의 패키지는 끊을 때 켠 dirty 그대로다(보수적 — 19.3절).
    RemoveEmptyTargets(step);
    receipt.entries_.Clear();
    receipt.spares_.Clear();
    receipt.cutStates_.Clear();
    receipt.step_ = nullptr;
    receipt.transaction_ = 0;
    // hook이 End로 닫은 Transaction이 끊기만 담았으면 비었다 — End처럼 버린다(빈 undo 항목을 남기지
    // 않는다).
    if (depth_ == 0 && transactions_[transactions_.Size() - 1]->ConfirmedCount() == 0) {
        (void)transactions_.TryPopBack();
        Emit(TransactionEventKind::HistoryChanged, 0, {});
    }

    return Result<void>::Success();
}

Result<void> TransactionHistory::PinCurrentReferences(Transaction& transaction,
                                                      Span<TransactionTarget* const> chosen,
                                                      Array<RootRef<Object>>& out) noexcept {
    Array<ObjectHandle> handles(allocator_);
    for (const TransactionTarget* target : chosen) {
        for (const TransactionField& field : target->fields) {
            if (field.reference.Get() == nullptr) {
                continue;
            }

            // 기록 내용도 고정한다: 단계 여럿이 같은 (객체, 필드)를 담으면 앞 단계가 객체에 넣은
            // 기록 handle을 뒤 단계 교환이 다시 떼어 내므로, 교환은 처음의 객체 내용과 기록 내용
            // 사이의 순열이다 — 둘을 모두 쥐면 적용 동안 빈틈이 없다(c1 리뷰).
            if (auto appended = field.reference->AppendHandles(handles); !appended) {
                return appended;
            }

            // 읽을 수 없는 대상(죽은 객체 등)은 적용이 그 객체의 실패로 알린다 — 고정할 것이 없다.
            // 할당 실패는 쓰기 전 실패다.
            UndoReferenceValue current(registry_.ObjectAllocator());
            if (auto captured =
                    CaptureUndoReferences(registry_, access_, target->object, field.field, current);
                !captured) {
                if (captured.Error() == ErrorCode::OutOfMemory) {
                    return captured;
                }

                continue;
            }

            if (auto appended = current.AppendHandles(handles); !appended) {
                return appended;
            }
        }
    }

    algo::Sort(handles.View(), &ObjectHandleLess);
    if (auto reserved = out.TryReserve(handles.Size()); !reserved) {
        return reserved;
    }

    for (usize index = 0; index < handles.Size(); ++index) {
        const ObjectHandle handle = handles[index];
        if (handle.IsNull() || (index > 0 && handles[index - 1] == handle) || IsCovered(handle)) {
            continue;
        }

        // 객체가 강하게 쥔 handle이라 고정 실패는 계약 위반 쪽이다 — 알리고 나머지를 고정한다.
        auto pin = registry_.TryPin<Object>(access_, handle);
        if (!pin) {
            Log::Warning(LogEditorBackend,
                         "Transaction '{Title}' could not keep object #{Slot} alive while "
                         "rewriting references ({Error})",
                         transaction.Title(), handle.slot, ErrorCodeName(pin.Error()));
            continue;
        }

        (void)out.TryPushBack(Move(pin.Value()));
    }

    return Result<void>::Success();
}

void TransactionHistory::TrackEdit(uint64 serial, bool interactive) noexcept {
    for (usize index = 0; index < openEditCount_; ++index) {
        if (openEdits_[index] == serial) {
            return;
        }
    }

    if (openEditCount_ == MaxNestedEdits) {
        platform::Fatal("Too many nested edits are open (edit observer recursion runaway)");
    }

    openInteractive_[openEditCount_] = interactive;
    openEdits_[openEditCount_++] = serial;
}

void TransactionHistory::UntrackEdit(uint64 serial) noexcept {
    for (usize index = 0; index < openEditCount_; ++index) {
        if (openEdits_[index] == serial) {
            --openEditCount_;
            openEdits_[index] = openEdits_[openEditCount_];
            openInteractive_[index] = openInteractive_[openEditCount_];
            return;
        }
    }
}

usize TransactionHistory::SnapshotBytes() const noexcept {
    usize bytes = 0;
    for (const UniquePtr<Transaction>& transaction : transactions_) {
        bytes += transaction->SnapshotBytes();
    }

    return bytes;
}

usize TransactionHistory::BoxCount() const noexcept {
    usize count = 0;
    for (const UniquePtr<Transaction>& transaction : transactions_) {
        count += transaction->BoxCount();
    }

    return count;
}

usize TransactionHistory::UndoCount() const noexcept {
    return transactions_.Size() - undone_ - (depth_ > 0 ? 1 : 0);
}

usize TransactionHistory::RedoCount() const noexcept {
    return undone_;
}

StringView TransactionHistory::TitleOf(uint64 transaction) const noexcept {
    for (const UniquePtr<Transaction>& known : transactions_) {
        if (known->Id() == transaction) {
            return known->Title();
        }
    }

    return {};
}

StringView TransactionHistory::NextUndoTitle() const noexcept {
    const usize applied = UndoCount();
    return applied == 0 ? StringView() : transactions_[applied - 1]->Title();
}

StringView TransactionHistory::NextRedoTitle() const noexcept {
    return undone_ == 0 ? StringView() : transactions_[transactions_.Size() - undone_]->Title();
}

Result<uint64> TransactionHistory::Begin(StringView title, StringView context) noexcept {
    if (Reentered() || registry_.IsApplyingUndo() || recordNotifying_ > 0 || replacing_ ||
        preparing_ || unrecorded_) {
        return Result<uint64>::Failure(ErrorCode::Busy);
    }

    if (depth_ > 0) {
        ++depth_;
        return Result<uint64>::Success(openId_);
    }

    auto made = UniquePtr<Transaction>::TryMake(allocator_, allocator_, nextId_);
    if (!made) {
        return Result<uint64>::Failure(made.Error());
    }

    Transaction& transaction = *made.Value();
    Result<void> prepared = transaction.title_.TryAssign(title);
    if (prepared) {
        prepared = transaction.context_.TryAssign(context);
    }

    // 떼어 둘 자리와 되살릴 자리를 먼저 확보한다(아래 이동은 실패하지 않는다).
    if (prepared) {
        prepared = transactions_.TryReserve(transactions_.Size() + 1);
    }

    if (prepared) {
        prepared = removedRedo_.TryReserve(undone_);
    }

    if (prepared) {
        prepared = removedOld_.TryReserve(transactions_.Size());
    }

    if (prepared) {
        savedBarriers_.Clear();
        prepared = savedBarriers_.TryAppend(barriers_.View());
    }

    if (!prepared) {
        return Result<uint64>::Failure(prepared.Error());
    }

    // 되돌린 Transaction(redo 목록)을 떼어 둔다. 없으면 예산을 넘은 만큼 오래된 것부터 떼어 둔다(UE
    // BeginInternal — 열린 Transaction은 끊지 않는다).
    removedUndone_ = undone_;
    if (undone_ > 0) {
        const usize first = transactions_.Size() - undone_;
        for (usize index = first; index < transactions_.Size(); ++index) {
            (void)removedRedo_.TryPushBack(Move(transactions_[index]));
        }

        (void)transactions_.TryRemoveAt(first, undone_);
        undone_ = 0;
    } else {
        usize boxes = BoxCount();
        usize bytes = SnapshotBytes();
        usize evicted = 0;
        // 앞에서 evicted개를 버린 뒤 남은 기록이 되찾을 bulk가 상한을 넘는지다(AssetSystem 23.4절
        // 3).
        const auto overRetained = [this, &evicted]() noexcept {
            if (!retainedBulk_.IsBound()) {
                return false;
            }

            // 남은 거래가 함께 쥔 단계의 원래 거래까지 센다(15.16절 9).
            uint64 oldest = transactions_[evicted]->oldestSource_;
            for (usize index = evicted + 1; index < transactions_.Size(); ++index) {
                oldest = math::Min(oldest, transactions_[index]->oldestSource_);
            }

            return retainedBulk_.Execute(oldest) > limits_.maxRetainedBulkBytes;
        };
        while (evicted < transactions_.Size() &&
               (transactions_.Size() - evicted + 1 > limits_.maxTransactions ||
                boxes > limits_.maxBoxes || bytes > limits_.maxSnapshotBytes || overRetained())) {
            boxes -= transactions_[evicted]->BoxCount();
            bytes -= transactions_[evicted]->SnapshotBytes();
            (void)removedOld_.TryPushBack(Move(transactions_[evicted]));
            ++evicted;
        }

        if (evicted > 0) {
            (void)transactions_.TryRemoveAt(0, evicted);
            // 장벽은 적용된 Transaction 수다 — 버린 수만큼 내리고 0 아래로는 내리지 않는다(15.7절).
            for (usize& barrier : barriers_) {
                barrier = barrier > evicted ? barrier - evicted : 0;
            }
        }
    }

    (void)transactions_.TryPushBack(Move(made.Value()));
    depth_ = 1;
    openId_ = nextId_++;
    Emit(TransactionEventKind::Started, openId_, title);
    return Result<uint64>::Success(openId_);
}

void TransactionHistory::RestoreRemoved() noexcept {
    // 예산으로 떼어 둔 오래된 것은 앞에, redo 목록은 끝에 되돌린다. Begin이 원래 수 + 1만큼 자리를
    // 확보했고 열린 Transaction을 뗀 뒤라 제자리 끼워 넣기는 할당하지 않는다.
    for (usize index = 0; index < removedOld_.Size(); ++index) {
        if (auto restored = transactions_.TryInsert(Move(removedOld_[index]), index); !restored) {
            Log::Error(LogEditorBackend, "An old transaction could not be restored ({Error})",
                       ErrorCodeName(restored.Error()));
        }
    }

    // Begin이 redo 목록만큼 자리를 확보해 두었다(열린 Transaction을 뗀 뒤라 넘치지 않는다).
    for (UniquePtr<Transaction>& transaction : removedRedo_) {
        if (auto restored = transactions_.TryPushBack(Move(transaction)); !restored) {
            Log::Error(LogEditorBackend, "A redo transaction could not be restored ({Error})",
                       ErrorCodeName(restored.Error()));
        }
    }

    undone_ = removedUndone_;
    barriers_.Clear();
    (void)barriers_.TryAppend(savedBarriers_.View());
    removedOld_.Clear();
    removedRedo_.Clear();
    removedUndone_ = 0;
}

void TransactionHistory::ReleaseRemoved() noexcept {
    // 버리는 Transaction의 구조 단계가 덮던 handle을 남은 기록이 다시 쥔다(17.11절 c2 재검토).
    const bool refresh = HasStructuralIn(removedOld_) || HasStructuralIn(removedRedo_);
    // 오래되어 버리는 것은 알리지 않는다. 혼자서 예산을 넘은 것은 방금 한 편집일 수 있다.
    for (const UniquePtr<Transaction>& transaction : removedOld_) {
        if (transaction->SnapshotBytes() > limits_.maxSnapshotBytes) {
            Log::Warning(LogEditorBackend,
                         "\"{Title}\" can no longer be undone: it holds {Bytes} bytes and the undo "
                         "history keeps at most {Limit}",
                         transaction->Title(), transaction->SnapshotBytes(),
                         limits_.maxSnapshotBytes);
        }
    }

    removedOld_.Clear();
    removedRedo_.Clear();
    removedUndone_ = 0;
    if (refresh) {
        RefreshAllPins();
    }

    // 지워진 redo 위치보다 위의 장벽을 내린다(새 Transaction 앞까지가 적용된 수다).
    const usize applied = transactions_.Size() - 1;
    for (usize& barrier : barriers_) {
        barrier = barrier > applied ? applied : barrier;
    }
}

void TransactionHistory::DropProvisional(Transaction& transaction) noexcept {
    usize dropped = 0;
    for (const TransactionStepLink& step : transaction.steps_) {
        for (const UniquePtr<TransactionTarget>& target : step->targets) {
            dropped += RemoveFields(
                *target, [](const TransactionField& field) noexcept { return !field.confirmed; });
        }

        RemoveEmptyTargets(*step);
    }

    if (dropped > 0) {
        Log::Warning(
            LogEditorBackend,
            "Transaction '{Title}' closed with {Count} unfinished edit record(s); they are "
            "dropped (finish interactive edits before closing the transaction)",
            transaction.Title(), dropped);
    }
}

Result<void> TransactionHistory::End(uint64 id) noexcept {
    return EndApplied(id, {}, {}, false);
}

Result<void> TransactionHistory::EndApplied(uint64 id, Span<const ObjectHandle> revived,
                                            Span<const ObjectHandle> removed,
                                            bool contentChanged) noexcept {
    // 준비 구간 안에서 닫을 것은 바깥 Spawn의 Transaction뿐이다(40장 40.15절 3·40.16절 1).
    if (Reentered() || recordNotifying_ > 0 || preparing_) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    if (depth_ == 0 || id != openId_) {
        // 안쪽 범위가 Cancel한 Transaction을 바깥 범위가 닫는 정상 경로다.
        return HasId(canceledIds_, id) ? Result<void>::Success()
                                       : Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (depth_ == 1 && held_) {
        holdRefused_ = true;
        return Result<void>::Failure(ErrorCode::Busy);
    }

    if (depth_ == 1) {
        // 닫기 직전 통지 안에서 같은 Transaction을 다시 닫지 않는다(40.16절 1).
        if (closing_) {
            return Result<void>::Failure(ErrorCode::Busy);
        }

        // 확보한 자리는 통지 전에 비운다 — 닫는 End는 확보한 진입점 밖이고, 남은 자리가 있으면 통지
        // 안 RecordStructural이 진입 검사를 건너뛴다(40.16절 1).
        reservedSteps_.Clear();
        // 확정 전에 알린다 — 그 안의 기록은 이 Transaction에 든다(UE PreTransactionFinalized).
        NotifyClosing(id);
    }

    if (--depth_ > 0) {
        return Result<void>::Success();
    }

    openId_ = 0;
    reservedSteps_.Clear();
    Transaction& transaction = *transactions_[transactions_.Size() - 1];
    transaction.copies_ = Array<CopiedObject>(allocator_);
    DropProvisional(transaction);
    // 열린 동안 문서를 닫아 선택 단계만 뗀 채 남은 것도 버린다(19.5절 — Ctrl+Z가 아무것도 하지
    // 않는 기록이 남지 않게).
    if (transaction.ConfirmedCount() == 0 || HasNoEffect(transaction)) {
        // 확정된 기록이 없으면 버리고 떼어 둔 것을 되살린다(UE IsTransient — 빈 Transaction이
        // redo를 지우지 않게).
        if (transaction.incomplete_) {
            Log::Warning(LogEditorBackend,
                         "Transaction '{Title}' recorded nothing it can undo; its changes that "
                         "could not be recorded stay as they are",
                         transaction.Title());
        }

        RestorePackagesOnDiscard(transaction);
        auto taken = transactions_.TryPopBack();
        RestoreRemoved();
        // 열린 동안 뗀 선택 단계만 남은 되살린 기록도 뺀다(ST4e2b1 리뷰 참고 2).
        const usize dropped = DropNoEffect();
        if (taken) {
            Emit(TransactionEventKind::Canceled, id, taken.Value()->Title());
        }

        if (dropped > 0) {
            Emit(TransactionEventKind::HistoryChanged, 0, {});
        }

        ResetIfRequested();
        return Result<void>::Success();
    }

    ReleaseRemoved();
    // 열린 동안 뗀 앞의 닫힌 기록도 뺀다(ST4e2b2 리뷰 권장 1 — HistoryChanged는 아래에서 낸다).
    (void)DropNoEffect();
    // 패키지 기록을 싣는다(40.19절 2 — 에셋 변경 알림, contentChanged는 거짓 그대로).
    Emit(TransactionEventKind::Finalized, id, transaction.Title(), revived, removed, contentChanged,
         {}, transaction.packages_.View());
    Emit(TransactionEventKind::HistoryChanged, 0, {});
    ResetIfRequested();
    return Result<void>::Success();
}

Result<TransactionOutcome> TransactionHistory::Cancel(uint64 id) noexcept {
    if (Reentered() || recordNotifying_ > 0) {
        return Result<TransactionOutcome>::Failure(ErrorCode::Busy);
    }

    if (depth_ == 0 || id != openId_) {
        return HasId(canceledIds_, id)
                   ? Result<TransactionOutcome>::Success(TransactionOutcome{})
                   : Result<TransactionOutcome>::Failure(ErrorCode::InvalidArgument);
    }

    if (held_) {
        holdRefused_ = true;
        return Result<TransactionOutcome>::Failure(ErrorCode::Busy);
    }

    // 닫기 직전 통지 안·준비 구간 안의 취소는 Busy다(40장 40.15절 3·40.16절 1 — 이미 취소된 id는
    // 위에서 성공 무동작이다).
    if (closing_ || preparing_) {
        return Result<TransactionOutcome>::Failure(ErrorCode::Busy);
    }

    // 진행 중 drag가 있으면 먼저 InteractiveEdit::Cancel로 되돌리게 한다(Transaction 유지). 편집
    // 관찰자 안(열린 편집)도 구조 진입과 같이 Busy다 — 그 편집의 잠정 기록을 버리지 않는다.
    if (auto entered = registry_.CheckEditEntry(access_); !entered) {
        return Result<TransactionOutcome>::Failure(entered.Error());
    }

    if (openEditCount_ != 0) {
        return Result<TransactionOutcome>::Failure(ErrorCode::Busy);
    }

    if (auto reserved = canceledIds_.TryReserve(MaxRememberedCanceledIds); !reserved) {
        return Result<TransactionOutcome>::Failure(reserved.Error());
    }

    // 목록에서 뗀 뒤 적용한다(적용 중 재진입이 그것을 해제하지 못하게).
    auto taken = transactions_.TryPopBack();
    if (!taken) {
        return Result<TransactionOutcome>::Failure(taken.Error());
    }

    UniquePtr<Transaction> transaction = Move(taken.Value());
    const uint32 depth = depth_;
    depth_ = 0;
    DropProvisional(*transaction);
    // 적용하지 않으면(확정된 기록 없음) 바뀐 내용도 없다.
    contentApplied_ = false;
    TransactionOutcome applied;
    if (transaction->ConfirmedCount() > 0) {
        auto result = Apply(*transaction, false);
        if (!result) {
            // 아무것도 쓰지 않았다 — 열린 상태로 되돌린다(Begin이 확보한 자리라 실패하지 않는다).
            (void)transactions_.TryPushBack(Move(transaction));
            depth_ = depth;
            return Result<TransactionOutcome>::Failure(result.Error());
        }

        applied = result.Value();
    } else {
        // 적용하지 않는 Cancel은 빈 End와 같이 패키지 dirty를 기록 때 값으로 되돌린다(19.3절).
        RestorePackagesOnDiscard(*transaction);
    }

    // 확보 풀은 Cancel이 성공한 뒤 버린다(실패하면 Transaction과 함께 남는다 — 17.11절 c2 재검토
    // 하 3).
    reservedSteps_.Clear();
    openId_ = 0;
    const Array<ObjectHandle> revived = Move(revived_);
    const Array<ObjectHandle> removed = Move(removed_);
    if (canceledIds_.Size() == MaxRememberedCanceledIds) {
        (void)canceledIds_.TryRemoveAt(0, 1);
    }

    (void)canceledIds_.TryPushBack(id);
    if (applied.structuralFailed != 0) {
        // 구조 단계를 되돌리지 못했다 — 버리면 "없음" 쪽 hold를 잃어 삭제가 영구가 된다. 닫힌
        // Transaction으로 남긴다(Begin이 확보한 자리라 실패하지 않는다, 17.11절 ST4c3b).
        Log::Warning(LogEditorBackend,
                     "Transaction '{Title}' could not undo {Count} structural change(s) on cancel "
                     "({Error}); it is kept as a closed transaction",
                     transaction->Title(), applied.structuralFailed,
                     ErrorCodeName(applied.structuralError));
        const uint64 kept = transaction->Id();
        (void)transactions_.TryPushBack(Move(transaction));
        ReleaseRemoved();
        (void)DropNoEffect();
        Transaction& closed = *transactions_[transactions_.Size() - 1];
        Emit(TransactionEventKind::Finalized, kept, closed.Title(), revived.View(), removed.View(),
             contentApplied_, {}, closed.packages_.View());
        Emit(TransactionEventKind::HistoryChanged, 0, {});
        ResetIfRequested();
        return Result<TransactionOutcome>::Success(applied);
    }

    RestoreRemoved();
    (void)DropNoEffect();
    Emit(TransactionEventKind::Canceled, id, transaction->Title(), revived.View(), removed.View(),
         contentApplied_, {}, transaction->packages_.View());
    Emit(TransactionEventKind::HistoryChanged, 0, {});
    const bool refresh = transaction->HasStructural();
    transaction.Reset();
    if (refresh) {
        RefreshAllPins();
    }

    ResetIfRequested();
    return Result<TransactionOutcome>::Success(applied);
}

Result<TransactionToken> TransactionHistory::BeginToken(StringView title,
                                                        StringView context) noexcept {
    auto begun = Begin(title, context);
    if (!begun) {
        return Result<TransactionToken>::Failure(begun.Error());
    }

    return Result<TransactionToken>::Success(TransactionToken(*this, begun.Value()));
}

Result<TransactionOutcome> TransactionHistory::Apply(Transaction& transaction,
                                                     bool wantRedoSide) noexcept {
    // 객체별 결과는 이 목록에 건 기록기가 OnUndoApplied로 받는다.
    if (!started_ || registry_.GetEditObservers() != &observers_) {
        return Result<TransactionOutcome>::Failure(ErrorCode::NotReady);
    }

    TransactionOutcome applied;
    applied.incomplete = transaction.incomplete_;
    revived_.Clear();
    removed_.Clear();
    const usize stepCount = transaction.steps_.Size();
    usize chosenCount = 0;
    usize structuralCount = 0;
    usize valueCount = 0;
    usize referenceCount = 0;
    usize widest = 0;
    for (const TransactionStepLink& step : transaction.steps_) {
        // 구조 단계는 늘 적용한다(항목별 교환 상태 — 17.11절 c2 리뷰).
        if (step->IsStructural()) {
            ++structuralCount;
            continue;
        }

        usize stepTargets = 0;
        for (const UniquePtr<TransactionTarget>& target : step->targets) {
            if (target->fields.IsEmpty()) {
                continue;
            }

            if (target->redoSide != step.Side(wantRedoSide)) {
                // 앞 방향에서 쓰이지 않은 대상이다 — 옛 값이 들어가지 않게 건너뛴다(15.5절).
                ++applied.skipped;
                continue;
            }

            ++stepTargets;
            for (const TransactionField& field : target->fields) {
                ++(field.reference.Get() != nullptr ? referenceCount : valueCount);
            }
        }

        chosenCount += stepTargets;
        widest = stepTargets > widest ? stepTargets : widest;
    }

    if (chosenCount == 0 && structuralCount == 0) {
        return Result<TransactionOutcome>::Success(applied);
    }

    // 모든 단계의 작업 배열을 첫 단계를 쓰기 전에 확보한다(17.11절 실패 계약).
    Array<UndoTarget> targets(allocator_);
    Array<TransactionTarget*> chosen(allocator_);
    Array<Guid> fields(allocator_);
    Array<DetachedValue*> boxes(allocator_);
    Array<Guid> referenceFields(allocator_);
    Array<UndoReferenceValue*> references(allocator_);
    Array<usize> ranges(allocator_);
    // 단계 안 대상 정렬의 작업 배열이다(가장 큰 단계 크기).
    Array<TargetOrder> orders(allocator_);
    Array<UndoTarget> sortedTargets(allocator_);
    Array<TransactionTarget*> sortedChosen(allocator_);
    Result<void> reserved = targets.TryReserve(chosenCount);
    if (reserved) {
        reserved = chosen.TryReserve(chosenCount);
    }

    if (reserved) {
        reserved = fields.TryReserve(valueCount);
    }

    if (reserved) {
        reserved = boxes.TryReserve(valueCount);
    }

    if (reserved) {
        reserved = referenceFields.TryReserve(referenceCount);
    }

    if (reserved) {
        reserved = references.TryReserve(referenceCount);
    }

    if (reserved) {
        reserved = ranges.TryReserve(stepCount + 1);
    }

    if (reserved) {
        reserved = orders.TryReserve(widest);
    }

    if (reserved) {
        reserved = sortedTargets.TryReserve(widest);
    }

    if (reserved) {
        reserved = sortedChosen.TryReserve(widest);
    }

    if (reserved) {
        appliedResults_.Clear();
        reserved = appliedResults_.TryReserve(widest);
    }

    if (!reserved) {
        return Result<TransactionOutcome>::Failure(reserved.Error());
    }

    // 확보한 자리에 쌓으므로 view 주소가 바뀌지 않는다. ranges[s]..ranges[s + 1]이 단계 s의
    // 대상이다.
    for (const TransactionStepLink& step : transaction.steps_) {
        (void)ranges.TryPushBack(targets.Size());
        if (step->IsStructural()) {
            continue;
        }

        for (const UniquePtr<TransactionTarget>& target : step->targets) {
            if (target->fields.IsEmpty() || target->redoSide != step.Side(wantRedoSide)) {
                continue;
            }

            const usize valueStart = fields.Size();
            const usize referenceStart = referenceFields.Size();
            for (TransactionField& field : target->fields) {
                if (field.reference.Get() != nullptr) {
                    (void)referenceFields.TryPushBack(field.field);
                    (void)references.TryPushBack(field.reference.Get());
                } else {
                    (void)fields.TryPushBack(field.field);
                    (void)boxes.TryPushBack(field.box.Get());
                }
            }

            const usize values = fields.Size() - valueStart;
            const usize refs = referenceFields.Size() - referenceStart;
            (void)targets.TryPushBack(UndoTarget{
                target->object, Span<const Guid>(fields.Data() + valueStart, values),
                Span<DetachedValue* const>(boxes.Data() + valueStart, values),
                Span<const Guid>(referenceFields.Data() + referenceStart, refs),
                Span<UndoReferenceValue* const>(references.Data() + referenceStart, refs)});
            (void)chosen.TryPushBack(target.Get());
        }
    }

    (void)ranges.TryPushBack(targets.Size());
    // 단계 안에서 Outer가 깊은 대상(Component 등 하위 객체)을 owner보다 앞에 둔다(15.4절 대상 순서
    // — UE ChangedObjects.KeyStableSort가 Component를 먼저 두는 것과 같다). 같은 깊이는 기록
    // 순이다.
    for (usize step = 0; step < stepCount; ++step) {
        const usize begin = ranges[step];
        const usize count = ranges[step + 1] - begin;
        if (count < 2) {
            continue;
        }

        orders.Clear();
        for (usize offset = 0; offset < count; ++offset) {
            (void)orders.TryPushBack(
                TargetOrder{OuterDepth(registry_, access_, targets[begin + offset].object),
                            static_cast<uint32>(offset)});
        }

        algo::Sort(orders.View(), [](const TargetOrder& left, const TargetOrder& right) noexcept {
            return left.depth != right.depth ? left.depth > right.depth : left.index < right.index;
        });
        sortedTargets.Clear();
        sortedChosen.Clear();
        for (const TargetOrder& order : orders) {
            (void)sortedTargets.TryPushBack(targets[begin + order.index]);
            (void)sortedChosen.TryPushBack(chosen[begin + order.index]);
        }

        for (usize offset = 0; offset < count; ++offset) {
            targets[begin + offset] = sortedTargets[offset];
            chosen[begin + offset] = sortedChosen[offset];
        }
    }

    // 이번 방향의 구조 단계를 지금 적용할 수 없으면(World Tick·hook 안 등 일시 Busy) 쓰기 전에
    // 거부한다 — 값 단계를 쓴 뒤 구조 단계가 실패해 undo 위치가 옮겨지는 일을 막는다(17.11절).
    for (const TransactionStepLink& step : transaction.steps_) {
        if (step->IsStructural()) {
            if (auto ready = step->structural->CheckApply(); !ready) {
                return Result<TransactionOutcome>::Failure(ready.Error());
            }
        }
    }

    // 구조 단계 준비(지금 부분 트리 다시 구하기)와 통지 목록 확보다. 적용 중 다시 구한 부분 트리는
    // Prepare 때 있었거나 앞 단계가 되살린 노드뿐이라 Objects() 합을 넘지 않는다(17.11절 c2 리뷰).
    usize listed = 0;
    for (const TransactionStepLink& step : transaction.steps_) {
        if (step->IsStructural()) {
            if (auto prepared = step->structural->Prepare(); !prepared) {
                return Result<TransactionOutcome>::Failure(prepared.Error());
            }

            listed += step->structural->Objects().Size();
        }
    }

    if (auto room = revived_.TryReserve(listed); !room) {
        return Result<TransactionOutcome>::Failure(room.Error());
    }

    if (auto room = removed_.TryReserve(listed); !room) {
        return Result<TransactionOutcome>::Failure(room.Error());
    }

    // 교환으로 객체에서 떨어져 기록에 들어올 handle(참조 필드의 지금 내용)을 적용 동안 고정한다 —
    // 교환 뒤 다시 고정하기 전에 관찰자·hook·되쓰기 콜백이 Collect를 불러도 회수되지 않게
    // (17.11절 A2). 적용이 끝나면 놓는다.
    Array<RootRef<Object>> bridge(allocator_);
    if (auto bridged = PinCurrentReferences(transaction, chosen.View(), bridge); !bridged) {
        return Result<TransactionOutcome>::Failure(bridged.Error());
    }

    // 패키지 dirty를 쓰기 전에 정한다(19.3절 적용 1단계 — UE처럼 객체 적용보다 먼저, 적용 중
    // 통지로는 표시하지 않는다). 쓰기 전 실패면 되돌린다.
    Array<TransactionPackage> fence(allocator_);
    if (auto room = fence.TryReserve(transaction.packages_.Size()); !room) {
        return Result<TransactionOutcome>::Failure(room.Error());
    }

    // 추적기 콜백이 기록부를 다시 부르면 Busy다(적용 중) — fence보다 먼저 켠다.
    applying_ = true;
    ++appliedCount_;
    ApplyPackageFence(transaction, fence);
    contentApplied_ = false;
    // 첫 단계를 쓴 뒤의 오류는 단계별 실패다(쓴 단계를 되돌릴 수 없다). 쓰인 객체가 없는 값
    // 단계는 쓴 것이 아니다.
    bool wrote = false;
    for (usize order = 0; order < stepCount; ++order) {
        // undo는 뒤에서부터, redo는 앞에서부터다.
        const usize index = wantRedoSide ? order : stepCount - 1 - order;
        const TransactionStepLink& link = transaction.steps_[index];
        const bool stepSide = link.Side(wantRedoSide);
        TransactionStep& step = *link;
        if (step.IsStructural()) {
            StructuralStep& structuralStep = *step.structural;
            auto structural = structuralStep.Apply(!stepSide);
            // native 편집 데이터 실패는 구조 실패와 따로 센다(40.6절 3 — 항목은 되살았다).
            const StructuralNativeData native = structuralStep.LastNativeData();
            if (native.failed != 0) {
                applied.nativeDataFailed += native.failed;
                if (applied.nativeDataError == ErrorCode::None) {
                    applied.nativeDataError = native.error;
                }
            }

            // 바꾼 객체는 성공·실패와 관계없이 통지 목록에 싣고(자리는 확보했다), 덮인 고정을
            // 기록부 전체에서 놓은 뒤 단계가 마무리(회수)한다.
            const usize changed = structuralStep.AppendChanged(revived_, removed_);
            if (changed > 0) {
                if (structuralStep.TouchesObjects()) {
                    ReleaseCoveredPins(structuralStep);
                }

                structuralStep.Finish();
                contentApplied_ = contentApplied_ || structuralStep.ChangesContent();
            }

            // 바꾼 것이 있어야 쓴 것이다(이미 목표 쪽이던 단계의 성공은 쓴 것이 아니다 — 17.11절 c2
            // 재검토). 바꾼 것 없이 실패한 첫 단계는 쓰기 전 실패다.
            wrote = wrote || changed > 0;
            if (!structural && !wrote) {
                RevertPackageFence(transaction, fence.View());
                applying_ = false;
                return Result<TransactionOutcome>::Failure(structural.Error());
            }

            // 19.3절 적용 3단계: 되쓰지 못한 구조 단계의 기준 객체 패키지, 되쓴 단계라도 패키지
            // 기록이 없는 기준 객체(기록 할당 실패)의 패키지는 dirty로 둔다.
            struct Marker final : PackageAnchorVisitor {
                Marker(TransactionHistory& owner, Transaction& applied, bool rewritten) noexcept
                    : history(owner), transaction(applied), warn(rewritten) {
                }

                void Visit(ObjectHandle anchor) noexcept override {
                    history.MarkAfterApply(transaction, anchor, warn);
                }

                TransactionHistory& history;
                Transaction& transaction;
                bool warn = false;
            };

            Marker marker(*this, transaction, structural.IsOk());
            if (structuralStep.ChangesContent()) {
                structuralStep.VisitPackageAnchors(marker);
            }

            if (structural) {
                ++applied.structuralApplied;
                continue;
            }

            ++applied.structuralFailed;
            if (applied.structuralError == ErrorCode::None) {
                applied.structuralError = structural.Error();
            }

            Log::Warning(LogEditorBackend,
                         "A structural change in transaction '{Title}' was not rewritten ({Error})",
                         transaction.Title(), ErrorCodeName(structural.Error()));
            continue;
        }

        // 앞 구조 단계가 되살린 대상 가운데 reload 때 없던 것은 여기서 지금 형에 묶는다. 맞지 않는
        // 필드 기록은 버리고, 남은 필드가 없는 대상은 이번 단계에서 뺀다.
        const usize begin = ranges[index];
        const usize end = ranges[index + 1];
        usize count = 0;
        for (usize at = begin; at < end; ++at) {
            TransactionTarget& target = *chosen[at];
            UndoTarget write = targets[at];
            if (target.needsRebind) {
                const usize dropped = RebindRevived(target);
                if (dropped > 0) {
                    applied.droppedFields += dropped;
                    Log::Info(LogEditorBackend,
                              "{Count} recorded value(s) of object #{Slot} in transaction "
                              "'{Title}' were dropped: its class changed while it was deleted",
                              dropped, target.object.slot, transaction.Title());
                    write = RefillTarget(
                        target, fields.Data() + (write.fields.Data() - fields.Data()),
                        boxes.Data() + (write.values.Data() - boxes.Data()),
                        referenceFields.Data() +
                            (write.referenceFields.Data() - referenceFields.Data()),
                        references.Data() + (write.references.Data() - references.Data()));
                }
            }

            if (target.fields.IsEmpty()) {
                continue;
            }

            targets[begin + count] = write;
            chosen[begin + count] = &target;
            ++count;
        }

        if (count == 0) {
            continue;
        }

        appliedResults_.Clear();
        appliedReceived_ = false;
        auto result =
            ApplyUndo(registry_, access_, Span<const UndoTarget>(targets.Data() + begin, count));
        if (!result) {
            if (!wrote) {
                RevertPackageFence(transaction, fence.View());
                applying_ = false;
                return Result<TransactionOutcome>::Failure(result.Error());
            }

            for (usize offset = 0; offset < count; ++offset) {
                MarkAfterApply(transaction, targets[begin + offset].object, false);
            }

            applied.objects.failed += static_cast<uint32>(count);
            if (applied.objects.firstError == ErrorCode::None) {
                applied.objects.firstError = result.Error();
            }

            Log::Warning(LogEditorBackend,
                         "{Count} object(s) in transaction '{Title}' were not rewritten ({Error})",
                         count, transaction.Title(), ErrorCodeName(result.Error()));
            continue;
        }

        const bool valuesWritten = result.Value().written + result.Value().partial > 0;
        // 값 쓰기는 contentChanged에 넣지 않는다 — 문서가 OnUndoApplied에서 자기 대상만 세어
        // 올린다(18.7절 — 대상 없는 통지가 Registry를 나눠 쓰는 모든 문서를 올리지 않게).
        wrote = wrote || valuesWritten;
        Merge(applied.objects, result.Value());
        // 기록기가 대상별 결과를 받지 못하면 어느 대상이 쓰였는지 모른다 — 교환 상태가 어긋나므로
        // 계약 위반이다(관찰자 목록은 진입에서 확인했다).
        if (!(appliedReceived_ && appliedResults_.Size() == count)) {
            platform::Fatal("Transaction history did not receive per-object undo results (edit "
                            "observer contract violation)");
        }

        for (usize offset = 0; offset < count; ++offset) {
            const bool written = IsWritten(appliedResults_[offset]);
            TransactionTarget& target = *chosen[begin + offset];
            if (!written) {
                Log::Warning(LogEditorBackend,
                             "Object #{Slot} in transaction '{Title}' was not rewritten ({Error})",
                             target.object.slot, transaction.Title(),
                             ErrorCodeName(appliedResults_[offset].result));
                // 되쓰지 못한 객체의 패키지는 디스크와 다를 수 있다(19.3절 적용 3단계).
                MarkAfterApply(transaction, target.object, false);
                continue;
            }

            target.redoSide = !stepSide;
            // 참조 기록은 이제 반대쪽 handle을 담는다 — 다시 고정한다(17.11절 A2).
            for (TransactionField& field : target.fields) {
                if (field.reference.Get() != nullptr) {
                    (void)PinReferences(transaction, field);
                }
            }

            // 패키지 기록이 없는 객체(기록 할당 실패)의 패키지는 dirty로 둔다(19.3절 적용 3단계).
            MarkAfterApply(transaction, target.object, true);
        }
    }

    if (applied.skipped > 0) {
        Log::Warning(LogEditorBackend,
                     "{Count} record(s) in transaction '{Title}' were skipped: an earlier undo or "
                     "redo did not rewrite them",
                     applied.skipped, transaction.Title());
    }

    if (transaction.incomplete_) {
        Log::Warning(LogEditorBackend,
                     "Transaction '{Title}' has changes that could not be recorded; they are not "
                     "rewritten",
                     transaction.Title());
    }

    applying_ = false;
    return Result<TransactionOutcome>::Success(applied);
}

TransactionAvailability TransactionHistory::Availability(bool undo) const noexcept {
    if (Reentered() || registry_.IsApplyingUndo()) {
        return {false, ErrorCode::Busy, "An undo or redo is being applied"};
    }

    if (depth_ > 0) {
        return {false, ErrorCode::Busy, "A transaction is open"};
    }

    if (replacing_) {
        return {false, ErrorCode::Busy, "Reloaded objects are being replaced"};
    }

    if (preparing_) {
        return {false, ErrorCode::Busy, "A spawned actor is being prepared"};
    }

    if (unrecorded_) {
        return {false, ErrorCode::Busy, "An unrecorded edit is in progress"};
    }

    if (auto entered = registry_.CheckEditEntry(access_); !entered) {
        return {false, entered.Error(), "An edit is in progress"};
    }

    if (undo) {
        const usize applied = UndoCount();
        if (applied == 0) {
            return {false, ErrorCode::NotFound, "Nothing to undo"};
        }

        if (!barriers_.IsEmpty() && applied <= barriers_[barriers_.Size() - 1]) {
            return {false, ErrorCode::Unsupported, "Undo is blocked by an undo barrier"};
        }
    } else if (undone_ == 0) {
        return {false, ErrorCode::NotFound, "Nothing to redo"};
    }

    return {true, ErrorCode::None, {}};
}

TransactionAvailability TransactionHistory::CanUndo() const noexcept {
    return Availability(true);
}

TransactionAvailability TransactionHistory::CanRedo() const noexcept {
    return Availability(false);
}

Result<TransactionOutcome> TransactionHistory::Undo() noexcept {
    const TransactionAvailability available = CanUndo();
    if (!available.allowed) {
        return Result<TransactionOutcome>::Failure(available.error);
    }

    Transaction& transaction = *transactions_[UndoCount() - 1];
    auto applied = Apply(transaction, false);
    if (!applied) {
        return Result<TransactionOutcome>::Failure(applied.Error());
    }

    ++undone_;
    const Array<ObjectHandle> revived = Move(revived_);
    const Array<ObjectHandle> removed = Move(removed_);
    Emit(TransactionEventKind::UndoApplied, transaction.Id(), transaction.Title(), revived.View(),
         removed.View(), contentApplied_, {}, transaction.packages_.View());
    Emit(TransactionEventKind::HistoryChanged, 0, {});
    ResetIfRequested();
    return Result<TransactionOutcome>::Success(applied.Value());
}

Result<TransactionOutcome> TransactionHistory::Redo() noexcept {
    const TransactionAvailability available = CanRedo();
    if (!available.allowed) {
        return Result<TransactionOutcome>::Failure(available.error);
    }

    Transaction& transaction = *transactions_[transactions_.Size() - undone_];
    auto applied = Apply(transaction, true);
    if (!applied) {
        return Result<TransactionOutcome>::Failure(applied.Error());
    }

    --undone_;
    const Array<ObjectHandle> revived = Move(revived_);
    const Array<ObjectHandle> removed = Move(removed_);
    Emit(TransactionEventKind::RedoApplied, transaction.Id(), transaction.Title(), revived.View(),
         removed.View(), contentApplied_, {}, transaction.packages_.View());
    Emit(TransactionEventKind::HistoryChanged, 0, {});
    ResetIfRequested();
    return Result<TransactionOutcome>::Success(applied.Value());
}

Result<void> TransactionHistory::Reset() noexcept {
    // 발행 중이면 구독자가 받은 title이 사라지므로 막는다.
    if (Reentered() || depth_ > 0 || emitting_ > 0 || replacing_ || preparing_ || unrecorded_) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    // 취소된 id는 남긴다(바깥 범위의 늦은 End가 InvalidArgument가 되지 않게).
    transactions_.Clear();
    undone_ = 0;
    barriers_.Clear();
    resetRequested_ = false;
    Emit(TransactionEventKind::HistoryChanged, 0, {});
    return Result<void>::Success();
}

void TransactionHistory::RequestReset() noexcept {
    resetRequested_ = true;
    ResetIfRequested();
}

void TransactionHistory::ResetIfRequested() noexcept {
    if (!resetRequested_ || !CheckIdle()) {
        return;
    }

    if (auto reset = Reset(); !reset) {
        Log::Warning(LogEditorBackend,
                     "A requested transaction history reset failed ({Error}); it is retried when "
                     "the history is idle again",
                     ErrorCodeName(reset.Error()));
    }
}

Result<void> TransactionHistory::DetachSteps(const void* owner,
                                             Span<const ObjectHandle> objects) noexcept {
    // 열린 편집은 아직 확정하지 않은 값 기록을 찾아 쓴다.
    if (Reentered() || applying_ || emitting_ > 0 || recordNotifying_ > 0 || replacing_ ||
        preparing_ || (!objects.IsEmpty() && openEditCount_ > 0)) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    // 람다는 이 멤버의 접근 권한으로 Transaction 내부를 본다.
    const auto detachIn = [owner, objects](Array<UniquePtr<Transaction>>& transactions) noexcept {
        for (UniquePtr<Transaction>& transaction : transactions) {
            for (TransactionStepLink& step : transaction->steps_) {
                if (!step->IsStructural()) {
                    RemoveTargets(*step, objects);
                } else if (owner != nullptr) {
                    (void)step->structural->DetachFrom(owner);
                }
            }
        }
    };
    detachIn(transactions_);
    detachIn(removedRedo_);
    detachIn(removedOld_);
    if (depth_ > 0) {
        return Result<void>::Success();
    }

    if (DropNoEffect() > 0) {
        Emit(TransactionEventKind::HistoryChanged, 0, {});
    }

    return Result<void>::Success();
}

usize TransactionHistory::DropNoEffect() noexcept {
    // 뒤에서부터 뺀다. 적용된 것을 빼면 그 위치보다 위의 장벽을 하나 내리고, redo 목록의 것을 빼면
    // redo 수를 줄인다(장벽은 적용된 수 이하라 그대로다).
    usize removed = 0;
    for (usize index = transactions_.Size(); index > 0; --index) {
        const usize at = index - 1;
        if (!HasNoEffect(*transactions_[at])) {
            continue;
        }

        if (at >= transactions_.Size() - undone_) {
            --undone_;
        } else {
            HandOverPackages(at);
            for (usize& barrier : barriers_) {
                barrier = barrier > at ? barrier - 1 : barrier;
            }
        }

        (void)transactions_.TryRemoveAt(at, 1);
        ++removed;
    }

    return removed;
}

Result<void> TransactionHistory::CheckIdle() const noexcept {
    if (Reentered() || depth_ > 0 || applying_ || registry_.IsApplyingUndo() || emitting_ > 0 ||
        recordNotifying_ > 0 || replacing_ || preparing_ || unrecorded_) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    return Result<void>::Success();
}

Result<void> TransactionHistory::PushUndoBarrier() noexcept {
    if (Reentered() || depth_ > 0 || replacing_ || preparing_) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    return barriers_.TryPushBack(UndoCount());
}

Result<void> TransactionHistory::PopUndoBarrier() noexcept {
    if (Reentered() || depth_ > 0 || replacing_ || preparing_) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    if (barriers_.IsEmpty()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    (void)barriers_.TryPopBack();
    return Result<void>::Success();
}

namespace {

// objectIndex 객체의 동반 필드 범위다(CN-D31 — companions는 objectIndex 순이다). 객체를
// 오름차순으로 돌며 cursor를 넘겨 쓴다(다중 선택 편집이 객체 × 동반 필드 전체를 훑지 않게).
Span<const EditCompanion> TransactionCompanionsOf(Span<const EditCompanion> companions,
                                                  usize& cursor, usize objectIndex) noexcept {
    while (cursor < companions.Size() && companions[cursor].objectIndex < objectIndex) {
        ++cursor;
    }

    const usize start = cursor;
    while (cursor < companions.Size() && companions[cursor].objectIndex == objectIndex) {
        ++cursor;
    }

    return Span<const EditCompanion>(companions.Data() + start, cursor - start);
}

} // namespace

Result<void> TransactionHistory::RecordObject(ObjectHandle object) noexcept {
    return RecordFields(object, {});
}

Result<void> TransactionHistory::RecordFields(ObjectHandle object,
                                              Span<const Guid> fields) noexcept {
    if (auto entered = CheckStructuralEntry(); !entered) {
        return entered;
    }

    auto lease = registry_.AcquireType(access_, object);
    if (!lease) {
        return Result<void>::Failure(lease.Error());
    }

    Transaction& transaction = *Open();
    TransactionStep* step = OpenValueStep(transaction);
    TransactionTarget* existing = step != nullptr ? FindTarget(*step, object) : nullptr;
    auto recorded = UniquePtr<TransactionTarget>::TryMake(allocator_, allocator_);
    if (!recorded) {
        return Result<void>::Failure(recorded.Error());
    }

    // 모두 기록할 수 있을 때만 Transaction에 넣는다.
    TransactionTarget& target = *recorded.Value();
    target.object = object;
    for (const FieldSchema& field : lease.Value().Schema().fields) {
        bool wanted = fields.IsEmpty() && detail::IsCapturedField(field);
        for (const Guid& each : fields) {
            wanted = wanted || each == field.id;
        }

        if (!wanted) {
            continue;
        }

        bool kept = false;
        if (existing != nullptr) {
            for (const TransactionField& each : existing->fields) {
                kept = kept || each.field == field.id;
            }
        }

        if (kept) {
            continue;
        }

        TransactionField made(allocator_);
        made.confirmed = true;
        Result<void> captured =
            detail::CaptureField(allocator_, registry_, access_, object, field.id, made);
        if (!captured) {
            Log::Error(
                LogEditorBackend,
                "Field '{Field}' of object #{Slot} could not be recorded for undo ({Error}); "
                "the object is not changed",
                StringView(field.name.Data(), field.name.Size()), object.slot,
                ErrorCodeName(captured.Error()));
            return captured;
        }

        // 참조 대상을 지금 붙잡는다. 이미 회수된 대상은 기록을 막지 않는다(적용이 그 객체의 실패로
        // 알린다).
        if (auto pinned = PinReferences(transaction, made);
            !pinned && pinned.Error() == ErrorCode::OutOfMemory) {
            return pinned;
        }

        if (auto pushed = target.fields.TryPushBack(Move(made)); !pushed) {
            return pushed;
        }
    }

    // 되돌린 뒤의 dirty가 패키지 기록에 달려 있다. NotePackage가 실패하지 않게 자리를 잡는다.
    AssetId package;
    if (tracker_ != nullptr && TrackerPackageOf(object, package) &&
        !HasPackage(transaction, package)) {
        if (auto reserved = transaction.packages_.TryReserve(transaction.packages_.Size() + 1);
            !reserved) {
            return reserved;
        }
    }

    // 넣을 자리를 모두 확보한 뒤 옮긴다(여기부터 실패하지 않는다).
    if (!target.fields.IsEmpty()) {
        SharedPtr<TransactionStep> opened;
        if (existing != nullptr) {
            if (auto reserved =
                    existing->fields.TryReserve(existing->fields.Size() + target.fields.Size());
                !reserved) {
                return reserved;
            }
        } else {
            if (step == nullptr) {
                auto fresh = SharedPtr<TransactionStep>::TryMake(allocator_, allocator_);
                if (!fresh) {
                    return Result<void>::Failure(fresh.Error());
                }

                opened = Move(fresh.Value());
                step = opened.Get();
                if (auto reserved = transaction.steps_.TryReserve(transaction.steps_.Size() + 1);
                    !reserved) {
                    return reserved;
                }
            }

            if (auto reserved = step->targets.TryReserve(step->targets.Size() + 1); !reserved) {
                return reserved;
            }
        }

        if (opened.Get() != nullptr) {
            (void)transaction.steps_.TryPushBack(Move(opened));
        }

        if (existing != nullptr) {
            for (TransactionField& each : target.fields) {
                (void)existing->fields.TryPushBack(Move(each));
            }
        } else {
            (void)step->targets.TryPushBack(Move(recorded.Value()));
        }
    }

    NotePackage(&transaction, object);
    return Result<void>::Success();
}

void TransactionHistory::RecordBefore(const EditBatch& batch) noexcept {
    // 열린 편집은 기록 여부와 관계없이 센다(구조 진입 Busy — 17.11절 ST4c3b).
    TrackEdit(batch.serial, batch.kind == EditChangeKind::Interactive);
    if (applying_) {
        return;
    }

    // Spawn 준비 구간의 값 편집은 기록하지 않는다(40장 40.15절 3 — 관찰자는 편집을 거부할 수
    // 없다). 기록부의 Undo·Redo는 Busy라 출처가 Undo인 편집(기록부 밖 코어 적용)도 위반이다. 바뀐
    // 패키지는 기록 없는 변경으로 모으고 위반을 표시한다(닫기가 Busy, 진입점이 정리·알린다).
    if (preparing_) {
        prepareViolated_ = true;
        Log::Error(LogEditorBackend, "A recorded edit ran inside a spawn prepare; prepare writes "
                                     "the new actor's fields directly");
        MarkPackages(batch.objects);
        return;
    }

    if (batch.origin == EditOrigin::Undo || registry_.IsApplyingUndo()) {
        return;
    }

    Transaction* transaction = Open();
    // 기록 없는 편집 구간의 Transaction 밖 편집은 Warning 없이 패키지만 dirty로 두고 닫을 때의
    // 통지에 싣는다(40.17절 2).
    if (transaction == nullptr && unrecorded_) {
        unrecordedTouched_ = true;
        MarkPackages(batch.objects);
        return;
    }

    // 쓰기 전에 패키지를 기록하고 dirty로 둔다(19.3절 — UE Modify). 열린 Transaction이 없으면 기록
    // 없이 dirty만 켠다.
    for (const ObjectHandle object : batch.objects) {
        NotePackage(transaction, object);
    }

    if (transaction == nullptr) {
        // 조용히 넘기지 않는다(UE는 GUndo가 없으면 그냥 기록하지 않는다 — 15.4절).
        Log::Warning(LogEditorBackend,
                     "An edit of {Count} object(s) happened outside a transaction; it is not "
                     "recorded for undo",
                     batch.objects.Size());
        return;
    }

    // 객체마다 항목 최상위 필드 다음에 그 객체의 편집 동반 필드(CN-D31 — 형 hook이 알린,
    // AfterEdit가 함께 쓰는 필드)를 같은 규칙으로 기록한다(15.4절 개정 6).
    const usize itemCount = batch.items.Size();
    usize cursor = 0;
    for (usize objectIndex = 0; objectIndex < batch.objects.Size(); ++objectIndex) {
        const ObjectHandle object = batch.objects[objectIndex];
        const Span<const EditCompanion> companions =
            TransactionCompanionsOf(batch.companions, cursor, objectIndex);
        for (usize slot = 0; slot < itemCount + companions.Size(); ++slot) {
            const Guid field = slot < itemCount ? batch.items[slot].path.steps[0].fieldId
                                                : companions[slot - itemCount].field;
            // 첫 기록 찾기는 열린 값 단계만 본다 — 구조 단계 앞(봉인된 단계)의 같은 (객체, 필드)도
            // 새 단계에서 다시 기록한다(17.6절 반례).
            TransactionStep* step = OpenValueStep(*transaction);
            TransactionTarget* target = step != nullptr ? FindTarget(*step, object) : nullptr;
            if (target != nullptr) {
                bool recorded = false;
                for (const TransactionField& existing : target->fields) {
                    recorded = recorded || existing.field == field;
                }

                // (객체, 필드)마다 첫 기록만 둔다(15.4절 — UE SaveObject).
                if (recorded) {
                    continue;
                }
            }

            TransactionField made(allocator_);
            made.serial = batch.serial;
            Result<void> captured =
                detail::CaptureField(allocator_, registry_, access_, object, field, made);
            if (captured && step == nullptr) {
                auto opened = SharedPtr<TransactionStep>::TryMake(allocator_, allocator_);
                captured = opened ? transaction->steps_.TryPushBack(Move(opened.Value()))
                                  : Result<void>::Failure(opened.Error());
                if (captured) {
                    step = transaction->steps_[transaction->steps_.Size() - 1].Get();
                }
            }

            if (captured && target == nullptr) {
                auto added = UniquePtr<TransactionTarget>::TryMake(allocator_, allocator_);
                captured = added ? step->targets.TryPushBack(Move(added.Value()))
                                 : Result<void>::Failure(added.Error());
                if (captured) {
                    target = step->targets[step->targets.Size() - 1].Get();
                    target->object = object;
                }
            }

            if (captured) {
                captured = target->fields.TryPushBack(Move(made));
                if (captured) {
                    (void)PinReferences(*transaction, target->fields[target->fields.Size() - 1]);
                }
            }

            if (!captured) {
                // 빈 상자를 넣으면 적용이 그 객체 전체를 실패시킨다 — 대상에 넣지 않는다.
                transaction->incomplete_ = true;
                ++recordFailures_;
                lastRecordError_ = captured.Error();
                Log::Warning(LogEditorBackend,
                             "Object #{Slot} has a field that could not be recorded for undo "
                             "({Error}); transaction '{Title}' will not restore it",
                             object.slot, ErrorCodeName(captured.Error()), transaction->Title());
                if (step != nullptr) {
                    RemoveEmptyTargets(*step);
                }
            }
        }
    }
}

void TransactionHistory::ResolveAfter(const EditBatch& batch) noexcept {
    // Interactive 갱신은 편집이 아직 열려 있다(Commit·Cancel이 닫는다).
    if (batch.kind != EditChangeKind::Interactive) {
        UntrackEdit(batch.serial);
    }

    if (applying_ || batch.origin == EditOrigin::Undo) {
        return;
    }

    Transaction* transaction = Open();
    TransactionStep* step = transaction != nullptr ? OpenValueStep(*transaction) : nullptr;
    if (step == nullptr) {
        return;
    }

    // Interactive 갱신은 쓰인 객체만 표시하고, 일반 편집과 Interactive Commit은 쓰인(또는 갱신에서
    // 쓰였던) 객체를 확정하고 나머지를 철회한다(15.4절).
    const bool interactive = batch.kind == EditChangeKind::Interactive;
    const usize count =
        batch.objects.Size() < batch.results.Size() ? batch.objects.Size() : batch.results.Size();
    usize cursor = 0;
    for (usize index = 0; index < count; ++index) {
        const Span<const EditCompanion> companions =
            TransactionCompanionsOf(batch.companions, cursor, index);
        TransactionTarget* target = FindTarget(*step, batch.objects[index]);
        if (target == nullptr) {
            continue;
        }

        const bool written = IsWritten(batch.results[index]);
        for (TransactionField& field : target->fields) {
            if (field.confirmed) {
                continue;
            }

            // 이번 편집의 기록이거나, 이번 편집이 쓴 같은 (객체, 필드)를 다른(바깥) 편집이 먼저
            // 잠정 기록한 칸이다(재진입 — 첫 기록 규칙으로 이번 편집은 기록을 만들지 않았다).
            bool touched = field.serial == batch.serial;
            for (usize item = 0; !touched && item < batch.items.Size(); ++item) {
                touched = batch.items[item].path.steps[0].fieldId == field.field;
            }

            // 그 객체의 동반 필드도 이번 편집이 쓴 칸이다(CN-D31).
            for (usize companion = 0; !touched && companion < companions.Size(); ++companion) {
                touched = companions[companion].field == field.field;
            }

            if (!touched) {
                continue;
            }

            if (interactive) {
                field.written = field.written || written;
            } else if (written || (field.serial == batch.serial && field.written)) {
                field.confirmed = true;
            }
        }

        if (!interactive) {
            (void)RemoveFields(*target, [&batch](const TransactionField& field) noexcept {
                return field.serial == batch.serial && !field.confirmed;
            });
        }
    }

    if (!interactive) {
        RemoveEmptyTargets(*step);
    }
}

void TransactionHistory::WithdrawEdit(const EditBatch& batch) noexcept {
    // 열린 편집은 origin과 관계없이 닫는다(RecordBefore가 모두 센다).
    UntrackEdit(batch.serial);
    if (batch.origin == EditOrigin::Undo) {
        return;
    }

    Transaction* transaction = Open();
    TransactionStep* step = transaction != nullptr ? OpenValueStep(*transaction) : nullptr;
    if (step == nullptr || applying_) {
        return;
    }

    // 쓰이지 않은 객체의 이번 편집 기록만 철회한다. drag Cancel에서 되쓰기에 실패한 객체(쓰인 채 —
    // cancelled 아님)는 이어지는 OnAfterEdit(Committed)가 확정한다(15.4절).
    const uint64 serial = batch.serial;
    for (usize index = step->targets.Size(); index > 0; --index) {
        TransactionTarget& target = *step->targets[index - 1];
        bool keep = false;
        for (usize object = 0; object < batch.objects.Size() && object < batch.results.Size();
             ++object) {
            if (batch.objects[object] == target.object) {
                keep = IsWritten(batch.results[object]);
                break;
            }
        }

        if (keep) {
            continue;
        }

        (void)RemoveFields(target, [serial](const TransactionField& field) noexcept {
            return field.serial == serial && !field.confirmed;
        });
        if (target.fields.IsEmpty()) {
            (void)step->targets.TryRemoveAt(index - 1, 1);
        }
    }
}

void TransactionHistory::CollectApplied(const EditBatch& batch) noexcept {
    // 교체 구간 안의 남의 적용(코어 ReplaceReferences 등)은 닫을 때 알린다(15.13절 2).
    if (replacing_ && !applying_) {
        replaceSawApply_ = true;
    }

    if (!applying_) {
        return;
    }

    appliedReceived_ = true;
    for (const EditObjectResult& result : batch.results) {
        // Apply가 대상 수만큼 확보했다.
        (void)appliedResults_.TryPushBack(result);
    }
}

Result<void> TransactionHistory::AddListener(TransactionListener& listener) noexcept {
    for (TransactionListener* existing : listeners_) {
        if (existing == &listener) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    }

    return listeners_.TryPushBack(&listener);
}

void TransactionHistory::RemoveListener(TransactionListener& listener) noexcept {
    for (usize index = 0; index < listeners_.Size(); ++index) {
        if (listeners_[index] != &listener) {
            continue;
        }

        // 발행 중이면 자리를 비워 두고 발행이 끝난 뒤 당긴다(그 뒤 콜백을 받지 않는다).
        if (emitting_ > 0) {
            listeners_[index] = nullptr;
            listenerRemoved_ = true;
        } else {
            (void)listeners_.TryRemoveAt(index, 1);
        }

        return;
    }
}

void TransactionHistory::Emit(TransactionEventKind kind, uint64 id, StringView title,
                              Span<const ObjectHandle> revived, Span<const ObjectHandle> removed,
                              bool contentChanged, Span<const AssetId> packages,
                              Span<const TransactionPackage> records) noexcept {
    // 구독자가 기록부를 바꿔도(Undo·End) 뒤 구독자가 받는 title이 사라지지 않게 복사해 둔다.
    String copy(allocator_);
    if (auto copied = copy.TryAssign(title); !copied) {
        Log::Warning(LogEditorBackend, "A transaction event title could not be copied ({Error})",
                     ErrorCodeName(copied.Error()));
    }

    // 패키지 목록도 복사한다(구독자가 그 Transaction을 버려도 뒤 구독자가 받게). 복사하지 못하면
    // "모름"(빈 목록)이다 — 모든 문서가 자기 것으로 본다.
    Array<AssetId> packageCopy(allocator_);
    if (auto copied = packageCopy.TryReserve(packages.Size() + records.Size()); !copied) {
        Log::Warning(LogEditorBackend,
                     "A transaction event package list could not be copied ({Error})",
                     ErrorCodeName(copied.Error()));
    } else {
        (void)packageCopy.TryAppend(packages);
        for (const TransactionPackage& record : records) {
            (void)packageCopy.TryPushBack(record.package);
        }
    }

    const TransactionEvent event{
        kind, id, copy.View(), revived, removed, contentChanged, packageCopy.View()};
    // 발행 중 추가된 구독자는 이번 발행을 받지 않는다.
    const usize count = listeners_.Size();
    ++emitting_;
    for (usize index = 0; index < count; ++index) {
        if (TransactionListener* listener = listeners_[index]) {
            listener->OnTransactionEvent(event);
        }
    }

    if (--emitting_ == 0 && listenerRemoved_) {
        listenerRemoved_ = false;
        for (usize index = listeners_.Size(); index > 0; --index) {
            if (listeners_[index - 1] == nullptr) {
                (void)listeners_.TryRemoveAt(index - 1, 1);
            }
        }
    }
}

} // namespace rocks::editor
