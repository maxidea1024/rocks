#include "NetClientWriteGuard.h"
#include "NetFieldChange.h"
#include "NetReplicationLog.h"

#include <NetReplication/NetClientReplication.h>
#include <NetReplication/NetReplicationStats.h>
#include <Object/ObjectRegistry.h>

// 새 객체를 부모부터 끝내고 받은 자리로 옮기는 부분과, 끝내 오지 않는 것을 기다린 객체를 놓는
// 부분이다(Docs/Design/GameNetworking 6.32절). 배치 부분은 NetClientReplicationPartPlace.cpp에,
// 기다림의 진단은 NetClientReplicationWait.cpp에 있다. 물음의 답(NetPlacementAnswer)은 progress_가
// 그대로인 동안만 믿는다. 그래서 답이 달라질 수 있는 일을 하면 언제나 progress_를 올린다.
namespace rocks::net {

namespace {

// NetReferenceTarget::KeyOf와 짝이다.
NetObjectId ObjectOf(const NetReferenceTarget& target) noexcept {
    NetObjectId object;
    object.value = static_cast<uint32>(target.key);
    return object;
}

} // namespace

NetClientReplication::Slot* NetClientReplication::FindSlot(NetObjectId id) noexcept {
    Slot* slot = FindSlot(id.Index());
    return slot != nullptr && slot->generation == id.Generation() ? slot : nullptr;
}

uint32 NetClientReplication::PlacementTick(NetObjectId id) const noexcept {
    const Slot* slot = FindSlot(id.Index());
    return slot != nullptr && slot->generation == id.Generation() ? slot->placementTick : 0;
}

bool NetClientReplication::IsPlacePending(NetObjectId id) const noexcept {
    const Slot* slot = FindSlot(id.Index());
    return slot != nullptr && slot->generation == id.Generation() && slot->placePending &&
           !slot->passed;
}

bool NetClientReplication::IsPlacementPartLost(NetObjectId id, usize part,
                                               Guid field) const noexcept {
    const Slot* slot = FindSlot(id.Index());
    if (slot == nullptr || slot->generation != id.Generation()) {
        return false;
    }

    const usize place = part != 0 ? part : usize{slot->placement};
    if (place == 0 || place >= slot->parts.Size() || !slot->parts[place].made) {
        return false;
    }

    const NetStateRef ref = slot->parts[place].ref;
    const NetTypeSchema& type = *store_.Type(ref);
    const NetTypeSchema::FieldRange range =
        field != Guid{} ? type.SchemaFields(type.Type().NetFieldIndex(field))
                        : NetTypeSchema::FieldRange{.first = 0, .count = NetMaxSchemaFields};
    bool lost = false;
    uses_.VisitTargets(ref, [&](uint32 at, const NetReferenceTarget& target) noexcept {
        const NetObjectId object = ObjectOf(target);
        const uint32 number = NetReferenceTarget::PartOf(target.key);
        const Slot* owner = SlotAt(object.Index());
        if (at < range.first || at >= range.first + range.count || number == 0 ||
            owner == nullptr || owner->generation != object.Generation() || owner->discarded ||
            owner->parts.IsEmpty()) {
            return; // 루트를 버린 것은 부분을 잃은 것이 아니다. 객체가 없다
        }

        // 놓은 객체는 상태가 없다.
        const auto objectOf = [this, owner](const Part& held) noexcept {
            return owner->kept ? held.kept : store_.Object(held.ref);
        };
        const ObjectHandle root = objectOf(owner->parts[0]);
        for (usize index = 0; index < owner->parts.Size(); ++index) {
            const Part& named = owner->parts[index];
            if (PartNumber(*owner, index) == number) {
                // 만든 것을 이쪽 게임이 없앴을 수도 있다.
                lost =
                    lost || named.discarded ||
                    (named.made && host_->PhaseOf(root, objectOf(named)) == NetObjectPhase::Ending);
            }
        }
    });

    return lost;
}

void NetClientReplication::RequestPlace(NetObjectId id) noexcept {
    const Working working(*this);
    Slot* slot = FindSlot(id);
    if (failure_ == ErrorCode::None && slot != nullptr && slot->finished &&
        HasReceivedPlace(*slot) && !slot->finalPlace && !IsEnding(*slot)) {
        MarkPlace(id.Index(), *slot);
    }
}

bool NetClientReplication::HasPlacement(const Slot& slot) const noexcept {
    return slot.placement != 0 && slot.parts[slot.placement].made;
}

bool NetClientReplication::HasReceivedPlace(const Slot& slot) const noexcept {
    return HasPlacement(slot) && store_.Revision(slot.parts[slot.placement].ref) != 0;
}

bool NetClientReplication::IsPlacementWritten(const Slot& slot) const noexcept {
    return slot.finalPlace || !store_.IsDirty(slot.parts[slot.placement].ref);
}

bool NetClientReplication::IsEnding(const Slot& slot) const noexcept {
    const ObjectHandle root = store_.Object(slot.parts[0].ref);
    return host_->PhaseOf(root, root) == NetObjectPhase::Ending;
}

bool NetClientReplication::WantsPlace(const Slot& slot) const noexcept {
    return slot.finished && slot.placePending && !slot.placeTried && HasPlacement(slot) &&
           IsPlacementWritten(slot) && !IsEnding(slot);
}

bool NetClientReplication::WantsStart(const Slot& slot) const noexcept {
    return slot.spawned && slot.starting && !slot.finished && HasPlacement(slot) &&
           IsPlacementWritten(slot) && !IsEnding(slot);
}

const NetPlacementAnswer& NetClientReplication::AskPlacement(uint32 index, Slot& slot) noexcept {
    // Ready는 믿고 움직이는 답이다. 통지나 frame 사이의 게임 코드가 부모를 없앴을 수 있으므로
    // 언제나 다시 묻는다. 나머지는 옛것이어도 다음 수신 단계까지 더 기다릴 뿐이다.
    if (slot.askedAt == progress_ && slot.answer.state != NetPlacementState::Ready) {
        return slot.answer;
    }

    slot.askedAt = progress_;
    slot.answer =
        host_->PlacementOf(NetObjectId(index, slot.generation), store_.Object(slot.parts[0].ref));
    if (slot.answer.state == NetPlacementState::Behind) {
        const Slot* blocker = FindSlot(slot.answer.blocker);
        // 기다릴 것이 아닌 것을 기다리면 끝나지 않는다.
        if (blocker == nullptr || !blocker->placePending || blocker->passed) {
            slot.answer = NetPlacementAnswer{};
        }
    } else {
        FindMissing(index, slot, slot.placement, slot.answer);
    }

    return slot.answer;
}

void NetClientReplication::FindMissing(uint32 index, const Slot& slot, usize part,
                                       NetPlacementAnswer& answer) const noexcept {
    if (answer.state != NetPlacementState::Missing || !answer.blocker.IsNull() || part == 0 ||
        part >= slot.parts.Size() || !slot.parts[part].made) {
        return;
    }

    // 이쪽에 없는 객체의 참조는 null로 쓰였으므로 host는 번호를 모른다. 배치 부분은 자기 객체의
    // 부분도 가리킨다.
    const NetObjectId self(index, slot.generation);
    uses_.VisitTargets(slot.parts[part].ref,
                       [&](uint32, const NetReferenceTarget& target) noexcept {
                           if (target.missing && !target.placed && ObjectOf(target) != self) {
                               answer.blocker = ObjectOf(target);
                           }
                       });
}

void NetClientReplication::MarkPlace(uint32 index, Slot& slot) noexcept {
    ++progress_;
    if (slot.finished) {
        slot.placePending = true;
        Enqueue(index, slot);
    }
}

bool NetClientReplication::FinishQueued(Reach reach, const NetValueContext& context) noexcept {
    // 다 썼는지는 먼저 정한다. 앞의 것이 실패하면 그것을 가리키던 필드에 표시가 서지만, 다시 쓰는
    // 것은 모두 끝낸 뒤다. 부모가 준비됐는지는 바퀴마다 묻는다.
    ChooseStarts(reach);
    bool failed = false;
    for (;;) {
        const uint64 before = progress_;
        partsAboveLeft_ = false;
        PlaceQueuedParts(reach);
        PlaceFinished(reach);
        failed = FinishReadyParts(reach, context) || failed;
        failed = FinishReadyRoots(reach, context) || failed;
        MarkCycleBlockers(reach);
        if (progress_ == before) {
            PassBlockers(reach);
        }

        // 위의 부분이 끝내 옮겨지지 않는다. 떼기 전에 해야 여기에 붙을 것이 떨어지지 않는다.
        if (progress_ == before && partsAboveLeft_) {
            PassPartsAbove();
            failed = FinishReadyParts(reach, context) || failed;
            failed = FinishReadyRoots(reach, context) || failed;
        }

        if (progress_ == before) {
            HoldQueued(reach);
        }

        if (progress_ == before) {
            failed = StartCycles(reach, context) || failed;
        }

        if (progress_ == before) {
            failed = StartOrphan(reach, context) || failed;
        }

        if (progress_ == before) {
            break;
        }
    }

    bool passed = false;
    for (const uint32 index : queue_) {
        Slot& slot = *FindSlot(index);
        passed = passed || slot.passed;
        slot.starting = false;
        slot.placeTried = false;
        slot.passed = false;
        slot.held = false;
        slot.chosen = false;
        slot.partsHeld = false;
        slot.partsReopened = false;
        for (Part& part : slot.parts) {
            part.starting = false;
            part.passesAbove = false;
        }
    }

    // 지나친 것을 다시 기다리므로 답이 달라진다.
    progress_ += passed ? 1 : 0;
    return failed;
}

void NetClientReplication::ChooseStarts(Reach reach) noexcept {
    const bool forced = reach == Reach::Forced; // 다 쓰지 못한 것도 끝낸다
    for (const uint32 index : queue_) {
        Slot& slot = *FindSlot(index);
        if (!Includes(reach, slot) || !slot.spawned) {
            continue;
        }

        slot.starting = !slot.finished && (forced || !IsWaiting(slot));
        slot.startsAskedAt = 0;
        // 어디에 둘지 모르는 새 부분은 억지로도 끝내지 않는다(GiveUpParts).
        const bool placed = ArePartPlacesWritten(slot);
        for (usize number = slot.baseParts; number < slot.parts.Size(); ++number) {
            Part& part = slot.parts[number];
            part.starting = part.made && !part.finished && (forced || !store_.IsDirty(part.ref)) &&
                            (placed || !part.hasPlace);
        }
    }
}

// 아래의 되풀이들은 도는 동안 대기열이 늘 수 있다.
void NetClientReplication::PlaceFinished(Reach reach) noexcept {
    for (usize entry = 0; entry < queue_.Size(); ++entry) {
        const uint32 index = queue_[entry];
        Slot& slot = *FindSlot(index);
        if (!Includes(reach, slot) || !slot.placePending) {
            continue;
        }

        if (!slot.finished || !HasPlacement(slot) || IsEnding(slot)) {
            slot.placePending = false; // 이쪽 게임이 없앴거나 배치 부분을 잃었다
            ++progress_;
        } else if (WantsPlace(slot) &&
                   AskBeforeMoving(reach, index, slot) == NetPlacementState::Ready) {
            TryPlace(index, slot);
        }
    }
}

void NetClientReplication::TryPlace(uint32 index, Slot& slot) noexcept {
    slot.placeTried = true;
    ++progress_;
    if (IsEnding(slot) ||
        host_->Place(NetObjectId(index, slot.generation), store_.Object(slot.parts[0].ref))) {
        slot.placePending = false;
        if (!IsEnding(slot)) {
            NoteStep("placed", NetObjectId(index, slot.generation));
        }
    }
}

bool NetClientReplication::FinishReadyParts(Reach reach, const NetValueContext& context) noexcept {
    bool failed = false;
    for (usize entry = 0; entry < queue_.Size(); ++entry) {
        const uint32 index = queue_[entry];
        Slot& slot = *FindSlot(index);
        if (Includes(reach, slot) && slot.finished) {
            failed = FinishParts(reach, index, slot, context) || failed;
        }
    }

    return failed;
}

bool NetClientReplication::FinishReadyRoots(Reach reach, const NetValueContext& context) noexcept {
    bool failed = false;
    for (usize entry = 0; entry < queue_.Size(); ++entry) {
        const uint32 index = queue_[entry];
        Slot& slot = *FindSlot(index);
        if (!Includes(reach, slot) || !slot.spawned || slot.finished || !slot.starting) {
            continue;
        }

        // 이쪽 게임이 없앤 객체는 기다릴 것이 없다. 끝내며 대기열에서 나간다.
        if (HasPlacement(slot) && !IsEnding(slot) &&
            (!WantsStart(slot) || AskBeforeMoving(reach, index, slot) != NetPlacementState::Ready ||
             (!IsEnding(slot) && WaitsForPartsAbove(slot.parts[0], slot.answer)))) {
            continue;
        }

        failed = StartRoot(reach, index, slot, context) || failed;
    }

    return failed;
}

// 없애기로 한 새 객체 하나다. 기다리는 부모가 함께 없어졌으면 새 자리는 오지 않는다. 시작하지
// 않으면 받은 RPC가 돌지 못하므로 자리를 모르는 채 시작한다. 다른 것이 모두 나아가지 못할 때만
// 한다.
bool NetClientReplication::StartOrphan(Reach reach, const NetValueContext& context) noexcept {
    if (doomedCount_ == 0 || orphans_ == Orphans::None || !host_->HasStarted()) {
        return false;
    }

    const auto canStart = [&](const Slot* slot) noexcept {
        return slot != nullptr && slot->doomed && Includes(reach, *slot) && WantsStart(*slot);
    };
    uint32 chosen = 0;
    if (orphans_ == Orphans::One) {
        chosen = canStart(FindSlot(orphan_)) ? orphan_ : 0;
    } else {
        for (const uint32 index : queue_) {
            if (canStart(FindSlot(index))) {
                chosen = index;
                break;
            }
        }
    }

    // 위의 것이 먼저 시작하면 이것은 제자리에서 시작한다. 고리면 몇 번 돌고 만다.
    for (usize step = 0; chosen != 0 && step < queue_.Size(); ++step) {
        const NetObjectId above = AskPlacement(chosen, *FindSlot(chosen)).blocker;
        if (!canStart(FindSlot(above))) {
            break;
        }

        chosen = above.Index();
    }

    if (chosen == 0) {
        return false;
    }

    Slot& slot = *FindSlot(chosen);
    NoteStep("started without its parent", NetObjectId(chosen, slot.generation));
    return StartRoot(reach, chosen, slot, context);
}

bool NetClientReplication::StartRoot(Reach reach, uint32 index, Slot& slot,
                                     const NetValueContext& context) noexcept {
    bool failed = FinishRoot(index, slot, context);
    if (!slot.finished) {
        return failed; // 끝내지 못해 버렸다
    }

    if (HasPlacement(slot)) {
        // 끝내는 동안 게임 코드가 옮겼거나 루트를 바꿨을 수 있다. 부모를 없앴거나 거꾸로 붙였으면
        // 다음 바퀴에 다시 본다.
        slot.placePending = true;
        if (WantsPlace(slot) && AskBeforeMoving(reach, index, slot) == NetPlacementState::Ready) {
            TryPlace(index, slot);
        }
    }

    // 부분도 같다. 새 부분은 이미 옮긴 것에 붙는다.
    MarkParts(index, slot);
    TryPlaceParts(index, slot);
    return FinishParts(reach, index, slot, context) || failed;
}

void NetClientReplication::MarkCycleBlockers(Reach reach) noexcept {
    for (usize entry = 0; entry < queue_.Size(); ++entry) {
        const uint32 index = queue_[entry];
        Slot& slot = *FindSlot(index);
        if (!Includes(reach, slot) || (!WantsPlace(slot) && !WantsStart(slot)) ||
            AskPlacement(index, slot).state != NetPlacementState::Cycle) {
            continue;
        }

        ReopenCycle(slot.answer.blocker);
    }

    for (usize entry = 0; partPlacementType_ != TypeId{} && entry < queue_.Size(); ++entry) {
        const uint32 index = queue_[entry];
        const Slot& slot = *FindSlot(index);
        if (!Includes(reach, slot) || !HasWaitingParts(slot) || IsEnding(slot) ||
            PartsAnswer(slot).state != NetPlacementState::Cycle) {
            continue;
        }

        // 부분마다 막은 것이 다를 수 있다. 답 하나만 보면 나머지가 가려진다.
        for (usize number = slot.baseParts; number < slot.parts.Size(); ++number) {
            const Part& part = slot.parts[number];
            if (!part.placePending || store_.IsDirty(part.ref)) {
                continue;
            }

            const NetPlacementAnswer answer = AskPart(index, slot, number);
            if (answer.state == NetPlacementState::Cycle) {
                ReopenCycle(answer.blocker);
            }
        }
    }
}

void NetClientReplication::PassBlockers(Reach reach) noexcept {
    for (const uint32 index : queue_) {
        FindSlot(index)->chosen = false;
    }

    const uint64 round = ++chooseSerial_;
    candidates_.Clear();
    bool any = false;
    for (usize entry = 0; entry < queue_.Size(); ++entry) {
        const uint32 index = queue_[entry];
        Slot& slot = *FindSlot(index);
        if (!Includes(reach, slot) || (!WantsPlace(slot) && !WantsStart(slot)) ||
            AskPlacement(index, slot).state != NetPlacementState::Behind) {
            continue;
        }

        const uint32 number = slot.answer.blocker.Index();
        Slot& blocker = *FindSlot(number);
        if (blocker.candidateIn == round) {
            continue;
        }

        blocker.candidateIn = round;
        const WaitTrace trace = TraceWait(number, WaitFrom::Root);
        AddCandidate(number, trace.reached);
        if (trace.behind) {
            continue; // 위의 것이 먼저다
        }

        // 고리에 막혔고 그 고리의 다른 쪽이 오지 않은 부모를 기다리면, 그것을 떼어 고리부터 푼다.
        if (WantsPlace(blocker) &&
            AskPlacement(number, blocker).state == NetPlacementState::Cycle) {
            const NetObjectId other = blocker.answer.blocker;
            Slot* waiting = FindSlot(other);
            const uint64 before = progress_;
            if (waiting != nullptr && WantsPlace(*waiting) &&
                AskPlacement(other.Index(), *waiting).state == NetPlacementState::Missing) {
                TryHold(other.Index(), *waiting);
            }

            if (progress_ != before) {
                return;
            }
        }

        blocker.chosen = true;
        any = true;
    }

    // 모두 위의 것을 기다리면 서로 기다리는 것이다.
    if (!any && !ChooseFromCycles(WaitFrom::Root)) {
        return;
    }

    for (const uint32 index : queue_) {
        Slot& slot = *FindSlot(index);
        slot.passed = slot.passed || slot.chosen;
    }

    ++progress_;
}

void NetClientReplication::HoldQueued(Reach reach) noexcept {
    for (usize entry = 0; entry < queue_.Size(); ++entry) {
        const uint32 index = queue_[entry];
        Slot& slot = *FindSlot(index);
        // 앞의 것을 떼어 이제 옮길 수 있게 된 것은 떼지 않는다.
        if (Includes(reach, slot) && WantsPlace(slot) &&
            AskPlacement(index, slot).state != NetPlacementState::Ready) {
            TryHold(index, slot);
        }

        if (Includes(reach, slot)) {
            TryHoldParts(index, slot);
        }
    }
}

void NetClientReplication::TryHold(uint32 index, Slot& slot) noexcept {
    if (slot.held || slot.heldAt == progress_) {
        return;
    }

    slot.held = true;
    if (host_->Hold(NetObjectId(index, slot.generation), store_.Object(slot.parts[0].ref))) {
        ++progress_;
        NoteStep("held", NetObjectId(index, slot.generation));
    } else {
        slot.heldAt = progress_;
    }
}

void NetClientReplication::ReleaseOverdue(const NetValueContext& context) noexcept {
    bool any = false;
    for (const uint32 index : queue_) {
        Slot& slot = *FindSlot(index);
        slot.forced = slot.detaching && IsParentWait(slot.waitReason) &&
                      waitClock_.Now().NsSince(slot.waitCountedFrom) >= WaitLimitNs;
        any = any || slot.forced;
    }

    if (!any) {
        return;
    }

    ++progress_; // 이 묶음의 통지가 기다림을 풀었을 수 있다
    for (const uint32 index : queue_) {
        Slot& slot = *FindSlot(index);
        slot.chosen = slot.forced && TraceWait(index).end != WaitEnd::Busy;
    }

    for (const uint32 index : queue_) {
        Slot& slot = *FindSlot(index);
        slot.forced = slot.chosen;
    }

    // 함께 놓을 것을 더 기다린다. 먼저 놓으면 곧 자리를 잡을 부모에게 붙지 못한다.
    for (bool changed = true; changed;) {
        changed = false;
        for (const uint32 index : queue_) {
            Slot& slot = *FindSlot(index);
            if (slot.forced && TraceWait(index).waitsForNext) {
                slot.forced = false;
                changed = true;
            }
        }
    }

    any = false;
    for (const uint32 index : queue_) {
        any = any || FindSlot(index)->forced;
    }

    if (any || ForceOneOfCycle()) {
        ForceRelease(context);
    }
}

// 고른 것들이 끝나지 않은 다른 객체를 사이에 두고 서로를 기다리면 모두 미룬다. 고리마다 하나를 먼저
// 놓는다.
bool NetClientReplication::ForceOneOfCycle() noexcept {
    for (const uint32 index : queue_) {
        Slot& slot = *FindSlot(index);
        slot.forced = slot.chosen;
        slot.chosen = false;
    }

    candidates_.Clear();
    for (const uint32 index : queue_) {
        if (!FindSlot(index)->forced) {
            continue;
        }

        // 고르지 않은 떼어 낼 것을 기다리면 그것의 때가 온다.
        if (const WaitTrace trace = TraceWait(index); !trace.meetsUnforced) {
            AddCandidate(index, trace.reached);
        }
    }

    const bool any = ChooseFromCycles(WaitFrom::Object);
    for (const uint32 index : queue_) {
        Slot& slot = *FindSlot(index);
        slot.forced = slot.chosen;
    }

    return any;
}

void NetClientReplication::MarkForced(uint32 index) noexcept {
    for (const uint32 entry : queue_) {
        Slot& slot = *FindSlot(entry);
        slot.forced = slot.detaching && (index == EverySlot || index == entry);
    }
}

void NetClientReplication::ForceRelease(const NetValueContext& context) noexcept {
    ++progress_; // 앞의 통지에서 게임 코드가 돌았다
    // 걸음마다 모든 객체를 지난다. 한 객체의 통지가 돌 때 다른 객체도 끝나 있어야 한다.
    for (usize entry = 0; entry < queue_.Size();) {
        const uint32 index = queue_[entry];
        Slot& slot = *FindSlot(index);
        if (slot.forced && !slot.spawned) {
            ReportUnfinished(index, slot, context);
            Drop(index, slot);
        } else {
            ++entry;
        }
    }

    const bool failed = PlaceForced(context);
    for (usize entry = 0; entry < queue_.Size();) {
        const uint32 index = queue_[entry];
        Slot& slot = *FindSlot(index);
        if (slot.forced && !slot.spawned) {
            Drop(index, slot); // 끝내지 못했다
        } else {
            ++entry;
        }
    }

    const bool overwritten = CheckFirstValues(Reach::Forced, context);
    if (failed || overwritten) {
        WriteQueued(Reach::Forced, context);
        (void)PlaceForced(context); // 다시 쓴 것이 배치일 수 있다. 새로 끝낼 것은 없다
    }

    for (const uint32 index : queue_) {
        Slot& slot = *FindSlot(index);
        if (!slot.forced) {
            continue;
        }

        if (HasWork(slot) || slot.unplaced || slot.partsUnplaced) {
            ReportUnfinished(index, slot, context);
        }

        CloseChanges(slot);
    }

    TellChanges(Reach::Forced);
    TellRoles(Reach::Forced);
    for (usize entry = 0; entry < queue_.Size();) {
        const uint32 index = queue_[entry];
        Slot& slot = *FindSlot(index);
        if (slot.forced) {
            Release(index, slot, context);
        } else {
            ++entry;
        }
    }
}

bool NetClientReplication::FinishForced(const NetValueContext& context) noexcept {
    // 없앤 것이 있을 때만 다시 한다. 그래서 끝난다.
    bool failed = false;
    while (FinishQueued(Reach::Forced, context)) {
        failed = true;
        WriteQueued(Reach::Forced, context);
    }

    return failed;
}

bool NetClientReplication::PlaceForced(const NetValueContext& context) noexcept {
    bool failed = FinishForced(context);
    for (;;) {
        candidates_.Clear();
        bool any = false;
        for (const uint32 index : queue_) {
            Slot& slot = *FindSlot(index);
            slot.chosen = false;
            if (!slot.forced || !slot.spawned || !IsUnsettled(slot)) {
                continue;
            }

            // 함께 놓는 것을 기다리면 그것부터다. 그것이 자리를 잡으면 거기에 붙을 수 있다.
            const WaitTrace trace = TraceWait(index);
            AddCandidate(index, trace.reached);
            slot.chosen = !trace.meetsForced;
            any = any || slot.chosen;
        }

        // 서로 기다리면 고리마다 하나다. 거기에 매달린 것을 고르면 붙을 곳을 잃는다.
        if (!any && !ChooseFromCycles(WaitFrom::Object)) {
            return failed;
        }

        bool removed = false;
        for (usize entry = 0; entry < queue_.Size();) {
            const uint32 index = queue_[entry];
            Slot& slot = *FindSlot(index);
            if (slot.chosen) {
                slot.chosen = false;
                removed = UseFinalPlace(index, slot, context) || removed;
            }

            // 없앤 것은 대기열에서 빠졌다.
            entry += entry < queue_.Size() && queue_[entry] == index ? 1 : 0;
        }

        // 없앤 부분에 붙으려던 것은 그 루트에 붙을 수 있다. 다시 써야 그렇게 본다.
        if (removed) {
            WriteQueued(Reach::Forced, context);
        }

        failed = FinishForced(context) || removed || failed;
    }
}

bool NetClientReplication::UseFinalPlace(uint32 index, Slot& slot,
                                         const NetValueContext& context) noexcept {
    if (slot.finished && !slot.placePending) {
        return GiveUpParts(index, slot); // 루트는 자리를 잡았다
    }

    const NetObjectId id(index, slot.generation);
    const ObjectHandle root = store_.Object(slot.parts[0].ref);
    ++progress_;
    slot.unplaced = true;
    bool usesFinal = false;
    if (!slot.finalPlace && HasPlacement(slot)) {
        const NetClientWriteGuard::Pause ours(writeGuard_.Get());
        usesFinal = host_->UseFinalPlace(id, root);
    }

    if (usesFinal) {
        NoteStep("took the last place of", id);
        // host가 바꾼 배치를 받은 값으로 다시 덮지 않는다.
        slot.finalPlace = true;
        uses_.RemoveState(slot.parts[slot.placement].ref);
        store_.KeepDirty(slot.parts[slot.placement].ref, NetFieldMask{});
        return false;
    }

    if (slot.finished) {
        slot.placePending = false; // 지금 자리에 둔다
        NoteStep("left in place", id);
        return false;
    }

    // 어디에 둘지 모르는 객체를 원점에 보이지 않는다.
    if (context.stats != nullptr) {
        context.stats->Add(StatReplDetachedUnfinished);
    }

    Log::Warning(LogNetRepl,
                 "Object {Index} of {Type} should have been kept, but the object it is attached to "
                 "did not arrive and its last place is unknown. It is removed",
                 index, store_.Type(slot.parts[0].ref)->Schema().Name());
    UnwatchParts(slot);
    host_->Destroy(id, root, NetDestroyReason::Reset);
    NoteStep("gave up", id);
    Drop(index, slot);
    return true;
}

} // namespace rocks::net
