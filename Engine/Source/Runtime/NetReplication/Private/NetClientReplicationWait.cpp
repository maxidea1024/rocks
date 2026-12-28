#include "NetReplicationLog.h"

#include <Core/Math/MathUtility.h>
#include <NetReplication/NetClientReplication.h>

// 자리를 기다리는 객체와 부분이 무엇을 기다리는지 끝까지 따라가고, 오래 기다린 것을 알린다
// (Docs/Design/GameNetworking 6.32·6.35절). 객체마다가 아니라 루트와 부분마다 따라간다. 한 객체의
// 부분들은 서로 다른 것을 기다린다.
namespace rocks::net {

NetPlacementAnswer NetClientReplication::AskNode(NetObjectId object, uint32 part) noexcept {
    Slot& slot = *FindSlot(object);
    if (part == 0) {
        return AskPlacement(object.Index(), slot);
    }

    return AskPart(object.Index(), slot, part);
}

NetPlacementAnswer NetClientReplication::AskPart(uint32 index, const Slot& slot,
                                                 usize number) noexcept {
    NetPlacementAnswer answer = host_->PartPlacementOf(NetObjectId(index, slot.generation),
                                                       store_.Object(slot.parts[0].ref),
                                                       store_.Object(slot.parts[number].ref));
    if (answer.state == NetPlacementState::Ready && answer.part == 0 &&
        slot.parts[number].hasPlace && LacksPartPlace(slot)) {
        // 자리를 담은 것이 끝내 오지 않는다. 클래스의 기본 자리에 보이지 않는다.
        answer.state = NetPlacementState::Missing;
    }

    FindMissing(index, slot, answer.part, answer);
    return answer;
}

// 새 객체 Y의 새 부분 q에 붙으려면 Y의 루트가 자리를 잡아 Y가 끝나야 하고, q도 자리를 잡아야 한다.
// 그래서 기다리는 것이 둘일 수 있다. self는 끝난 것으로 치고 모두 풀리는지 본다.
//
// 풀리지 않는 것에 닿았으면 거기까지 지나온 것도 모두 풀리지 않는다. 어느 객체에서 시작해도
// 같으므로 적어 두고 다시 걷지 않는다(stuckAt). 그러지 않으면 오지 않는 부모 아래의 긴 사슬에서
// 수의 제곱만큼 묻는다.
NetClientReplication::StartHelp NetClientReplication::StartUnblocks(uint32 index) noexcept {
    const NetObjectId self(index, FindSlot(index)->generation);
    if (FindSlot(index)->parts[0].stuckAt == progress_) {
        return StartHelp::None;
    }

    waitSerial_ += 2;
    const uint64 open = waitSerial_;
    const uint64 closed = waitSerial_ + 1;
    waitStack_.Clear();
    waitVisited_.Clear();
    bool meetsSelf = false;
    bool alone = true;
    const auto addWaits = [&](const NetPlacementAnswer& answer) noexcept {
        if (answer.state == NetPlacementState::Ready) {
            return true;
        }

        const Slot* slot = FindSlot(answer.blocker);
        const uint32 part = answer.blockerPart;
        if (answer.state != NetPlacementState::Missing || slot == nullptr || !slot->spawned ||
            IsEnding(*slot) || part >= slot->parts.Size()) {
            return false;
        }

        const bool isSelf = answer.blocker == self;
        meetsSelf = meetsSelf || isSelf;
        if (!isSelf && !slot->finished &&
            (!WantsStart(*slot) || slot->parts[0].stuckAt == progress_ ||
             !waitStack_.TryPushBack(WaitNode{.object = answer.blocker}))) {
            return false;
        }

        if (part == 0) {
            return isSelf || !slot->finished;
        }

        // 기본 부분은 루트와 함께 끝난다. 이번에 끝내거나 옮길 수 없는 것이면 시작해도 풀리지
        // 않는다.
        const Part& waited = slot->parts[part];
        const bool written =
            IsPartPlace(*slot, part) ? !store_.IsDirty(waited.ref) : ArePartPlacesWritten(*slot);
        const bool stuck = slot->finished && slot->partsFailed && HasPendingParts(*slot);
        return waited.made && !waited.finished && !stuck && waited.stuckAt != progress_ &&
               (part < slot->baseParts || (waited.starting && written)) &&
               static_cast<bool>(
                   waitStack_.TryPushBack(WaitNode{.object = answer.blocker, .part = part}));
    };

    const auto giveUp = [&]() noexcept {
        // 표시한 것이 지금 보는 것까지의 길이다.
        for (const WaitNode& node : waitStack_) {
            if (node.flag) {
                FindSlot(node.object)->parts[node.part].stuckAt = progress_;
            }
        }

        FindSlot(self)->parts[0].stuckAt = progress_;
        return StartHelp::None;
    };

    if (!addWaits(AskNode(self, 0))) {
        return giveUp();
    }

    while (!waitStack_.IsEmpty()) {
        WaitNode& node = waitStack_[waitStack_.Size() - 1];
        uint64& mark = FindSlot(node.object)->parts[node.part].waitMark;
        if (node.flag || mark == closed) {
            mark = closed;
            (void)waitStack_.TryRemoveAt(waitStack_.Size() - 1);
            continue;
        }

        if (mark == open) {
            // 자기를 지나지 않는 고리다. 그 고리에서도 하나를 먼저 시작해야 풀린다.
            alone = false;
            (void)waitStack_.TryRemoveAt(waitStack_.Size() - 1);
            continue;
        }

        mark = open;
        node.flag = true;
        const WaitNode visited = node; // 더하면 자리가 옮겨진다
        if (!waitVisited_.TryPushBack(visited) ||
            !addWaits(AskNode(visited.object, visited.part))) {
            return giveUp();
        }
    }

    waitSerial_ = closed; // 아래의 표시가 위의 것과 겹치지 않게 한다
    if (!meetsSelf || !waitVisited_.TryPushBack(WaitNode{.object = self})) {
        return StartHelp::None;
    }

    // 붙는 곳만 따라가 돌아오면 정말 고리다. 모두 시작해도 제자리에 갈 수 없다. 붙는 곳은
    // 하나씩이고 위에서 모두 지났다.
    for (const WaitNode& from : waitVisited_) {
        const uint64 walk = ++waitSerial_;
        for (WaitNode at = from;;) {
            uint64& mark = FindSlot(at.object)->parts[at.part].waitMark;
            if (mark == walk) {
                for (const WaitNode& node : waitVisited_) {
                    Part& part = FindSlot(node.object)->parts[node.part];
                    part.stuckAt = part.waitMark == walk ? progress_ : part.stuckAt;
                }

                return giveUp();
            }

            if (mark > closed) {
                break; // 앞에서 끝까지 갔다
            }

            mark = walk;
            const NetPlacementAnswer answer = AskNode(at.object, at.part);
            if (answer.state != NetPlacementState::Missing) {
                break;
            }

            at = WaitNode{.object = answer.blocker, .part = answer.blockerPart};
        }
    }

    return alone ? StartHelp::Alone : StartHelp::WithOthers;
}

NetClientReplication::WaitTrace NetClientReplication::TraceWait(uint32 index,
                                                                WaitFrom from) noexcept {
    const NetObjectId start(index, FindSlot(index)->generation);
    WaitTrace trace;
    waitSerial_ += 2;
    waitStack_.Clear();
    bool fits = true;
    NetObjectId busy;
    NetObjectId never;
    NetObjectId last = start;
    // late는 계속 복제되는 객체 가운데 아직 끝나지 않은 것을 지났다는 뜻이다. 그렇게 다시 온 것은
    // 다시 본다.
    const auto visit = [&](NetObjectId object, usize part, bool late) noexcept {
        uint64& mark = FindSlot(object)->parts[part].waitMark;
        const uint64 wanted = waitSerial_ + (late ? 1 : 0);
        if (mark < wanted) {
            trace.reached += mark < waitSerial_ ? 1 : 0;
            mark = wanted;
            fits = waitStack_.TryPushBack(WaitNode{
                       .object = object, .part = static_cast<uint32>(part), .flag = late}) &&
                   fits;
        }
    };
    // 이 객체에서 자리를 잡지 못한 것을 모두 본다. 하나도 없으면 거짓이다.
    const auto visitUnsettled = [&](NetObjectId object, const Slot& slot, WaitFrom scope,
                                    bool late) noexcept {
        bool any = scope != WaitFrom::PartPlaces &&
                   (!slot.finished || (slot.placePending && HasPlacement(slot)));
        if (any) {
            visit(object, 0, late);
        }

        for (usize number = slot.baseParts; scope != WaitFrom::Root && number < slot.parts.Size();
             ++number) {
            const Part& part = slot.parts[number];
            const bool unfinished = scope == WaitFrom::Object && part.made && !part.finished;
            if (part.placePending || unfinished) {
                visit(object, number, late || (unfinished && !slot.detaching));
                any = true;
            }
        }

        return any;
    };
    // 다른 객체에 이르렀다. 더 볼 것이 없으면 null이다.
    const auto arrive = [&](NetObjectId object, bool& late) noexcept -> const Slot* {
        const Slot* slot = FindSlot(object);
        if (slot != nullptr) {
            trace.loadedAtNs = math::Max(trace.loadedAtNs, slot->loadedAtNs);
        }

        if (slot == nullptr || slot->discarded || (slot->spawned && IsEnding(*slot))) {
            never = object;
            if (slot != nullptr && slot->discarded) {
                trace.discarded = true;
                last = object;
            }

            return nullptr;
        }

        if (object != start) {
            trace.meetsChosen = trace.meetsChosen || slot->chosen;
            const bool forced = slot->forced && IsUnsettled(*slot);
            trace.meetsForced = trace.meetsForced || forced;
            trace.meetsUnforced = trace.meetsUnforced || (slot->detaching && !slot->forced);
            // 끝나지 않은 것은 forced인 것이 놓인 다음 묶음에야 거기에 붙는다.
            trace.waitsForNext =
                trace.waitsForNext || (slot->detaching && !slot->forced) || (forced && late);
            late = late || (!slot->finished && !slot->detaching);
        }

        if (!slot->spawned) {
            busy = object;
            trace.loading = trace.loading || slot->waitingAsset;
            return nullptr;
        }

        // 함께 놓을 객체는 통째로 놓는다. 닿은 자리만 따라가면 거기에 매달린 것이 그 객체보다
        // 적은 자리를 지날 수 있다.
        if (object != start && from == WaitFrom::Object && slot->forced) {
            (void)visitUnsettled(object, *slot, WaitFrom::Object, late);
        }

        return slot;
    };
    const auto isWriting = [this](const Slot& slot) noexcept {
        return !slot.forced && IsWaiting(slot); // 억지로 끝내는 것은 다 쓰지 못해도 기다리지 않는다
    };

    bool startsLate = false;
    if (const Slot* slot = arrive(start, startsLate); slot != nullptr) {
        const bool any = visitUnsettled(start, *slot, from, false);
        if (!any || (slot->finished && !slot->placePending && isWriting(*slot))) {
            busy = start;
        }
    }

    while (!waitStack_.IsEmpty()) {
        const WaitNode node = waitStack_[waitStack_.Size() - 1];
        (void)waitStack_.TryRemoveAt(waitStack_.Size() - 1);
        const Slot& slot = *FindSlot(node.object);
        last = trace.discarded ? last : node.object;
        if (node.part == 0) {
            if ((!slot.finished && isWriting(slot)) || slot.placeTried || !HasPlacement(slot) ||
                !IsPlacementWritten(slot)) {
                busy = node.object;
                continue;
            }
        } else if (store_.IsDirty(slot.parts[node.part].ref) ||
                   (slot.parts[node.part].hasPlace && !ArePartPlacesWritten(slot))) {
            (slot.forced ? never : busy) = node.object;
            continue;
        }

        bool late = node.flag;
        const NetPlacementAnswer answer = AskNode(node.object, node.part);
        if (answer.state == NetPlacementState::Ready) {
            if (node.part != 0 && !slot.finished) {
                visit(node.object, 0, late); // 부분은 루트가 끝나야 끝난다
                continue;
            }

            busy = node.object; // 옮기거나 끝낼 메모리가 없었거나, 위의 부분을 기다린다
            const Part& part = slot.parts[node.part];
            if (part.heldAt != progress_) {
                continue;
            }

            if (part.passesAbove) {
                trace.meetsPassed = true;
                continue;
            }

            trace.held = node;
            for (uint32 index = NextPartsAbove(node, true); index != EverySlot;
                 index = NextPartsAbove(node, false)) {
                const NetObjectId above(index, FindSlot(index)->generation);
                bool aboveLate = node.flag;
                if (const Slot* other = arrive(above, aboveLate); other != nullptr) {
                    (void)visitUnsettled(above, *other, WaitFrom::PartPlaces, aboveLate);
                }
            }

            continue;
        }

        if (answer.blocker.IsNull()) {
            if (answer.state != NetPlacementState::Cycle) {
                never = node.object;
            }

            continue;
        }

        const Slot* blocker = arrive(answer.blocker, late);
        if (blocker == nullptr) {
            continue;
        }

        switch (answer.state) {
        case NetPlacementState::Ready:
            break;
        case NetPlacementState::Behind:
            trace.behind = true;
            visit(answer.blocker, 0, late);
            break;
        case NetPlacementState::Cycle:
            (void)visitUnsettled(answer.blocker, *blocker, WaitFrom::Object, late);
            break;
        case NetPlacementState::Missing: {
            if (!blocker->finished) {
                visit(answer.blocker, 0, late);
            }

            const uint32 part = answer.blockerPart;
            if (part != 0 && part < blocker->parts.Size() && blocker->parts[part].made &&
                !blocker->parts[part].finished) {
                visit(answer.blocker, part, late || !blocker->detaching);
            } else if (blocker->finished) {
                // 그 부분이 아직 오지 않았거나, 붙을 루트가 없다.
                (isWriting(*blocker) ? busy : never) = answer.blocker;
            }

            break;
        }
        }
    }

    if (!fits) {
        trace.behind = true;
        trace.meetsForced = true;
        trace.meetsUnforced = true;
        trace.waitsForNext = true;
        trace.meetsPassed = true;
        trace.meetsChosen = true;
        trace.reached = EverySlot;
        trace.held = WaitNode{};
        trace.last = start;
        return trace;
    }

    // 하나라도 곧 풀리면 아직 포기하지 않는다. 아무 데서도 끝나지 않았으면 서로 기다린다.
    trace.end = !busy.IsNull() ? WaitEnd::Busy : !never.IsNull() ? WaitEnd::Never : WaitEnd::Cycle;
    trace.last = trace.discarded               ? last
                 : trace.end == WaitEnd::Busy  ? busy
                 : trace.end == WaitEnd::Never ? never
                                               : last;
    return trace;
}

void NetClientReplication::AddCandidate(uint32 index, uint32 reached) noexcept {
    (void)candidates_.TryPushBack(WaitCandidate{.index = index, .reached = reached});
}

// 고리 안의 것은 모두 같은 자리를 지나고, 고리에 매달린 것은 그 자리 모두에 자기까지 지난다. 그래서
// 가장 적은 것은 고리 안의 것이다. 이미 고른 것을 기다리지 않는 것 가운데 가장 적은 것도 그렇다.
// 다른 고리다. 하나씩 고르면 무관한 고리의 수의 제곱만큼 묻는다.
bool NetClientReplication::ChooseFromCycles(WaitFrom from) noexcept {
    candidates_.Sort();
    for (usize order = 0; order < candidates_.Size(); ++order) {
        const uint32 index = candidates_[order].index;
        FindSlot(index)->chosen = order == 0 || !TraceWait(index, from).meetsChosen;
    }

    return !candidates_.IsEmpty();
}

NetClientReplication::WaitReason NetClientReplication::ReasonOf(uint32 index, Slot& slot) noexcept {
    if (!slot.spawned) {
        return slot.discarded       ? WaitReason::None
               : slot.waitingAsset  ? WaitReason::Asset
               : slot.waitingEntity ? WaitReason::Entity
                                    : WaitReason::Create;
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
        // 에셋을 읽은 시간도 따로 센다. 읽고 난 뒤의 실패는 그때부터다.
        if (slot.waitReason == WaitReason::None ||
            IsParentWait(reason) != IsParentWait(slot.waitReason) ||
            (reason == WaitReason::Asset) != (slot.waitReason == WaitReason::Asset)) {
            slot.waitingSinceNs = nowNs;
            slot.waitCountedFromNs = nowNs;
            slot.waitTold = false;
        }

        slot.waitReason = reason;
        // 에셋이 오래 걸리는 것은 host가 에셋마다 알린다.
        if (reason == WaitReason::Asset) {
            slot.loadedAtNs = nowNs;
        }

        if (reason == WaitReason::None || reason == WaitReason::Asset ||
            !IsWaitOverdue(index, slot, nowNs) || slot.waitTold) {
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

// 부모가 에셋을 읽은 시간은 세지 않는다. 세면 다 읽은 바로 그때 자식의 기한이 지나 있어, 떼어 낼
// 자식을 부모가 자리를 잡기 전에 놓는다.
bool NetClientReplication::IsWaitOverdue(uint32 index, Slot& slot, uint64 nowNs) noexcept {
    const auto overdue = [&]() noexcept { return nowNs - slot.waitCountedFromNs >= WaitLimitNs; };
    // 이미 알렸고 놓을 것도 아니면 기한을 더 쓰지 않는다. 수신 단계마다 따라가지 않는다.
    if (!overdue() || !IsParentWait(slot.waitReason) || (slot.waitTold && !slot.detaching)) {
        return overdue();
    }

    const WaitTrace trace = TraceWait(index);
    const uint64 loadedAt = trace.loading ? nowNs : trace.loadedAtNs;
    slot.waitCountedFromNs = math::Max(slot.waitCountedFromNs, loadedAt);
    return overdue();
}

void NetClientReplication::ReportWaits(WaitReason reason, uint32 count, uint32 example) noexcept {
    const StringView type = store_.Type(FindSlot(example)->parts[0].ref)->Schema().Name();
    if (reason == WaitReason::Entity) {
        const NetObjectOrigin& origin = FindSlot(example)->origin->Get();
        Log::Warning(
            LogNetRepl,
            "{Count} objects still wait after {Seconds} seconds for an earlier object with "
            "the same entity ID to be destroyed. One is object {Index} of {Type}, actor "
            "{Root} of instance {Instance} of prefab {Prefab}",
            count, WaitLimitSeconds, example, type, origin.root, origin.instance, origin.prefab);
        return;
    }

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

} // namespace rocks::net
