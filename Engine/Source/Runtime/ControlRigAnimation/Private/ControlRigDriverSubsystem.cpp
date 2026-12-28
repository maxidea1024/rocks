#include "ControlRigDriverSubsystem.h"

#include <Core/Memory/UniquePtr.h>
#include <Core/Move.h>

namespace rocks {

WorldSubsystemType ControlRigDriverSubsystem::Type() noexcept {
    WorldSubsystemType type;
    type.key = SubsystemKeyOf<ControlRigDriverSubsystem>();
    type.name = "ControlRigDrivers";
    type.create = [](Allocator& allocator) noexcept -> Result<UniquePtr<WorldSubsystem>> {
        auto created = UniquePtr<ControlRigDriverSubsystem>::TryMake(allocator, allocator);
        return created ? Result<UniquePtr<WorldSubsystem>>::Success(
                             UniquePtr<WorldSubsystem>(Move(created.Value())))
                       : Result<UniquePtr<WorldSubsystem>>::Failure(created.Error());
    };
    return type;
}

Result<void> ControlRigDriverSubsystem::AddRig(ObjectHandle rig) noexcept {
    return rigs_.TryPushBack(rig);
}

void ControlRigDriverSubsystem::RemoveRig(ObjectHandle rig) noexcept {
    for (usize index = 0; index < rigs_.Size(); ++index) {
        if (rigs_[index] == rig) {
            (void)rigs_.TryRemoveAtSwap(index);
            return;
        }
    }
}

bool ControlRigDriverSubsystem::HasSame(ObjectHandle rig,
                                        Span<const ObjectHandle> components) const noexcept {
    usize count = 0;
    for (const Entry& entry : entries_) {
        if (entry.rig != rig) {
            continue;
        }

        if (count == components.Size() || components[count] != entry.component) {
            return false;
        }

        ++count;
    }

    return count == components.Size();
}

Result<void> ControlRigDriverSubsystem::SetDriven(ObjectHandle rig,
                                                  Span<const ObjectHandle> components) noexcept {
    if (HasSame(rig, components)) {
        return Result<void>::Success();
    }

    if (auto reserved = entries_.TryReserve(entries_.Size() + components.Size()); !reserved) {
        return reserved;
    }

    Remove(rig);
    for (const ObjectHandle component : components) {
        (void)entries_.TryPushBack(Entry{component, rig});
    }

    ++serial_;
    return Result<void>::Success();
}

void ControlRigDriverSubsystem::Remove(ObjectHandle rig) noexcept {
    usize kept = 0;
    for (usize index = 0; index < entries_.Size(); ++index) {
        if (entries_[index].rig != rig) {
            entries_[kept++] = entries_[index];
        }
    }

    if (kept != entries_.Size()) {
        (void)entries_.TryResize(kept);
        ++serial_;
    }
}

} // namespace rocks
