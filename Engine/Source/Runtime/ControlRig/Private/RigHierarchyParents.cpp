#include "RigParentUpdate.h"

#include <ControlRig/RigHierarchy.h>

// 부모 목록과 가중을 다룬다(Docs/Design/ControlRig 2.3절).
namespace rocks {

uint32 RigHierarchy::LinkAt(uint32 element, uint32 index) const noexcept {
    ROCKS_ASSERT(index < elements_[element].parentCount);
    uint32 link = elements_[element].firstParent;
    for (; index != 0; --index) {
        link = links_[link].nextParent;
    }

    return link;
}

uint32 RigHierarchy::FindLink(uint32 element, uint32 parent) const noexcept {
    uint32 link = elements_[element].firstParent;
    while (link != NoElement && links_[link].parent != parent) {
        link = links_[link].nextParent;
    }

    return link;
}

uint32 RigHierarchy::Parent(uint32 element, uint32 index) const noexcept {
    return links_[LinkAt(element, index)].parent;
}

RigParentWeight RigHierarchy::ParentWeight(uint32 element, uint32 index,
                                           RigPoseKind pose) const noexcept {
    return links_[LinkAt(element, index)].weights[IndexOf(pose)];
}

uint32 RigHierarchy::FirstParent(uint32 element, RigPoseKind pose) const noexcept {
    for (uint32 link = elements_[element].firstParent; link != NoElement;
         link = links_[link].nextParent) {
        ++visitedCount_;
        if (links_[link].weights[IndexOf(pose)].AffectsAny()) {
            return links_[link].parent;
        }
    }

    return NoElement;
}

Result<void> RigHierarchy::GatherChildren(uint32 element, Array<uint32>& out,
                                          RigPoseKind pose) const noexcept {
    out.Clear();
    for (uint32 link = elements_[element].firstChild; link != NoElement;
         link = links_[link].nextChild) {
        if (links_[link].weights[IndexOf(pose)].AffectsAny()) {
            if (auto added = out.TryPushBack(links_[link].child); !added) {
                return added;
            }
        }
    }

    return Result<void>::Success();
}

uint32 RigHierarchy::BeginVisit() const noexcept {
    if (++visit_ == 0) {
        for (uint32& visited : visits_) {
            visited = 0;
        }

        visit_ = 1;
    }

    return visit_;
}

uint32 RigHierarchy::CollectFollowers(uint32 element, bool isRecursive, Span<uint32> out,
                                      RigPoseKind pose) const noexcept {
    ROCKS_ASSERT(element < ElementCount() && out.Size() + 1 >= ElementCount());
    const uint32 visit = BeginVisit();
    visits_[element] = visit;
    uint32 count = 0;
    uint32 current = element;
    // out은 담은 결과이면서 아직 자식을 보지 않은 요소의 줄이다.
    for (uint32 next = 0;; ++next) {
        for (uint32 link = elements_[current].firstChild; link != NoElement;
             link = links_[link].nextChild) {
            const uint32 child = links_[link].child;
            ++visitedCount_;
            if (links_[link].weights[IndexOf(pose)].AffectsAny() && visits_[child] != visit) {
                visits_[child] = visit;
                out[count++] = child;
            }
        }

        if (!isRecursive || next == count) {
            return count;
        }

        current = out[next];
    }
}

void RigHierarchy::SearchFrom(uint32 element) const noexcept {
    // 요소마다 한 번만 넣으므로 stack_은 요소의 수를 넘지 않는다.
    if (visits_[element] != visit_) {
        visits_[element] = visit_;
        (void)stack_.TryPushBack(element);
    }
}

bool RigHierarchy::SearchReaches(uint32 other, uint32 pose) const noexcept {
    while (visits_[other] != visit_ && !stack_.IsEmpty()) {
        const uint32 current = stack_.Last();
        (void)stack_.TryPopBack();
        ++visitedCount_;
        for (uint32 link = elements_[current].firstParent; link != NoElement;
             link = links_[link].nextParent) {
            ++visitedCount_;
            if (links_[link].weights[pose].AffectsAny()) {
                SearchFrom(links_[link].parent);
            }
        }
    }

    return visits_[other] == visit_;
}

bool RigHierarchy::DependsOn(uint32 element, uint32 other, RigPoseKind pose) const noexcept {
    ROCKS_ASSERT(element < ElementCount() && other < ElementCount());
    (void)BeginVisit();
    stack_.Clear();
    SearchFrom(element);
    return SearchReaches(other, IndexOf(pose));
}

uint32 RigHierarchy::ParentRank(uint32 element, RigPoseKind pose) const noexcept {
    ROCKS_ASSERT(element < ElementCount());
    const uint32 index = IndexOf(pose);
    if (!areRanksValid_[index]) {
        UpdateRanks(index);
    }

    return ranks_[static_cast<usize>(element) * PoseCount + index];
}

void RigHierarchy::UpdateRanks(uint32 pose) const noexcept {
    const uint32 count = ElementCount();
    const usize size = static_cast<usize>(count) * PoseCount;
    if (ranks_.Size() != size) {
        // 자리는 요소를 더할 때 얻었다. 다른 자세의 차례도 자리가 어긋난다.
        const auto resized = ranks_.TryResize(size);
        ROCKS_ASSERT(resized.IsOk());
        areRanksValid_[0] = false;
        areRanksValid_[1] = false;
    }

    const auto rankOf = [this, pose](uint32 element) noexcept -> uint32& {
        return ranks_[static_cast<usize>(element) * PoseCount + pose];
    };
    for (uint32 element = 0; element < count; ++element) {
        rankOf(element) = NoElement;
    }

    uint32 next = 0;
    for (uint32 root = 0; root < count; ++root) {
        if (rankOf(root) != NoElement) {
            continue;
        }

        // 순환이 없으므로 stack_은 요소의 수를 넘지 않는다.
        stack_.Clear();
        (void)stack_.TryPushBack(root);
        while (!stack_.IsEmpty()) {
            const uint32 current = stack_.Last();
            uint32 waiting = NoElement;
            ++visitedCount_;
            for (uint32 link = elements_[current].firstParent; link != NoElement;
                 link = links_[link].nextParent) {
                ++visitedCount_;
                if (links_[link].weights[pose].AffectsAny() &&
                    rankOf(links_[link].parent) == NoElement) {
                    waiting = links_[link].parent;
                    break;
                }
            }

            if (waiting != NoElement) {
                (void)stack_.TryPushBack(waiting);
                continue;
            }

            rankOf(current) = next++;
            (void)stack_.TryPopBack();
        }
    }

    areRanksValid_[pose] = true;
}

void RigHierarchy::AppendLink(uint32 link) noexcept {
    Link& added = links_[link];
    added.nextParent = NoElement;
    added.nextChild = NoElement;
    Element& child = elements_[added.child];
    (child.lastParent != NoElement ? links_[child.lastParent].nextParent : child.firstParent) =
        link;
    child.lastParent = link;
    ++child.parentCount;
    Element& parent = elements_[added.parent];
    (parent.lastChild != NoElement ? links_[parent.lastChild].nextChild : parent.firstChild) = link;
    parent.lastChild = link;
}

bool RigHierarchy::IsChannel(uint32 element) const noexcept {
    return Kind(element) == RigElementKind::Control &&
           ControlOf(element).settings.role == RigControlRole::Channel;
}

bool RigHierarchy::AllowsParentChange(uint32 element) const noexcept {
    return HasRigParentWeights(Kind(element)) && !IsChannel(element);
}

bool RigHierarchy::AllowsChildren(uint32 element) const noexcept {
    return HasRigTransform(Kind(element)) && !IsChannel(element);
}

Transform3d RigHierarchy::ParentTransform(uint32 element, RigPoseKind pose) const noexcept {
    ROCKS_ASSERT(HasRigTransform(Kind(element)));
    const uint32 index = IndexOf(pose);
    UpdateParents(element, index);
    return ApplyParents(element, index, Transform3d::Identity());
}

Result<void> RigHierarchy::SetParentWeight(uint32 element, uint32 parent,
                                           const RigParentWeight& weight, RigParentChange change,
                                           RigPoseKind pose) noexcept {
    const uint32 link = FindLink(element, parent);
    if (!AllowsParentChange(element) || link == NoElement || !weight.IsFinite()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 부모를 바꾸는 노드는 매 프레임 같은 값으로 돈다. 바뀌지 않으면 순환을 찾지 않는다.
    const uint32 index = IndexOf(pose);
    if (links_[link].weights[index] == weight) {
        return Result<void>::Success();
    }

    if (weight.AffectsAny() && DependsOn(parent, element, pose)) {
        return Result<void>::Failure(ErrorCode::CycleDetected);
    }

    ChangeParents(element, index, change, [&]() noexcept { links_[link].weights[index] = weight; });
    return Result<void>::Success();
}

Result<void> RigHierarchy::SetParentWeights(uint32 element, Span<const RigParentWeight> weights,
                                            RigParentChange change, RigPoseKind pose) noexcept {
    if (!AllowsParentChange(element) || weights.Size() != ParentCount(element)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const uint32 slot = IndexOf(pose);
    bool isSame = true;
    usize next = 0;
    for (uint32 link = elements_[element].firstParent; link != NoElement;
         link = links_[link].nextParent) {
        const RigParentWeight& weight = weights[next++];
        if (!weight.IsFinite()) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        isSame = isSame && links_[link].weights[slot] == weight;
    }

    if (isSame) {
        return Result<void>::Success();
    }

    (void)BeginVisit();
    stack_.Clear();
    next = 0;
    for (uint32 link = elements_[element].firstParent; link != NoElement;
         link = links_[link].nextParent) {
        if (weights[next++].AffectsAny()) {
            SearchFrom(links_[link].parent);
        }
    }

    if (SearchReaches(element, slot)) {
        return Result<void>::Failure(ErrorCode::CycleDetected);
    }

    ChangeParents(element, slot, change, [&]() noexcept {
        next = 0;
        for (uint32 link = elements_[element].firstParent; link != NoElement;
             link = links_[link].nextParent) {
            links_[link].weights[slot] = weights[next++];
        }
    });
    return Result<void>::Success();
}

Result<void> RigHierarchy::SetParents(uint32 element, Span<const uint32> parents,
                                      Span<const RigParentWeight> weights, RigParentChange change,
                                      RigPoseKind pose) noexcept {
    if (!AllowsParentChange(element) || parents.Size() != weights.Size()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (parents.Size() > MaxParents) {
        return Result<void>::Failure(ErrorCode::CapacityExceeded);
    }

    // 같은 부모가 여럿이면 뒤의 것이다. 목록에 없는 부모는 따르지 않는다.
    const auto wanted = [&](uint32 parent) noexcept {
        for (usize index = parents.Size(); index != 0; --index) {
            if (parents[index - 1] == parent) {
                return weights[index - 1];
            }
        }

        return RigParentWeight(0.0);
    };
    // 자리를 모두 얻고 검사를 마친 뒤에 바꾼다.
    uint32 addedCount = 0;
    for (usize index = 0; index < parents.Size(); ++index) {
        const uint32 parent = parents[index];
        ROCKS_ASSERT(parent < ElementCount());
        if (!AllowsChildren(parent) || !weights[index].IsFinite()) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        if (parent == element) {
            return Result<void>::Failure(ErrorCode::CycleDetected);
        }

        bool isNew = FindLink(element, parent) == NoElement;
        for (usize before = 0; isNew && before < index; ++before) {
            isNew = parents[before] != parent;
        }

        addedCount += isNew ? 1 : 0;
    }

    const uint32 slot = IndexOf(pose);
    bool isSame = addedCount == 0;
    for (uint32 link = elements_[element].firstParent; isSame && link != NoElement;
         link = links_[link].nextParent) {
        isSame = links_[link].weights[slot] == wanted(links_[link].parent);
    }

    if (isSame) {
        return Result<void>::Success();
    }

    // 부모마다 따로 찾으면 함께 가진 조상을 부모의 수만큼 되풀이해 본다.
    (void)BeginVisit();
    stack_.Clear();
    for (const uint32 parent : parents) {
        if (wanted(parent).AffectsAny()) {
            SearchFrom(parent);
        }
    }

    if (SearchReaches(element, slot)) {
        return Result<void>::Failure(ErrorCode::CycleDetected);
    }

    if (addedCount > MaxParents - elements_[element].parentCount) {
        return Result<void>::Failure(ErrorCode::CapacityExceeded);
    }

    if (auto reserved = links_.TryEnsureCapacity(links_.Size() + addedCount); !reserved) {
        return reserved;
    }

    for (const uint32 parent : parents) {
        if (FindLink(element, parent) == NoElement) {
            AddUnfollowedLink(element, parent);
        }
    }

    ChangeParents(element, slot, change, [&]() noexcept {
        for (uint32 link = elements_[element].firstParent; link != NoElement;
             link = links_[link].nextParent) {
            links_[link].weights[slot] = wanted(links_[link].parent);
        }
    });
    return Result<void>::Success();
}

void RigHierarchy::AddUnfollowedLink(uint32 element, uint32 parent) noexcept {
    Link added;
    added.parent = parent;
    added.child = element;
    added.weights[0] = RigParentWeight(0.0);
    added.weights[1] = RigParentWeight(0.0);
    const auto pushed = links_.TryPushBack(added);
    ROCKS_ASSERT(pushed.IsOk());
    AppendLink(static_cast<uint32>(links_.Size() - 1));
}

Result<void> RigHierarchy::SwitchParent(uint32 element, uint32 parent, RigParentChange change,
                                        RigPoseKind pose) noexcept {
    if (!AllowsParentChange(element) || (parent != NoElement && !AllowsChildren(parent))) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const uint32 index = IndexOf(pose);
    uint32 link = parent != NoElement ? FindLink(element, parent) : NoElement;
    bool isSame = parent == NoElement || link != NoElement;
    for (uint32 current = elements_[element].firstParent; isSame && current != NoElement;
         current = links_[current].nextParent) {
        isSame = links_[current].weights[index] == RigParentWeight(current == link ? 1.0 : 0.0);
    }

    // 부모를 바꾸는 노드는 매 프레임 같은 부모로 돈다.
    if (isSame) {
        return Result<void>::Success();
    }

    if (parent != NoElement) {
        if (DependsOn(parent, element, pose)) {
            return Result<void>::Failure(ErrorCode::CycleDetected);
        }

        if (link == NoElement) {
            if (elements_[element].parentCount == MaxParents) {
                return Result<void>::Failure(ErrorCode::CapacityExceeded);
            }

            if (auto reserved = links_.TryEnsureCapacity(links_.Size() + 1); !reserved) {
                return reserved;
            }

            link = static_cast<uint32>(links_.Size());
            AddUnfollowedLink(element, parent);
        }
    }

    ChangeParents(element, index, change, [&]() noexcept {
        for (uint32 current = elements_[element].firstParent; current != NoElement;
             current = links_[current].nextParent) {
            links_[current].weights[index] = RigParentWeight(current == link ? 1.0 : 0.0);
        }
    });
    return Result<void>::Success();
}

} // namespace rocks
