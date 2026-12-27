#include <NetReplication/NetReferenceIndex.h>

#include <NetBase/NetMemory.h>

namespace rocks::net {

NetReferenceIndex::NetReferenceIndex() noexcept
    : nodes_(NetAllocator()), byTarget_(NetAllocator()), byState_(NetAllocator()) {
}

// 새 기록은 앞에 붙으므로 순회하면 targets의 끝부터 나온다.
bool NetReferenceIndex::IsSame(const NetReferenceUser& user,
                               Span<const NetReferenceTarget> targets) const noexcept {
    const uint32* first = byState_.Find(StateKey(user.state));
    usize left = targets.Size();
    for (uint32 at = first != nullptr ? *first : None; at != None; at = nodes_[at].nextOfState) {
        if (nodes_[at].user.field != user.field) {
            continue;
        }

        if (left == 0 || !(nodes_[at].target == targets[left - 1])) {
            return false;
        }

        --left;
    }

    return left == 0;
}

Result<void> NetReferenceIndex::Assign(const NetReferenceUser& user,
                                       Span<const NetReferenceTarget> targets) noexcept {
    if (IsSame(user, targets)) {
        return Result<void>::Success();
    }

    usize added = 0;
    for (const NetReferenceTarget& target : targets) {
        if (auto done = TryAdd(user, target); !done) {
            Drop(user, 0, added);
            return done;
        }

        ++added;
    }

    // 새 것이 앞에 있다. 그 뒤가 전의 기록이다.
    Drop(user, added, NumericLimits<usize>::Max());
    return Result<void>::Success();
}

Result<void> NetReferenceIndex::TryAdd(const NetReferenceUser& user,
                                       const NetReferenceTarget& target) noexcept {
    if (firstFree_ == None) {
        if (auto pushed = nodes_.TryPushBack(Node{}); !pushed) {
            return pushed;
        }

        firstFree_ = static_cast<uint32>(nodes_.Size() - 1);
    }

    auto ofTarget = byTarget_.FindOrAdd(target.key, None);
    if (!ofTarget) {
        return Result<void>::Failure(ofTarget.Error());
    }

    auto ofState = byState_.FindOrAdd(StateKey(user.state), None);
    if (!ofState) {
        if (*ofTarget.Value().value == None) {
            (void)byTarget_.Erase(target.key);
        }

        return Result<void>::Failure(ofState.Error());
    }

    const uint32 at = firstFree_;
    uint32& firstOfTarget = *ofTarget.Value().value;
    uint32& firstOfState = *ofState.Value().value;
    firstFree_ = nodes_[at].nextOfState;
    nodes_[at] = Node{.user = user,
                      .target = target,
                      .previousOfTarget = None,
                      .nextOfTarget = firstOfTarget,
                      .nextOfState = firstOfState};
    if (firstOfTarget != None) {
        nodes_[firstOfTarget].previousOfTarget = at;
    }

    firstOfTarget = at;
    firstOfState = at;
    ++count_;
    missing_ += target.missing ? 1 : 0;
    missingPlaced_ += target.missing && target.placed ? 1 : 0;
    return Result<void>::Success();
}

void NetReferenceIndex::Drop(const NetReferenceUser& user, usize skip, usize count) noexcept {
    uint32* first = byState_.Find(StateKey(user.state));
    if (first == nullptr) {
        return;
    }

    uint32* link = first;
    while (*link != None && count != 0) {
        const uint32 at = *link;
        if (nodes_[at].user.field != user.field || skip != 0) {
            skip -= nodes_[at].user.field == user.field ? 1 : 0;
            link = &nodes_[at].nextOfState;
            continue;
        }

        *link = nodes_[at].nextOfState;
        Release(at);
        --count;
    }

    if (*first == None) {
        (void)byState_.Erase(StateKey(user.state));
    }
}

void NetReferenceIndex::RemoveState(NetStateRef state) noexcept {
    const uint32* first = byState_.Find(StateKey(state));
    if (first == nullptr) {
        return;
    }

    for (uint32 at = *first; at != None;) {
        const uint32 next = nodes_[at].nextOfState;
        Release(at);
        at = next;
    }

    (void)byState_.Erase(StateKey(state));
}

// 대상의 목록에서 떼어 빈 node로 돌린다. 상태의 목록에서 떼는 것은 부른 쪽이 한다.
void NetReferenceIndex::Release(uint32 at) noexcept {
    Node& node = nodes_[at];
    if (node.nextOfTarget != None) {
        nodes_[node.nextOfTarget].previousOfTarget = node.previousOfTarget;
    }

    if (node.previousOfTarget != None) {
        nodes_[node.previousOfTarget].nextOfTarget = node.nextOfTarget;
    } else if (node.nextOfTarget != None) {
        *byTarget_.Find(node.target.key) = node.nextOfTarget;
    } else {
        (void)byTarget_.Erase(node.target.key);
    }

    --count_;
    missing_ -= node.target.missing ? 1 : 0;
    missingPlaced_ -= node.target.missing && node.target.placed ? 1 : 0;
    node.target.missing = false; // VisitLastingMissing은 빈 node도 지난다
    node.nextOfState = firstFree_;
    firstFree_ = at;
}

void NetReferenceIndex::Clear() noexcept {
    nodes_.Clear();
    byTarget_.Clear();
    byState_.Clear();
    firstFree_ = None;
    count_ = 0;
    missing_ = 0;
    missingPlaced_ = 0;
}

} // namespace rocks::net
