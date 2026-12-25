#include "NetReplicationLog.h"

#include <NetReplication/NetClientReplication.h>

// 실행 중에 더한 배치 부분으로 다른 부분을 옮기고, 새 부분을 붙을 곳이 준비된 뒤에 끝내게 한다
// (Docs/Design/GameNetworking 6.35절). 되풀이의 차례는 NetClientReplicationPlace.cpp의
// FinishQueued가 정한다. 옮길 표시는 부분마다 있고, 옮긴 것이 있을 때에만 progress_가 오른다.
// 그래서 되풀이가 끝난다.
namespace rocks::net {

bool NetClientReplication::WantsPartPlaces(NetObjectId id) const noexcept {
    const Slot* slot = FindSlot(id.Index());
    return slot != nullptr && slot->generation == id.Generation() && slot->finished &&
           slot->partsTriedAt != progress_ && HasPendingParts(*slot);
}

void NetClientReplication::RequestPlaceParts(NetObjectId id) noexcept {
    const Working working(*this);
    Slot* slot = FindSlot(id);
    if (failure_ == ErrorCode::None && slot != nullptr && slot->finished && !IsEnding(*slot)) {
        MarkParts(id.Index(), *slot);
    }
}

bool NetClientReplication::IsPartPlace(const Slot& slot, usize number) const noexcept {
    return partPlacementType_ != TypeId{} && number >= slot.baseParts &&
           slot.parts[number].ref.IsValid() &&
           store_.Type(slot.parts[number].ref)->Type().Id() == partPlacementType_;
}

bool NetClientReplication::IsPartPlacePending(NetObjectId id, usize part) const noexcept {
    const Slot* slot = FindSlot(id.Index());
    if (slot == nullptr || slot->generation != id.Generation() || part >= slot->parts.Size()) {
        return false;
    }

    return part != 0 ? slot->parts[part].placePending : HasPendingParts(*slot);
}

bool NetClientReplication::HasPendingParts(const Slot& slot) const noexcept {
    for (usize number = slot.baseParts; number < slot.parts.Size(); ++number) {
        if (slot.parts[number].placePending) {
            return true;
        }
    }

    return false;
}

bool NetClientReplication::ArePartPlacesWritten(const Slot& slot) const noexcept {
    for (usize number = slot.baseParts; number < slot.parts.Size(); ++number) {
        const Part& part = slot.parts[number];
        // 떼어 낼 객체의 덜 받은 것은 다시 오지 않는다(LacksPartPlace).
        const bool awaited = !part.discarded && (part.received || !slot.detaching);
        if (awaited && IsPartPlace(slot, number) && (!part.made || store_.IsDirty(part.ref))) {
            return false;
        }
    }

    return true;
}

bool NetClientReplication::LacksPartPlace(const Slot& slot) const noexcept {
    for (usize number = slot.baseParts; slot.detaching && number < slot.parts.Size(); ++number) {
        const Part& part = slot.parts[number];
        if (IsPartPlace(slot, number) && !part.received && !part.discarded) {
            return true;
        }
    }

    return false;
}

bool NetClientReplication::HasWaitingParts(const Slot& slot) const noexcept {
    for (usize number = slot.baseParts; slot.finished && number < slot.parts.Size(); ++number) {
        const Part& part = slot.parts[number];
        if (part.placePending || (part.made && !part.finished)) {
            return true;
        }
    }

    return false;
}

bool NetClientReplication::IsUnsettled(const Slot& slot) const noexcept {
    return !slot.finished || slot.placePending || HasWaitingParts(slot);
}

const NetPlacementAnswer& NetClientReplication::PartsAnswer(const Slot& slot) const noexcept {
    // 옮길 것이 메모리만 기다리면 끝낼 것의 까닭이 더 알려 준다. 옮길 것을 잃었으면 그 답은
    // 옛것이다.
    return HasPendingParts(slot) && slot.partsAnswer.state != NetPlacementState::Ready
               ? slot.partsAnswer
               : slot.startsAnswer;
}

void NetClientReplication::MarkParts(uint32 index, Slot& slot) noexcept {
    bool any = false;
    for (usize number = slot.baseParts; number < slot.parts.Size(); ++number) {
        Part& part = slot.parts[number];
        if (part.made && IsPartPlace(slot, number)) {
            part.placePending = true;
            any = true;
        }
    }

    if (any) {
        ++progress_;
        Enqueue(index, slot);
    }
}

void NetClientReplication::PlaceQueuedParts(Reach reach) noexcept {
    for (usize entry = 0; entry < queue_.Size(); ++entry) {
        const uint32 index = queue_[entry];
        Slot& slot = *FindSlot(index);
        if (Includes(reach, slot)) {
            TryPlaceParts(index, slot);
        }
    }
}

void NetClientReplication::TryPlaceParts(uint32 index, Slot& slot) noexcept {
    if (!slot.finished || slot.partsTriedAt == progress_ || !HasPendingParts(slot)) {
        return;
    }

    slot.partsTriedAt = progress_;
    slot.partsAnswer = NetPlacementAnswer{};
    slot.partsFailed = false;
    if (IsEnding(slot)) {
        for (Part& part : slot.parts) {
            part.placePending = false;
        }

        ++progress_;
        return;
    }

    // 다 쓰지 못한 것은 쓴 뒤에 옮긴다.
    NetFieldMask parts;
    for (usize number = slot.baseParts; number < slot.parts.Size(); ++number) {
        if (slot.parts[number].placePending && !store_.IsDirty(slot.parts[number].ref)) {
            parts.Set(number);
        }
    }

    if (parts.IsEmpty()) {
        return;
    }

    const NetPartsPlaced placed = host_->PlaceParts(NetObjectId(index, slot.generation),
                                                    store_.Object(slot.parts[0].ref), parts);
    bool moved = false;
    bool left = false;
    for (usize number = slot.baseParts; number < slot.parts.Size(); ++number) {
        if (parts.Test(number)) {
            slot.parts[number].placePending = !placed.done.Test(number);
            if (placed.done.Test(number)) {
                NoteStep("placed", NetObjectId(index, slot.generation), number);
            }

            moved = moved || placed.done.Test(number);
            left = left || slot.parts[number].placePending;
        }
    }

    if (left) {
        slot.partsAnswer = placed.waiting;
        slot.partsFailed = placed.failed;
        FindMissing(index, slot, placed.waiting.part, slot.partsAnswer);
    }

    if (moved) {
        // 한 객체 안의 차례는 host가 정했다. 남은 것은 다른 객체가 달라져야 다시 해 본다.
        ++progress_;
        slot.partsTriedAt = progress_;
    }
}

void NetClientReplication::TryHoldParts(uint32 index, Slot& slot) noexcept {
    // 앞의 것을 떼어 이제 옮길 수 있게 된 것은 떼지 않는다.
    TryPlaceParts(index, slot);
    if (slot.partsHeld || slot.partsHeldAt == progress_ || !slot.finished ||
        slot.partsAnswer.state == NetPlacementState::Ready || IsEnding(slot)) {
        return;
    }

    NetFieldMask parts;
    for (usize number = slot.baseParts; number < slot.parts.Size(); ++number) {
        if (slot.parts[number].placePending && !store_.IsDirty(slot.parts[number].ref)) {
            parts.Set(number);
        }
    }

    if (parts.IsEmpty()) {
        return;
    }

    slot.partsHeld = true;
    if (host_->HoldParts(NetObjectId(index, slot.generation), store_.Object(slot.parts[0].ref),
                         parts)) {
        ++progress_;
        NoteStep("held the parts of", NetObjectId(index, slot.generation));
    } else {
        slot.partsHeldAt = progress_;
    }
}

bool NetClientReplication::TryPlaceFirst(Reach reach, NetObjectId id) noexcept {
    Slot* other = FindSlot(id);
    if (other == nullptr || !Includes(reach, *other) || !WantsPartPlaces(id)) {
        return false;
    }

    // 해 본 것으로 적히거나 진행한다. 그래서 다시 묻는 것이 끝난다.
    TryPlaceParts(id.Index(), *other);
    return true;
}

NetPlacementState NetClientReplication::AskBeforeMoving(Reach reach, uint32 index,
                                                        Slot& slot) noexcept {
    while (!IsEnding(slot)) {
        const NetPlacementAnswer& answer = AskPlacement(index, slot);
        if (answer.state != NetPlacementState::Ready || !TryPlaceFirst(reach, answer.placeFirst)) {
            return answer.state;
        }
    }

    return NetPlacementState::Ready; // 게임 코드가 없앴다. 기다릴 것이 없다
}

bool NetClientReplication::WaitsForPartsAbove(const NetPlacementAnswer& answer) noexcept {
    if (!answer.partsAbove) {
        return false;
    }

    if (passPartsAbove_) {
        passPartsAbove_ = false; // 하나만 보낸다. 그것이 막힌 부분을 풀 수도 있다
        return false;
    }

    partsAboveLeft_ = true;
    return true;
}

bool NetClientReplication::IsPartReady(Reach reach, uint32 index, Slot& slot,
                                       usize number) noexcept {
    if (partPlacementType_ == TypeId{} || IsPartPlace(slot, number)) {
        return true;
    }

    const NetObjectId id(index, slot.generation);
    while (!IsEnding(slot)) {
        // 통지에서 잃은 것을 가리키던 배치는 다시 써야 한다.
        if (!ArePartPlacesWritten(slot)) {
            return false;
        }

        // 붙을 곳이 이번 바퀴에 준비되었으면 아직 옮기지 않았다.
        TryPlaceParts(index, slot);
        if (IsEnding(slot)) {
            break;
        }

        if (HasPendingParts(slot) && slot.partsFailed) {
            return false;
        }

        const NetPlacementAnswer answer = AskPart(index, slot, number);
        if (answer.state != NetPlacementState::Ready) {
            slot.startsAnswer = answer;
            return false;
        }

        if (!TryPlaceFirst(reach, answer.placeFirst) && !WantsPartPlaces(id)) {
            const bool waits = WaitsForPartsAbove(answer);
            slot.startsAskedAt = waits ? 0 : slot.startsAskedAt; // 진행이 없어도 다시 묻는다
            return !waits;
        }
    }

    return true;
}

// 예: 새 객체 A의 새 부분이 멀리 있는 C에 붙고, 새 객체 B가 그 부분에, A의 루트가 B에 붙었다.
// 붙은 것에는 고리가 없지만 A의 부분은 A가 끝나야 시작한다.
bool NetClientReplication::StartOneOfCycle(Reach reach, const NetValueContext& context) noexcept {
    uint32 chosen = EverySlot;
    for (usize entry = 0; partPlacementType_ != TypeId{} && entry < queue_.Size(); ++entry) {
        const uint32 index = queue_[entry];
        const Slot& slot = *FindSlot(index);
        const StartHelp help =
            Includes(reach, slot) && WantsStart(slot) ? StartUnblocks(index) : StartHelp::None;
        if (help == StartHelp::Alone) {
            chosen = index;
            break;
        }

        chosen = help == StartHelp::WithOthers && chosen == EverySlot ? index : chosen;
    }

    if (chosen == EverySlot) {
        return false;
    }

    Slot& slot = *FindSlot(chosen);
    Log::Warning(LogNetRepl,
                 "Object {Index} of {Type} starts before it is placed, because it and the "
                 "object it is attached to wait for each other. It is moved right after",
                 chosen, store_.Type(slot.parts[0].ref)->Schema().Name());
    return StartRoot(reach, chosen, slot, context);
}

void NetClientReplication::ReopenCycle(NetObjectId blocker) noexcept {
    Slot* other = FindSlot(blocker);
    if (other == nullptr || !other->finished || IsEnding(*other)) {
        return;
    }

    // 옮기기를 포기한 것에 다시 표시하면 놓는 되풀이가 끝나지 않는다(PlaceForced).
    if (!other->placePending && !other->placeTried && !other->unplaced && HasPlacement(*other)) {
        MarkPlace(blocker.Index(), *other);
    }

    // 이미 표시된 부분이 있어도 한다. 어긋난 것은 다른 부분일 수 있다.
    if (!other->partsReopened && !other->partsUnplaced) {
        other->partsReopened = true;
        MarkParts(blocker.Index(), *other);
    }
}

// 끝낸 것은 지금 자리에 둔다. 끝내지 않은 것은 클래스의 기본 자리에 보이지 않게 없앤다.
bool NetClientReplication::GiveUpParts(uint32 index, Slot& slot) noexcept {
    const NetObjectId id(index, slot.generation);
    const ObjectHandle root = store_.Object(slot.parts[0].ref);
    ++progress_;
    slot.partsUnplaced = true;
    bool removed = false;
    for (usize number = slot.baseParts; number < slot.parts.Size(); ++number) {
        Part& part = slot.parts[number];
        if (part.placePending && part.finished) {
            NoteStep("left in place", id, number);
        }

        part.placePending = false;
        if (part.made && !part.finished) {
            host_->DestroySubobject(id, root, store_.Object(part.ref));
            NoteStep("gave up", id, number);
            DiscardPart(index, slot, number);
            removed = true;
        }
    }

    return removed;
}

} // namespace rocks::net
