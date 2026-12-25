#include "NetFieldChange.h"
#include "NetReplicationLog.h"

#include <NetReplication/NetClientReplication.h>
#include <NetReplication/NetReplicationStats.h>
#include <Object/ObjectRegistry.h>

// 새 객체를 부모부터 끝내고 받은 자리로 옮기는 부분과, 끝내 오지 않는 것을 기다린 객체를 놓는
// 부분이다(Docs/Design/GameNetworking 6.32절). 배치 부분은 NetClientReplicationPartPlace.cpp에
// 있다. 물음의 답(NetPlacementAnswer)은 progress_가 그대로인 동안만 믿는다. 그래서 답이 달라질 수
// 있는 일을 하면 언제나 progress_를 올린다.
namespace rocks::net {

namespace {

// 이만큼 이어서 기다린 객체를 알리고, 떼어 낼 객체면 놓는다.
constexpr uint64 WaitLimitNs = 5'000'000'000;
constexpr uint32 WaitLimitSeconds = 5;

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
        const auto number = static_cast<uint32>(target.key >> 32);
        const Slot* owner = SlotAt(object.Index());
        if (at < range.first || at >= range.first + range.count || number == 0 ||
            owner == nullptr || owner->generation != object.Generation() || owner->discarded) {
            return; // 루트를 버린 것은 부분을 잃은 것이 아니다. 객체가 없다
        }

        const ObjectHandle root = store_.Object(owner->parts[0].ref);
        for (usize index = 0; index < owner->parts.Size(); ++index) {
            const Part& named = owner->parts[index];
            if (PartNumber(*owner, index) == number) {
                // 만든 것을 이쪽 게임이 없앴을 수도 있다.
                lost = lost || named.discarded ||
                       (named.made &&
                        host_->PhaseOf(root, store_.Object(named.ref)) == NetObjectPhase::Ending);
            }
        }
    });

    return lost;
}

void NetClientReplication::RequestPlace(NetObjectId id) noexcept {
    const Working working(*this);
    Slot* slot = FindSlot(id);
    if (failure_ == ErrorCode::None && slot != nullptr && slot->finished && HasPlacement(*slot) &&
        !slot->finalPlace && !IsEnding(*slot)) {
        MarkPlace(id.Index(), *slot);
    }
}

bool NetClientReplication::HasPlacement(const Slot& slot) const noexcept {
    return slot.placement != 0 && slot.parts[slot.placement].made;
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
    if (answer.state != NetPlacementState::Missing || !answer.blocker.IsNull() ||
        part >= slot.parts.Size() || !slot.parts[part].made) {
        return;
    }

    // 이쪽에 없는 객체의 참조는 null로 쓰였으므로 host는 번호를 모른다. 배치 부분은 자기 객체의
    // 부분도 가리킨다.
    const NetObjectId self(index, slot.generation);
    uses_.VisitTargets(slot.parts[part].ref,
                       [&](uint32, const NetReferenceTarget& target) noexcept {
                           if (target.missing && ObjectOf(target) != self) {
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
        PlaceQueuedParts(reach);
        PlaceFinished(reach);
        failed = FinishReadyParts(reach, context) || failed;
        failed = FinishReadyRoots(reach, context) || failed;
        MarkCycleBlockers(reach);
        if (progress_ == before) {
            PassBlockers(reach);
        }

        if (progress_ == before) {
            HoldQueued(reach);
        }

        if (progress_ == before) {
            failed = StartOneOfCycle(reach, context) || failed;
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
                            (placed || IsPartPlace(slot, number));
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
            (!WantsStart(slot) ||
             AskBeforeMoving(reach, index, slot) != NetPlacementState::Ready)) {
            continue;
        }

        failed = StartRoot(reach, index, slot, context) || failed;
    }

    return failed;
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
        const Slot& slot = *FindSlot(queue_[entry]);
        if (!Includes(reach, slot) || !HasWaitingParts(slot)) {
            continue;
        }

        if (PartsAnswer(slot).state == NetPlacementState::Cycle) {
            ReopenCycle(PartsAnswer(slot).blocker);
        }
    }
}

void NetClientReplication::PassBlockers(Reach reach) noexcept {
    for (const uint32 index : queue_) {
        FindSlot(index)->chosen = false;
    }

    uint32 lowest = EverySlot;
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
        lowest = number < lowest ? number : lowest;
        if (blocker.chosen || TraceWait(number).behind) {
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

    if (lowest == EverySlot) {
        return;
    }

    if (!any) {
        FindSlot(lowest)->chosen = true; // 서로 기다린다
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
    } else {
        slot.heldAt = progress_;
    }
}

NetClientReplication::WaitTrace NetClientReplication::TraceWait(uint32 index) noexcept {
    WaitTrace trace;
    trace.last = NetObjectId(index, FindSlot(index)->generation);
    // 계속 복제되는 객체 가운데 아직 끝나지 않은 것을 지났다.
    bool meetsUnfinished = false;
    // 이보다 많이 걸으면 같은 것을 다시 지난 것이다.
    for (usize step = 0; step <= queue_.Size(); ++step) {
        Slot* slot = FindSlot(trace.last);
        if (slot == nullptr) {
            trace.end = WaitEnd::Never;
            return trace;
        }

        if (step != 0) {
            const bool forced = slot->forced && IsUnsettled(*slot);
            trace.meetsForced = trace.meetsForced || forced;
            // 끝나지 않은 것은 forced인 것이 놓인 다음 묶음에야 거기에 붙는다.
            trace.waitsForNext = trace.waitsForNext || (slot->detaching && !slot->forced) ||
                                 (forced && meetsUnfinished);
            meetsUnfinished = meetsUnfinished || (!slot->finished && !slot->detaching);
        }

        if (slot->discarded) {
            trace.end = WaitEnd::Never;
            trace.discarded = true;
            return trace;
        }

        if (!slot->spawned) {
            return trace;
        }

        if (IsEnding(*slot)) {
            trace.end = WaitEnd::Never;
            return trace;
        }

        const bool rootPlaced = slot->finished && (!slot->placePending || !HasPlacement(*slot));
        if (rootPlaced && !HasWaitingParts(*slot)) {
            trace.end = HasWork(*slot) ? WaitEnd::Busy : WaitEnd::Never;
            return trace;
        }

        // 억지로 끝내는 객체는 다 쓰지 못해도 기다리지 않는다.
        const bool writing = (rootPlaced || !slot->finished) && !slot->forced && IsWaiting(*slot);
        if (writing || (!rootPlaced &&
                        (slot->placeTried || !HasPlacement(*slot) || !IsPlacementWritten(*slot)))) {
            return trace;
        }

        const NetPlacementAnswer answer =
            rootPlaced ? PartsAnswer(*slot) : AskPlacement(trace.last.Index(), *slot);
        const Slot* blocker = FindSlot(answer.blocker);
        switch (answer.state) {
        case NetPlacementState::Ready:
            return trace;
        case NetPlacementState::Behind:
            trace.behind = true;
            break;
        case NetPlacementState::Cycle:
            if (blocker == nullptr || !blocker->finished ||
                (!blocker->placePending && !HasWaitingParts(*blocker))) {
                trace.end = WaitEnd::Cycle;
                return trace;
            }

            break;
        case NetPlacementState::Missing:
            if (answer.blocker.IsNull()) {
                trace.end = WaitEnd::Never;
                return trace;
            }

            break;
        }

        trace.last = answer.blocker;
    }

    trace.end = WaitEnd::Cycle;
    return trace;
}

NetClientReplication::WaitReason NetClientReplication::ReasonOf(uint32 index, Slot& slot) noexcept {
    if (!slot.spawned) {
        return slot.discarded ? WaitReason::None : WaitReason::Create;
    }

    if (IsWaiting(slot)) {
        for (const Part& part : slot.parts) {
            if (part.ref.IsValid() && IsUnmade(part)) {
                return WaitReason::Create;
            }
        }

        return WaitReason::Write;
    }

    if (!HasWork(slot)) {
        return WaitReason::None;
    }

    const bool rootWaits = HasPlacement(slot) && (!slot.finished || slot.placePending);
    if (IsEnding(slot) || (!rootWaits && !HasWaitingParts(slot))) {
        return WaitReason::Write;
    }

    switch (rootWaits ? AskPlacement(index, slot).state : PartsAnswer(slot).state) {
    case NetPlacementState::Ready:
        return WaitReason::Place;
    case NetPlacementState::Cycle:
        return WaitReason::Cycle;
    case NetPlacementState::Behind:
    case NetPlacementState::Missing:
        break;
    }

    return WaitReason::Parent;
}

// 끝없이 미루는 객체는 화면에 없거나 옛 값이거나 옛 자리인데 아무 오류도 없다. 한 번은 알린다.
// 한꺼번에 밀린 객체가 많으면 까닭마다 하나만 이름을 적는다.
void NetClientReplication::NoteWaits(uint64 nowNs) noexcept {
    // 뒤의 것은 이쪽에서 버린 부모를 기다리는 객체다.
    constexpr usize Lost = WaitReasonCount;
    uint32 counts[WaitReasonCount + 1]{};
    uint32 examples[WaitReasonCount + 1]{};
    for (const uint32 index : queue_) {
        Slot& slot = *FindSlot(index);
        const WaitReason reason = ReasonOf(index, slot);
        // 만들기·쓰기·옮기기를 오가며 끝내 되지 않는 것도 알린다. 부모를 기다린 시간은 따로 센다.
        // 그것으로 떼어 낼 객체를 놓는다.
        if (slot.waitReason == WaitReason::None ||
            IsParentWait(reason) != IsParentWait(slot.waitReason)) {
            slot.waitingSinceNs = nowNs;
            slot.waitTold = false;
        }

        slot.waitReason = reason;
        if (reason == WaitReason::None || slot.waitTold ||
            nowNs - slot.waitingSinceNs < WaitLimitNs) {
            continue;
        }

        slot.waitTold = true;
        const usize kind =
            IsParentWait(reason) && TraceWait(index).discarded ? Lost : static_cast<usize>(reason);
        examples[kind] = counts[kind] == 0 ? index : examples[kind];
        ++counts[kind];
    }

    for (usize kind = 0; kind < WaitReasonCount; ++kind) {
        if (counts[kind] != 0) {
            ReportWaits(static_cast<WaitReason>(kind), counts[kind], examples[kind]);
        }
    }

    if (counts[Lost] != 0) {
        ReportWaits(WaitReason::Parent, counts[Lost], examples[Lost]);
    }
}

void NetClientReplication::ReportWaits(WaitReason reason, uint32 count, uint32 example) noexcept {
    const StringView type = store_.Type(FindSlot(example)->parts[0].ref)->Schema().Name();
    if (!IsParentWait(reason)) {
        const StringView action = reason == WaitReason::Create  ? "created"
                                  : reason == WaitReason::Write ? "written"
                                                                : "moved to their received place";
        Log::Warning(LogNetRepl,
                     "{Count} objects still cannot be {Action} after {Seconds} seconds. Memory may "
                     "be short, or something keeps them pinned. One is object {Index} of {Type}",
                     count, action, WaitLimitSeconds, example, type);
        return;
    }

    const WaitTrace trace = TraceWait(example);
    const Slot* last = FindSlot(trace.last);
    const StringView lastType =
        last != nullptr ? store_.Type(last->parts[0].ref)->Schema().Name() : StringView("unknown");
    if (trace.discarded) {
        Log::Error(LogNetRepl,
                   "{Count} objects cannot be placed, because the object they are attached to "
                   "failed to start here. One is object {Index} of {Type}, which waits for object "
                   "{Parent} of {ParentType}",
                   count, example, type, trace.last.Index(), lastType);
        return;
    }

    if (trace.end == WaitEnd::Cycle) {
        Log::Warning(LogNetRepl,
                     "{Count} objects cannot be placed after {Seconds} seconds, because they wait "
                     "for each other. One is object {Index} of {Type}. The wait ends at object "
                     "{Parent} of {ParentType}",
                     count, WaitLimitSeconds, example, type, trace.last.Index(), lastType);
        return;
    }

    const StringView state = last == nullptr               ? "has not arrived"
                             : trace.end == WaitEnd::Never ? "is ending or lacks that part"
                                                           : "is not ready";
    Log::Warning(LogNetRepl,
                 "{Count} objects still wait for the object they are attached to after {Seconds} "
                 "seconds. One is object {Index} of {Type}. The wait ends at object {Parent} of "
                 "{ParentType}, which {State}",
                 count, WaitLimitSeconds, example, type, trace.last.Index(), lastType, state);
}

void NetClientReplication::ReleaseOverdue(uint64 nowNs, const NetValueContext& context) noexcept {
    bool any = false;
    for (const uint32 index : queue_) {
        Slot& slot = *FindSlot(index);
        slot.forced = slot.detaching && IsParentWait(slot.waitReason) &&
                      nowNs - slot.waitingSinceNs >= WaitLimitNs;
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
        slot.chosen = false;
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

    if (any) {
        ForceRelease(context);
    }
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

bool NetClientReplication::PlaceForced(const NetValueContext& context) noexcept {
    bool failed = FinishQueued(Reach::Forced, context);
    for (;;) {
        uint32 lowest = EverySlot;
        bool any = false;
        for (const uint32 index : queue_) {
            Slot& slot = *FindSlot(index);
            slot.chosen = false;
            if (!slot.forced || !slot.spawned || !IsUnsettled(slot)) {
                continue;
            }

            lowest = index < lowest ? index : lowest;
            // 함께 놓는 것을 기다리면 그것부터다. 그것이 자리를 잡으면 거기에 붙을 수 있다.
            slot.chosen = !TraceWait(index).meetsForced;
            any = any || slot.chosen;
        }

        if (lowest == EverySlot) {
            return failed;
        }

        FindSlot(lowest)->chosen = FindSlot(lowest)->chosen || !any; // 서로 기다린다
        for (usize entry = 0; entry < queue_.Size();) {
            const uint32 index = queue_[entry];
            Slot& slot = *FindSlot(index);
            if (slot.chosen) {
                slot.chosen = false;
                failed = UseFinalPlace(index, slot, context) || failed;
            }

            // 없앤 것은 대기열에서 빠졌다.
            entry += entry < queue_.Size() && queue_[entry] == index ? 1 : 0;
        }

        failed = FinishQueued(Reach::Forced, context) || failed;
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
    if (!slot.finalPlace && HasPlacement(slot) && host_->UseFinalPlace(id, root)) {
        // host가 바꾼 배치를 받은 값으로 다시 덮지 않는다.
        slot.finalPlace = true;
        uses_.RemoveState(slot.parts[slot.placement].ref);
        store_.KeepDirty(slot.parts[slot.placement].ref, NetFieldMask{});
        return false;
    }

    if (slot.finished) {
        slot.placePending = false; // 지금 자리에 둔다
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
    host_->Destroy(id, root, NetDestroyReason::Reset);
    Drop(index, slot);
    return true;
}

} // namespace rocks::net
