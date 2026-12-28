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

bool ControlRigDriverSubsystem::HasSame(Span<const Entry> entries, ObjectHandle rig,
                                        Span<const ObjectHandle> components) noexcept {
    usize count = 0;
    for (const Entry& entry : entries) {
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

bool ControlRigDriverSubsystem::Erase(Array<Entry>& entries, ObjectHandle rig) noexcept {
    usize kept = 0;
    for (usize index = 0; index < entries.Size(); ++index) {
        if (entries[index].rig != rig) {
            entries[kept++] = entries[index];
        }
    }

    const bool isErased = kept != entries.Size();
    if (isErased) {
        (void)entries.TryResize(kept);
    }

    return isErased;
}

Result<bool> ControlRigDriverSubsystem::Replace(Array<Entry>& entries, ObjectHandle rig,
                                                Span<const ObjectHandle> components) noexcept {
    if (HasSame(entries.View(), rig, components)) {
        return Result<bool>::Success(false);
    }

    if (auto reserved = entries.TryReserve(entries.Size() + components.Size()); !reserved) {
        return Result<bool>::Failure(reserved.Error());
    }

    (void)Erase(entries, rig);
    for (const ObjectHandle component : components) {
        (void)entries.TryPushBack(Entry{component, rig});
    }

    return Result<bool>::Success(true);
}

Result<void> ControlRigDriverSubsystem::SetDriven(ObjectHandle rig,
                                                  Span<const ObjectHandle> components) noexcept {
    const auto replaced = Replace(entries_, rig, components);
    if (!replaced) {
        return Result<void>::Failure(replaced.Error());
    }

    serial_ += replaced.Value() ? 1 : 0;
    return Result<void>::Success();
}

Result<void> ControlRigDriverSubsystem::SetRead(ObjectHandle rig,
                                                Span<const ObjectHandle> components) noexcept {
    const auto replaced = Replace(read_, rig, components);
    return replaced ? Result<void>::Success() : Result<void>::Failure(replaced.Error());
}

Result<void> ControlRigDriverSubsystem::CollectReaders(ObjectHandle rig,
                                                       Array<ObjectHandle>& out) const noexcept {
    out.Clear();
    for (const Entry& driven : entries_) {
        if (driven.rig != rig) {
            continue;
        }

        for (const Entry& read : read_) {
            if (read.component != driven.component || read.rig == rig) {
                continue;
            }

            bool isAdded = false;
            for (const ObjectHandle reader : out) {
                isAdded = isAdded || reader == read.rig;
            }

            if (isAdded) {
                continue;
            }

            if (auto added = out.TryPushBack(read.rig); !added) {
                return added;
            }
        }
    }

    return Result<void>::Success();
}

void ControlRigDriverSubsystem::Remove(ObjectHandle rig) noexcept {
    (void)Erase(read_, rig);
    serial_ += Erase(entries_, rig) ? 1 : 0;
}

} // namespace rocks
