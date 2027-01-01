#include <EditorBackend/EditorBackendLog.h>
#include <EditorBackend/Transactions/TransactionHistory.h>

#include <Base/InitializerList.h>
#include <Core/Containers/HashMap.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Object/EditObjects.h>
#include <Object/ObjectRegistry.h>
#include <Platform/Fatal.h>

#include "ClaimIndex.h"

// 고른 거래를 거꾸로 쓰는 계획과 적용이다(Docs/Design/RocksStrata/15-Transactions.ko.md 15.16절).
namespace rocks::editor {

namespace {

// 구조 단계의 자리를 모은다. 자리를 얻지 못하면 error에 남긴다.
class ClaimCollector final : public StepClaimVisitor {
public:
    explicit ClaimCollector(Array<StepClaim>& out) noexcept : out_(out) {
    }

    void Visit(const StepClaim& claim) noexcept override {
        if (auto added = out_.TryPushBack(claim); !added && error == ErrorCode::None) {
            error = added.Error();
        }
    }

    ErrorCode error = ErrorCode::None;

private:
    Array<StepClaim>& out_;
};

// 단계가 바꾸는 자리인지다(기대는 자리는 바꾸지 않는다).
bool IsChange(const StepClaim& claim) noexcept {
    return claim.kind == StepClaimKind::Write || claim.kind == StepClaimKind::Exists;
}

// 이 거래를 적용한 결과로 객체가 생기는 구조 단계인지다. 뒤집은 삭제도 객체를 되살린다.
bool CreatesObjects(const TransactionStepLink& link) noexcept {
    return link->IsStructural() && link->structural->TouchesObjects() &&
           link->structural->CreatedObjects().IsEmpty() == link.reversed;
}

} // namespace

struct TransactionHistory::ReversalWork {
    // 고른 값 단계의 필드 하나다. 자리는 단계의 targets와 fields 안 색인이다.
    struct Slot {
        uint32 target = 0;
        uint32 field = 0;
        bool take = false;
    };

    // 되돌릴 수 있는 단계 하나다. 늦은 것부터 든다.
    struct Candidate {
        SharedPtr<TransactionStep> step;
        bool reversed = false;
        usize transaction = 0;
        usize firstSlot = 0;
        usize slotCount = 0;
        // 되돌릴 slot 수다. 구조 단계면 되돌릴 때 1이다.
        usize taken = 0;
        // 건드리는 자리가 없는 내용 단계다. 같은 거래의 다른 것을 되돌릴 때만 함께 되돌린다.
        bool follows = false;
    };

    // 두 거래 이상이 쥔 단계다. 앞서 거꾸로 쓴 거래와 그 원래 거래이고, 앞으로 쓴 것과 거꾸로 쓴
    // 것이 번갈아 온다. 배열은 방향마다의 것이다(1이 거꾸로).
    struct SharedUse {
        // 고른 거래의 수와 그 가운데 가장 늦은 것이다.
        uint32 chosen[2] = {};
        usize lastChosen[2] = {IndexNone, IndexNone};
        // 고르지 않은 거래 가운데 가장 이른 것이다.
        usize firstOther[2] = {IndexNone, IndexNone};
        bool firstReversed = false;
        bool nowReversed = false;

        // 되돌릴 거래다. 지금 방향으로 쓴 것을 반대 방향보다 많이 골랐을 때만 있다. 같으면 고른
        // 것끼리 이미 지워졌다.
        usize Live() const noexcept {
            const usize now = nowReversed ? 1 : 0;
            return chosen[now] > chosen[1 - now] ? lastChosen[now] : IndexNone;
        }

        // 되돌린 뒤에도 단계의 결과가 남으면 그것을 대신하는 거래다.
        usize Remaining() const noexcept {
            const bool endsReversed = nowReversed != (Live() != IndexNone);
            const bool startsReversed = !firstReversed;
            return endsReversed == startsReversed ? IndexNone : firstOther[endsReversed ? 1 : 0];
        }
    };

    explicit ReversalWork(TransactionHistory& owner) noexcept
        : history(owner), chosen(owner.allocator_), shared(owner.allocator_),
          kept(owner.allocator_), items(owner.allocator_), adopted(owner.allocator_),
          holding(owner.allocator_), candidates(owner.allocator_), slots(owner.allocator_),
          scratch(owner.allocator_), refused(owner.allocator_) {
    }

    Result<void> Build(Span<const uint64> ids, const ReversalFilter& chosenBy) noexcept {
        filter = chosenBy;
        Choose(ids);
        CountShared();
        if (error == ErrorCode::None && anyChosen) {
            // 만든 객체를 남기면 그 안의 편집도 남기고 다시 견준다. 남기는 객체는 늘기만 하므로
            // 끝난다.
            do {
                grew = false;
                Walk();
            } while (grew && error == ErrorCode::None);
        }

        return error == ErrorCode::None ? Result<void>::Success() : Result<void>::Failure(error);
    }

    void Keep(Result<void> result) noexcept {
        if (!result && error == ErrorCode::None) {
            error = result.Error();
        }
    }

    // ids를 기록에서 찾아 고른다. 되돌릴 수 없는 것은 refused에 든다.
    void Choose(Span<const uint64> ids) noexcept {
        const usize applied = history.UndoCount();
        const usize barrier =
            history.barriers_.IsEmpty() ? 0 : history.barriers_[history.barriers_.Size() - 1];
        Keep(chosen.TryResize(history.transactions_.Size()));
        if (error != ErrorCode::None) {
            return;
        }

        lowest = applied;
        for (const uint64 id : ids) {
            usize index = 0;
            while (index < history.transactions_.Size() &&
                   history.transactions_[index]->Id() != id) {
                ++index;
            }

            const bool found = index < history.transactions_.Size();
            if (!found || index >= applied || index < barrier) {
                const ReversalRefusal reason = !found             ? ReversalRefusal::NotRecorded
                                               : index >= applied ? ReversalRefusal::Undone
                                                                  : ReversalRefusal::Barrier;
                Keep(refused.TryPushBack(RefusedReversal{id, reason}));
                continue;
            }

            chosen[index] = true;
            anyChosen = true;
            lowest = math::Min(lowest, index);
            for (const TransactionStepLink& link : history.transactions_[index]->steps_) {
                choosesCreation = choosesCreation || CreatesObjects(link);
            }
        }
    }

    // 여러 거래가 함께 쥔 단계를 이른 거래부터 모은다.
    void CountShared() noexcept {
        for (usize at = 0; error == ErrorCode::None && anyChosen && at < history.UndoCount();
             ++at) {
            for (const TransactionStepLink& link : history.transactions_[at]->steps_) {
                if (link.Shared().UseCount() < 2) {
                    continue;
                }

                SharedUse fresh;
                fresh.firstReversed = link.reversed;
                auto counted = shared.FindOrAdd(KeyOf(link), fresh);
                if (!counted) {
                    error = counted.Error();
                    return;
                }

                SharedUse& use = *counted.Value().value;
                const usize way = link.reversed ? 1 : 0;
                use.nowReversed = link.reversed;
                if (chosen[at]) {
                    ++use.chosen[way];
                    use.lastChosen[way] = at;
                } else if (use.firstOther[way] == IndexNone) {
                    use.firstOther[way] = at;
                }
            }
        }
    }

    static uint64 KeyOf(const TransactionStepLink& link) noexcept {
        return static_cast<uint64>(reinterpret_cast<usize>(link.Get()));
    }

    // at번째 거래가 쥔 link가 다른 거래의 것과 서로 지워졌는지다.
    bool IsCanceledOut(const TransactionStepLink& link, usize at) const noexcept {
        const SharedUse* use = shared.Find(KeyOf(link));
        return use != nullptr && at != use->Live() && at != use->Remaining();
    }

    // 늦은 단계부터 걸으며 남길 것과 되돌릴 것을 가른다.
    void Walk() noexcept {
        kept.Clear();
        items.Clear();
        candidates.Clear();
        slots.Clear();
        for (usize at = history.UndoCount(); at > lowest && error == ErrorCode::None; --at) {
            const Transaction& transaction = *history.transactions_[at - 1];
            for (usize index = transaction.steps_.Size(); index > 0; --index) {
                const TransactionStepLink& link = transaction.steps_[index - 1];
                const bool canceledOut = IsCanceledOut(link, at - 1);
                // 선택, 숨김, 현재 폴더는 세지 않고 되돌리지도 않는다.
                if (link->IsStructural() && !link->structural->ChangesContent()) {
                    continue;
                }

                if (canceledOut) {
                    if (chosen[at - 1]) {
                        NoteReversed(link);
                    }
                } else if (!chosen[at - 1]) {
                    KeepStep(link);
                } else if (link->IsStructural()) {
                    WeighStructural(link, at - 1);
                } else {
                    WeighValues(link, at - 1);
                }
            }
        }

        TakeFollowers();
    }

    void Collect(const TransactionStepLink& link) noexcept {
        scratch.Clear();
        ClaimCollector collector(scratch);
        Keep(link->structural->VisitClaims(collector));
        if (collector.error != ErrorCode::None) {
            Keep(Result<void>::Failure(collector.error));
        }
    }

    // 남는 단계의 자리를 모두 더한다.
    void KeepStep(const TransactionStepLink& link) noexcept {
        if (link->IsStructural()) {
            Collect(link);
            KeepClaims(link);
            return;
        }

        for (const UniquePtr<TransactionTarget>& target : link->targets) {
            for (const TransactionField& field : target->fields) {
                KeepField(target->object, field);
            }
        }
    }

    // scratch에 모은 구조 단계의 자리를 남는 것에 더한다.
    void KeepClaims(const TransactionStepLink& link) noexcept {
        const bool removes = link->structural->TouchesObjects() && !CreatesObjects(link);
        for (const StepClaim& claim : scratch) {
            Keep(kept.Add(claim, removes && claim.kind == StepClaimKind::Exists));
        }
    }

    // 남는 필드의 자리와, 지금 가리키는 객체를 더한다. 가리키는 객체의 만들기를 되돌리지 않게 한다.
    void KeepField(ObjectHandle object, const TransactionField& field) noexcept {
        Keep(kept.Add(StepClaim{object, field.field, StepClaimKind::Write}, false));
        if (!choosesCreation || field.reference.Get() == nullptr) {
            return;
        }

        UndoReferenceValue current(history.registry_.ObjectAllocator());
        if (!CaptureUndoReferences(history.registry_, history.access_, object, field.field,
                                   current)) {
            // 지금 없는 객체는 아무것도 가리키지 않는다.
            return;
        }

        Array<ObjectHandle> handles(history.allocator_);
        Keep(current.AppendHandles(handles));
        for (const ObjectHandle handle : handles) {
            if (!handle.IsNull()) {
                Keep(kept.Add(StepClaim{handle, {}, StepClaimKind::Use}, false));
            }
        }
    }

    bool Includes(ObjectHandle object, Guid field) const noexcept {
        return filter.includes == nullptr || filter.includes(filter.user, object, field);
    }

    // claim을 되돌리지 못하는 까닭이다(되돌릴 수 있으면 None).
    ReversalKeep Judge(const StepClaim& claim) const noexcept {
        if (const ClaimIndex::Entry* blocker = kept.FindCollision(claim); blocker != nullptr) {
            return blocker->flag ? ReversalKeep::RemovedLater : ReversalKeep::EditedLater;
        }

        // 남기는 객체를 담는 목록은 되돌리지 않는다. 되돌리면 객체가 목록 없이 남는다.
        if (claim.kind == StepClaimKind::Write && holding.FindCollision(claim) != nullptr) {
            return ReversalKeep::CreatedObjectKept;
        }

        // 남기는 객체에 붙이거나 그것을 가리키는 것은 되돌려도 그 객체가 그대로다.
        return claim.kind != StepClaimKind::Use && adopted.Contains(claim.object)
                   ? ReversalKeep::CreatedObjectKept
                   : ReversalKeep::None;
    }

    // 같은 자리는 늦은 것이 정한다. 앞서 되돌린 것은 그보다 이른 것이 있으면 물러난다.
    void Note(ObjectHandle object, Guid field, ReversalKeep reason, bool created) noexcept {
        const StepClaim key{object, field, StepClaimKind::Write};
        for (ClaimIndex::Entry* entry = items.First(object); entry != nullptr;
             entry = items.Next(*entry)) {
            if (entry->claim.field == field) {
                if (static_cast<ReversalKeep>(entry->value) == ReversalKeep::AlreadyReversed) {
                    entry->value = static_cast<uint32>(reason);
                    entry->flag = created;
                }

                return;
            }
        }

        Keep(items.Add(key, created, static_cast<uint32>(reason)));
    }

    void NoteClaims(ReversalKeep reason, bool created) noexcept {
        for (const StepClaim& claim : scratch) {
            if (IsChange(claim)) {
                Note(claim.object, claim.field, reason,
                     created && claim.kind == StepClaimKind::Exists);
            }
        }
    }

    void NoteReversed(const TransactionStepLink& link) noexcept {
        if (link->IsStructural()) {
            Collect(link);
            NoteClaims(ReversalKeep::AlreadyReversed, CreatesObjects(link));
            return;
        }

        for (const UniquePtr<TransactionTarget>& target : link->targets) {
            for (const TransactionField& field : target->fields) {
                Note(target->object, field.field, ReversalKeep::AlreadyReversed, false);
            }
        }
    }

    void WeighStructural(const TransactionStepLink& link, usize at) noexcept {
        Collect(link);
        ReversalKeep reason = ReversalKeep::None;
        for (const StepClaim& claim : scratch) {
            if (IsChange(claim) && !Includes(claim.object, claim.field)) {
                reason = ReversalKeep::Excluded;
                break;
            }
        }

        // 뒤의 거래와 부딪히면 그것이 까닭이다. 남기는 객체 안이라는 까닭보다 먼저 알린다.
        for (usize index = 0;
             (reason == ReversalKeep::None || reason == ReversalKeep::CreatedObjectKept) &&
             index < scratch.Size();
             ++index) {
            const ReversalKeep judged = Judge(scratch[index]);
            reason = judged != ReversalKeep::None ? judged : reason;
        }

        const bool creates = CreatesObjects(link);
        NoteClaims(reason, creates);
        if (reason != ReversalKeep::None) {
            KeepClaims(link);
            if (creates) {
                Adopt();
            }

            return;
        }

        Candidate candidate;
        candidate.step = link.Shared();
        candidate.reversed = link.reversed;
        candidate.transaction = at;
        candidate.follows = scratch.IsEmpty();
        candidate.taken = candidate.follows ? 0 : 1;
        Keep(candidates.TryPushBack(Move(candidate)));
    }

    // 남기는 만들기의 객체들과 그것을 담는 목록이다. 그 안의 고른 편집도 남긴다.
    void Adopt() noexcept {
        for (const StepClaim& claim : scratch) {
            if (claim.kind == StepClaimKind::Write && holding.FindCollision(claim) == nullptr) {
                Keep(holding.Add(claim, false));
                grew = true;
                continue;
            }

            if (claim.kind != StepClaimKind::Exists || adopted.Contains(claim.object)) {
                continue;
            }

            if (auto added = adopted.Insert(claim.object, true); !added) {
                Keep(Result<void>::Failure(added.Error()));
                return;
            }

            grew = true;
        }
    }

    void WeighValues(const TransactionStepLink& link, usize at) noexcept {
        Candidate candidate;
        candidate.step = link.Shared();
        candidate.reversed = link.reversed;
        candidate.transaction = at;
        candidate.firstSlot = slots.Size();
        Array<ObjectHandle> returning(history.allocator_);
        for (usize target = 0; target < link->targets.Size(); ++target) {
            const TransactionTarget& record = *link->targets[target];
            for (usize index = 0; index < record.fields.Size(); ++index) {
                const TransactionField& field = record.fields[index];
                ReversalKeep reason =
                    Includes(record.object, field.field)
                        ? Judge(StepClaim{record.object, field.field, StepClaimKind::Write})
                        : ReversalKeep::Excluded;
                // 되돌아올 참조의 대상이 그 사이 없어졌으면 되돌리지 않는다.
                if (reason == ReversalKeep::None && field.reference.Get() != nullptr) {
                    returning.Clear();
                    Keep(field.reference->AppendHandles(returning));
                    for (usize next = 0; reason == ReversalKeep::None && next < returning.Size();
                         ++next) {
                        if (!returning[next].IsNull()) {
                            const ReversalKeep used =
                                Judge(StepClaim{returning[next], {}, StepClaimKind::Use});
                            reason = used == ReversalKeep::RemovedLater ? used : reason;
                        }
                    }
                }

                Note(record.object, field.field, reason, false);
                if (reason != ReversalKeep::None) {
                    KeepField(record.object, field);
                }

                candidate.taken += reason == ReversalKeep::None ? 1 : 0;
                Keep(slots.TryPushBack(Slot{static_cast<uint32>(target), static_cast<uint32>(index),
                                            reason == ReversalKeep::None}));
            }
        }

        candidate.slotCount = slots.Size() - candidate.firstSlot;
        if (candidate.taken != 0) {
            Keep(candidates.TryPushBack(Move(candidate)));
        }
    }

    // 자리 없는 내용 단계는 같은 거래의 다른 것을 되돌릴 때만 함께 되돌린다.
    void TakeFollowers() noexcept {
        for (Candidate& candidate : candidates) {
            for (const Candidate& other : candidates) {
                if (candidate.follows && !other.follows &&
                    other.transaction == candidate.transaction) {
                    candidate.taken = 1;
                }
            }
        }
    }

    // 값 단계에서 되돌릴 필드만 새 단계로 떼어 낸다. 그 단계를 쥔 모든 거래에서 바로 뒤에 둔다.
    // 모두 되돌리면 그대로 쓴다. 오류: 할당 실패(아무것도 바꾸지 않는다).
    Result<void> Split(Candidate& candidate) noexcept {
        TransactionStep& source = *candidate.step;
        if (source.IsStructural() || candidate.taken == candidate.slotCount) {
            return Result<void>::Success();
        }

        Allocator& allocator = history.allocator_;
        auto made = SharedPtr<TransactionStep>::TryMake(allocator, allocator);
        if (!made) {
            return Result<void>::Failure(made.Error());
        }

        TransactionStep& parted = *made.Value();
        if (auto reserved = parted.targets.TryReserve(source.targets.Size()); !reserved) {
            return reserved;
        }

        // 자리를 모두 마련한 뒤 옮긴다. slots는 target과 field 순이다.
        const Span<const Slot> picked(slots.Data() + candidate.firstSlot, candidate.slotCount);
        for (usize target = 0; target < source.targets.Size(); ++target) {
            auto fresh = UniquePtr<TransactionTarget>::TryMake(allocator, allocator);
            Result<void> room =
                fresh ? fresh.Value()->fields.TryReserve(source.targets[target]->fields.Size())
                      : Result<void>::Failure(fresh.Error());
            if (!room) {
                return room;
            }

            fresh.Value()->object = source.targets[target]->object;
            fresh.Value()->redoSide = source.targets[target]->redoSide;
            fresh.Value()->needsRebind = source.targets[target]->needsRebind;
            (void)parted.targets.TryPushBack(Move(fresh.Value()));
        }

        for (UniquePtr<Transaction>& transaction : history.transactions_) {
            if (auto room = transaction->steps_.TryReserve(transaction->steps_.Size() + 1); !room) {
                return room;
            }
        }

        // 여기부터 실패하지 않는다.
        for (const Slot& slot : picked) {
            if (slot.take) {
                (void)parted.targets[slot.target]->fields.TryPushBack(
                    Move(source.targets[slot.target]->fields[slot.field]));
            }
        }

        for (usize index = picked.Size(); index > 0; --index) {
            const Slot& slot = picked[index - 1];
            if (slot.take) {
                (void)source.targets[slot.target]->fields.TryRemoveAt(slot.field, 1);
            }
        }

        for (TransactionStep* step : {&source, &parted}) {
            for (usize index = step->targets.Size(); index > 0; --index) {
                if (step->targets[index - 1]->fields.IsEmpty()) {
                    (void)step->targets.TryRemoveAt(index - 1, 1);
                }
            }
        }

        for (UniquePtr<Transaction>& transaction : history.transactions_) {
            for (usize index = transaction->steps_.Size(); index > 0; --index) {
                const TransactionStepLink& link = transaction->steps_[index - 1];
                if (link.Get() == &source) {
                    const bool isReversed = link.reversed;
                    (void)transaction->steps_.TryInsert(
                        TransactionStepLink(made.Value(), isReversed), index);
                }
            }
        }

        candidate.step = Move(made.Value());
        return Result<void>::Success();
    }

    TransactionHistory& history;
    ReversalFilter filter;
    Array<bool> chosen;
    HashMap<uint64, SharedUse> shared;
    // 남는 단계들의 자리다. flag는 그 객체를 없앴다는 뜻이다.
    ClaimIndex kept;
    // 고른 거래가 바꾼 자리다. value는 ReversalKeep, flag는 만들기다.
    ClaimIndex items;
    // 남기는 만들기의 객체다.
    HashMap<ObjectHandle, bool> adopted;
    // 남기는 만들기가 객체를 담은 목록 자리다(에셋 안 객체 — 63.4절).
    ClaimIndex holding;
    Array<Candidate> candidates;
    Array<Slot> slots;
    Array<StepClaim> scratch;
    Array<RefusedReversal> refused;
    usize lowest = 0;
    bool anyChosen = false;
    // 고른 거래에 만들기가 있다(남는 참조를 봐야 한다).
    bool choosesCreation = false;
    bool grew = false;
    ErrorCode error = ErrorCode::None;
};

Result<void> TransactionHistory::CheckReversalEntry() const noexcept {
    if (auto idle = CheckIdle(); !idle) {
        return idle;
    }

    if (openEditCount_ != 0) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    return registry_.CheckEditEntry(access_);
}

Result<void> TransactionHistory::PlanReversal(Span<const uint64> ids, const ReversalFilter& filter,
                                              ReversalPlan& plan) noexcept {
    plan.items.Clear();
    plan.refused.Clear();
    plan.reversible = 0;
    if (auto entered = CheckReversalEntry(); !entered) {
        return entered;
    }

    ReversalWork work(*this);
    if (auto built = work.Build(ids, filter); !built) {
        return built;
    }

    if (auto reserved = plan.items.TryReserve(work.items.Entries().Size()); !reserved) {
        return reserved;
    }

    for (const ClaimIndex::Entry& entry : work.items.Entries()) {
        const ReversalKeep keep = static_cast<ReversalKeep>(entry.value);
        plan.reversible += keep == ReversalKeep::None ? 1 : 0;
        (void)plan.items.TryPushBack(
            ReversalItem{entry.claim.object, entry.claim.field, keep, entry.flag});
    }

    plan.refused = Move(work.refused);
    return Result<void>::Success();
}

Result<void> TransactionHistory::AppendReversals(Span<const uint64> ids,
                                                 Array<uint64>& out) const noexcept {
    HashMap<uint64, bool> sources(allocator_);
    const usize before = out.Size();
    for (usize at = 0; at < UndoCount(); ++at) {
        const Transaction& transaction = *transactions_[at];
        bool isChosen = false;
        for (const uint64 id : ids) {
            isChosen = isChosen || id == transaction.Id();
        }

        bool reverses = false;
        for (const TransactionStepLink& link : transaction.steps_) {
            if (link.Shared().UseCount() < 2) {
                continue;
            }

            const uint64 key = ReversalWork::KeyOf(link);
            if (isChosen) {
                if (auto added = sources.InsertOrAssign(key, link.reversed); !added) {
                    static_cast<void>(out.TryResize(before));
                    return Result<void>::Failure(added.Error());
                }
            } else if (const bool* source = sources.Find(key); source != nullptr) {
                reverses = reverses || *source != link.reversed;
            }
        }

        if (reverses) {
            if (auto added = out.TryPushBack(transaction.Id()); !added) {
                static_cast<void>(out.TryResize(before));
                return added;
            }
        }
    }

    return Result<void>::Success();
}

Result<ReversalOutcome> TransactionHistory::Reverse(Span<const uint64> ids,
                                                    const ReversalFilter& filter, StringView title,
                                                    StringView context) noexcept {
    using Outcome = Result<ReversalOutcome>;
    if (auto entered = CheckReversalEntry(); !entered) {
        return Outcome::Failure(entered.Error());
    }

    if (exclusive_) {
        return Outcome::Failure(ErrorCode::Busy);
    }

    ReversalWork work(*this);
    if (auto built = work.Build(ids, filter); !built) {
        return Outcome::Failure(built.Error());
    }

    ReversalOutcome outcome;
    for (const ClaimIndex::Entry& entry : work.items.Entries()) {
        const bool reversed = static_cast<ReversalKeep>(entry.value) == ReversalKeep::None;
        ++(reversed ? outcome.reversed : outcome.kept);
    }

    // 새 거래의 단계와 패키지를 먼저 만든다. Begin이 원래 거래를 밀어낼 수 있다.
    Array<TransactionStepLink> steps(allocator_);
    Array<TransactionPackage> packages(allocator_);
    uint64 oldest = nextId_;
    Result<void> prepared = steps.TryReserve(work.candidates.Size());
    for (ReversalWork::Candidate& candidate : work.candidates) {
        if (candidate.taken == 0 || !prepared) {
            continue;
        }

        prepared = work.Split(candidate);
        if (!prepared) {
            break;
        }

        (void)steps.TryPushBack(TransactionStepLink(candidate.step, !candidate.reversed));
        const Transaction& source = *transactions_[candidate.transaction];
        oldest = math::Min(oldest, source.oldestSource_);
        for (const TransactionPackage& package : source.packages_) {
            bool known = false;
            for (const TransactionPackage& added : packages) {
                known = known || added.package == package.package;
            }

            // 되돌린 쪽은 디스크와 다르다고 본다. 적용이 지금 상태와 맞바꾸므로 undo하면 지금
            // 상태로 돌아간다.
            PackageDirtyState state;
            if (prepared && !known && tracker_ != nullptr && TrackerState(package.package, state)) {
                prepared =
                    packages.TryPushBack(TransactionPackage{package.package, true, state.saves});
            }
        }
    }

    if (!prepared) {
        return Outcome::Failure(prepared.Error());
    }

    if (steps.IsEmpty()) {
        return Outcome::Success(outcome);
    }

    auto begun = Begin(title, context);
    if (!begun) {
        return Outcome::Failure(begun.Error());
    }

    const uint64 id = begun.Value();
    // Started를 들은 쪽이 거래에 단계를 더했을 수 있다. 그 뒤에 잇는다.
    Transaction* transaction = depth_ > 0 && openId_ == id ? Open() : nullptr;
    if (transaction == nullptr) {
        return Outcome::Failure(ErrorCode::Busy);
    }

    const bool clean = transaction->steps_.IsEmpty();
    if (clean) {
        transaction->steps_ = Move(steps);
        transaction->packages_ = Move(packages);
        transaction->oldestSource_ = math::Min(oldest, id);
    }

    auto applied =
        clean ? Apply(*transaction, true) : Result<TransactionOutcome>::Failure(ErrorCode::Busy);
    if (!applied) {
        // 아무것도 쓰지 않았다. 빈 거래는 End가 버리고 redo 목록을 되살린다.
        if (clean) {
            transaction->steps_.Clear();
            transaction->packages_.Clear();
        }

        (void)End(id);
        return Outcome::Failure(applied.Error());
    }

    outcome.applied = applied.Value();
    const bool failed =
        outcome.applied.objects.failed != 0 || outcome.applied.structuralFailed != 0;
    if (failed) {
        Log::Warning(LogEditorBackend,
                     "'{Title}' could not reverse every change and is being cancelled "
                     "({Objects} object(s), {Steps} structural change(s) failed)",
                     title, outcome.applied.objects.failed, outcome.applied.structuralFailed);
        auto canceled = Cancel(id);
        if (!canceled) {
            platform::Fatal("A reversal transaction could not be cancelled");
        }

        outcome.canceled = true;
        outcome.stuck = canceled.Value().structuralFailed != 0;
        outcome.transaction = outcome.stuck ? id : 0;
        outcome.kept += outcome.reversed;
        outcome.reversed = 0;
        return Outcome::Success(outcome);
    }

    const Array<ObjectHandle> revived = Move(revived_);
    const Array<ObjectHandle> removed = Move(removed_);
    if (auto ended = EndApplied(id, revived.View(), removed.View(), contentApplied_); !ended) {
        platform::Fatal("A reversal transaction could not be closed");
    }

    outcome.transaction = id;
    return Outcome::Success(outcome);
}

} // namespace rocks::editor
