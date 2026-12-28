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

bool RigHierarchy::DependsOn(uint32 element, uint32 other, RigPoseKind pose) const noexcept {
    ROCKS_ASSERT(element < ElementCount() && other < ElementCount());
    if (element == other) {
        return true;
    }

    if (++visit_ == 0) {
        for (uint32& visited : visits_) {
            visited = 0;
        }

        visit_ = 1;
    }

    // 요소마다 한 번만 넣으므로 stack_은 요소의 수를 넘지 않는다.
    const uint32 index = IndexOf(pose);
    stack_.Clear();
    (void)stack_.TryPushBack(element);
    visits_[element] = visit_;
    while (!stack_.IsEmpty()) {
        const uint32 current = stack_.Last();
        (void)stack_.TryPopBack();
        for (uint32 link = elements_[current].firstParent; link != NoElement;
             link = links_[link].nextParent) {
            const uint32 parent = links_[link].parent;
            if (!links_[link].weights[index].AffectsAny() || visits_[parent] == visit_) {
                continue;
            }

            if (parent == other) {
                return true;
            }

            visits_[parent] = visit_;
            (void)stack_.TryPushBack(parent);
        }
    }

    return false;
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

    if (weight.AffectsAny() && DependsOn(parent, element, pose)) {
        return Result<void>::Failure(ErrorCode::CycleDetected);
    }

    const uint32 index = IndexOf(pose);
    if (links_[link].weights[index] == weight) {
        return Result<void>::Success();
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

        if (weight.AffectsAny() && DependsOn(links_[link].parent, element, pose)) {
            return Result<void>::Failure(ErrorCode::CycleDetected);
        }

        isSame = isSame && links_[link].weights[slot] == weight;
    }

    if (isSame) {
        return Result<void>::Success();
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

Result<void> RigHierarchy::SwitchParent(uint32 element, uint32 parent, RigParentChange change,
                                        RigPoseKind pose) noexcept {
    if (!AllowsParentChange(element) || (parent != NoElement && !AllowsChildren(parent))) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    uint32 link = NoElement;
    if (parent != NoElement) {
        if (DependsOn(parent, element, pose)) {
            return Result<void>::Failure(ErrorCode::CycleDetected);
        }

        link = FindLink(element, parent);
        if (link == NoElement) {
            if (elements_[element].parentCount == MaxParents) {
                return Result<void>::Failure(ErrorCode::CapacityExceeded);
            }

            link = static_cast<uint32>(links_.Size());
            Link added;
            added.parent = parent;
            added.child = element;
            added.weights[0] = RigParentWeight(0.0);
            added.weights[1] = RigParentWeight(0.0);
            if (auto pushed = links_.TryPushBack(added); !pushed) {
                return pushed;
            }

            AppendLink(link);
        }
    }

    const uint32 index = IndexOf(pose);
    bool isSame = true;
    for (uint32 current = elements_[element].firstParent; current != NoElement;
         current = links_[current].nextParent) {
        isSame = isSame &&
                 links_[current].weights[index] == RigParentWeight(current == link ? 1.0 : 0.0);
    }

    // 부모를 바꾸는 노드는 매 프레임 같은 부모로 돈다.
    if (isSame) {
        return Result<void>::Success();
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
