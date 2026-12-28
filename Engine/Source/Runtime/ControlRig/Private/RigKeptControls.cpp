#include "RigKeptControls.h"

#include <ControlRig/RigControlSettings.h>
#include <ControlRig/RigElementKind.h>
#include <ControlRig/RigParentChange.h>
#include <ControlRig/RigPoseKind.h>

namespace rocks {

RigKeptControls::RigKeptControls(Allocator& allocator) noexcept
    : entries_(allocator), parents_(allocator), given_(allocator), elements_(allocator),
      weights_(allocator) {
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

Result<bool> RigKeptControls::RestoreParents(RigHierarchy& hierarchy, uint32 element,
                                             const Entry& entry) noexcept {
    elements_.Clear();
    weights_.Clear();
    for (uint32 index = 0; index < entry.parentCount; ++index) {
        const Parent& parent = parents_[entry.firstParent + index];
        const uint32 found = hierarchy.Find(parent.key);
        if (found == RigHierarchy::NoElement) {
            // 따르던 것이 없어졌으면 그 기준의 값도 뜻이 없다. 따르지 않던 부모는 없어도 된다.
            if (parent.weight.AffectsAny()) {
                return Result<bool>::Success(false);
            }

            continue;
        }

        if (auto added = elements_.TryPushBack(found); !added) {
            return Result<bool>::Failure(added.Error());
        }

        if (auto added = weights_.TryPushBack(parent.weight); !added) {
            return Result<bool>::Failure(added.Error());
        }
    }

    const auto set = hierarchy.SetParents(element, elements_.View(), weights_.View(),
                                          RigParentChange::KeepLocal);
    if (!set && set.Error() == ErrorCode::OutOfMemory) {
        return Result<bool>::Failure(set.Error());
    }

    return Result<bool>::Success(set.IsOk());
}

Result<void> RigKeptControls::Restore(RigHierarchy& hierarchy, Array<Name>& dropped) noexcept {
    for (const Entry& entry : entries_) {
        const uint32 element = FindControl(hierarchy, entry);
        if (element == RigHierarchy::NoElement) {
            continue;
        }

        if (entry.parentCount != 0) {
            const auto restored = RestoreParents(hierarchy, element, entry);
            if (!restored) {
                return Result<void>::Failure(restored.Error());
            }

            if (!restored.Value()) {
                continue;
            }
        }

        (void)hierarchy.SetControlValue(element, entry.value);
    }

    for (const Entry& entry : given_) {
        const uint32 element = FindControl(hierarchy, entry);
        if (element == RigHierarchy::NoElement ||
            !hierarchy.SetControlValue(element, entry.value)) {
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
