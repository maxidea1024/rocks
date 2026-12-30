#include "RigKeptControls.h"

#include <ControlRig/RigControlSettings.h>
#include <ControlRig/RigElementKind.h>
#include <ControlRig/RigParentChange.h>
#include <ControlRig/RigPoseKind.h>

namespace rocks {
namespace rig_kept_controls {

static bool HasName(Span<const Name> names, Name name) noexcept {
    for (const Name known : names) {
        if (known == name) {
            return true;
        }
    }

    return false;
}

} // namespace rig_kept_controls

RigKeptControls::RigKeptControls(Allocator& allocator) noexcept
    : entries_(allocator), parents_(allocator), given_(allocator), waiting_(allocator),
      elements_(allocator), weights_(allocator) {
}

Result<void> RigKeptControls::Collect(const RigHierarchy& hierarchy) noexcept {
    if (isCollected_) {
        return Result<void>::Success();
    }

    for (uint32 element = 0; element < hierarchy.ElementCount(); ++element) {
        if (hierarchy.Kind(element) != RigElementKind::Control) {
            continue;
        }

        if (auto collected = CollectOne(hierarchy, element); !collected) {
            entries_.Clear();
            parents_.Clear();
            return collected;
        }
    }

    isCollected_ = true;
    return Result<void>::Success();
}

Result<void> RigKeptControls::CollectOne(const RigHierarchy& hierarchy, uint32 element) noexcept {
    Entry entry;
    entry.name = hierarchy.Key(element).name;
    entry.type = hierarchy.ControlSettings(element).type;
    entry.value = hierarchy.ControlValue(element);
    entry.firstParent = static_cast<uint32>(parents_.Size());
    const uint32 parentCount = hierarchy.ParentCount(element);
    bool isSwitched = false;
    for (uint32 index = 0; index < parentCount; ++index) {
        isSwitched = isSwitched || !(hierarchy.ParentWeight(element, index) ==
                                     hierarchy.ParentWeight(element, index, RigPoseKind::Initial));
    }

    if (!isSwitched && entry.value == hierarchy.ControlValue(element, RigPoseKind::Initial)) {
        return Result<void>::Success();
    }

    entry.parentCount = isSwitched ? parentCount : 0;
    for (uint32 index = 0; index < entry.parentCount; ++index) {
        const Parent parent{hierarchy.Key(hierarchy.Parent(element, index)),
                            hierarchy.ParentWeight(element, index)};
        if (auto added = parents_.TryPushBack(parent); !added) {
            return added;
        }
    }

    return entries_.TryPushBack(entry);
}

void RigKeptControls::KeepNothing() noexcept {
    entries_.Clear();
    parents_.Clear();
    given_.Clear();
    isCollected_ = true;
}

Result<void> RigKeptControls::Add(Name control, RigControlType type,
                                  const RigControlValue& value) noexcept {
    Entry entry;
    entry.name = control;
    entry.type = type;
    entry.value = value;
    for (Entry& given : given_) {
        if (given.name == control) {
            given = entry;
            return Result<void>::Success();
        }
    }

    return given_.TryPushBack(entry);
}

uint32 RigKeptControls::FindControl(const RigHierarchy& hierarchy, const Entry& entry) noexcept {
    const uint32 element = hierarchy.Find(RigElementKey{RigElementKind::Control, entry.name});
    return element != RigHierarchy::NoElement &&
                   hierarchy.ControlSettings(element).type == entry.type
               ? element
               : RigHierarchy::NoElement;
}

Result<RigKeptControls::ParentsRestored>
RigKeptControls::RestoreParents(RigHierarchy& hierarchy, uint32 element,
                                const Entry& entry) noexcept {
    using Restored = Result<ParentsRestored>;
    elements_.Clear();
    weights_.Clear();
    for (uint32 index = 0; index < entry.parentCount; ++index) {
        const Parent& parent = parents_[entry.firstParent + index];
        const uint32 found = hierarchy.Find(parent.key);
        if (found == RigHierarchy::NoElement) {
            // 따르던 것이 없어졌으면 그 기준의 값도 뜻이 없다. 따르지 않던 부모는 없어도 된다.
            if (parent.weight.AffectsAny()) {
                return Restored::Success(ParentsRestored::Gone);
            }

            continue;
        }

        if (auto added = elements_.TryPushBack(found); !added) {
            return Restored::Failure(added.Error());
        }

        if (auto added = weights_.TryPushBack(parent.weight); !added) {
            return Restored::Failure(added.Error());
        }
    }

    const auto set = hierarchy.SetParents(element, elements_.View(), weights_.View(),
                                          RigParentChange::KeepLocal);
    if (set) {
        return Restored::Success(ParentsRestored::Done);
    }

    if (set.Error() == ErrorCode::OutOfMemory) {
        return Restored::Failure(set.Error());
    }

    return Restored::Success(set.Error() == ErrorCode::CycleDetected ? ParentsRestored::Blocked
                                                                     : ParentsRestored::Gone);
}

Result<RigKeptControls::ParentsRestored> RigKeptControls::RestoreOne(RigHierarchy& hierarchy,
                                                                     const Entry& entry) noexcept {
    const uint32 element = FindControl(hierarchy, entry);
    if (element == RigHierarchy::NoElement) {
        return Result<ParentsRestored>::Success(ParentsRestored::Gone);
    }

    if (entry.parentCount != 0) {
        auto restored = RestoreParents(hierarchy, element, entry);
        if (!restored || restored.Value() != ParentsRestored::Done) {
            return restored;
        }
    }

    (void)hierarchy.SetControlValue(element, entry.value);
    return Result<ParentsRestored>::Success(ParentsRestored::Done);
}

Result<void> RigKeptControls::Restore(RigHierarchy& hierarchy, Array<Name>& dropped) noexcept {
    waiting_.Clear();
    for (uint32 index = 0; index < entries_.Size(); ++index) {
        if (auto added = waiting_.TryPushBack(index); !added) {
            return added;
        }
    }

    // 서로 부모를 바꾼 컨트롤은 상대가 아직 처음 부모를 따르는 동안 막힌다. 되돌린 것이 있으면 다시
    // 해 본다. 하나도 되돌리지 못했으면 되돌린 뒤의 모습이 순환이므로 앞의 것을 처음 값으로 둔다.
    while (!waiting_.IsEmpty()) {
        usize left = 0;
        for (const uint32 index : waiting_) {
            const auto restored = RestoreOne(hierarchy, entries_[index]);
            if (!restored) {
                return Result<void>::Failure(restored.Error());
            }

            if (restored.Value() == ParentsRestored::Blocked) {
                waiting_[left++] = index;
            }
        }

        if (left == waiting_.Size()) {
            (void)waiting_.TryRemoveAt(0);
        } else {
            (void)waiting_.TryResize(left);
        }
    }

    for (const Entry& entry : given_) {
        const uint32 element = FindControl(hierarchy, entry);
        if ((element == RigHierarchy::NoElement ||
             !hierarchy.SetControlValue(element, entry.value)) &&
            !rig_kept_controls::HasName(dropped.View(), entry.name)) {
            // 적지 못하면 알리지 못할 뿐이다.
            (void)dropped.TryPushBack(entry.name);
        }
    }

    entries_.Clear();
    parents_.Clear();
    given_.Clear();
    isCollected_ = false;
    return Result<void>::Success();
}

Result<void> RigKeptControls::CopyFrom(const RigKeptControls& source) noexcept {
    entries_.Clear();
    parents_.Clear();
    given_.Clear();
    isCollected_ = source.isCollected_;
    if (auto copied = entries_.TryAppend(source.entries_.View()); !copied) {
        return copied;
    }

    if (auto copied = parents_.TryAppend(source.parents_.View()); !copied) {
        return copied;
    }

    return given_.TryAppend(source.given_.View());
}

} // namespace rocks
