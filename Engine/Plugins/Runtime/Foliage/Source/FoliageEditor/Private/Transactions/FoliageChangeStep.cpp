#include "FoliageChangeStep.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../FoliageEditorLog.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Move.h>
#include <EditorBackend/Transactions/ObjectRemapTable.h>
#include <World/World.h>

namespace rocks {

FoliageChangeStep::FoliageChangeStep(World& world, Array<Entry>&& entries,
                                     FoliageStepLevels&& levels) noexcept
    : world_(&world), entries_(Move(entries)), levels_(Move(levels)) {
}

Result<UniquePtr<editor::StructuralStep>>
FoliageChangeStep::Make(World& world, Array<FoliageBlockChange>&& changes) noexcept {
    using Out = Result<UniquePtr<editor::StructuralStep>>;
    Array<Entry> entries(FoliageAllocator());
    FoliageStepLevels levels;
    if (auto reserved = entries.TryReserve(changes.Size()); !reserved) {
        return Out::Failure(reserved.Error());
    }

    for (FoliageBlockChange& change : changes) {
        if (auto added = levels.Add(world, change.cell); !added) {
            return Out::Failure(added.Error());
        }

        Entry entry;
        entry.change = Move(change);
        (void)entries.TryPushBack(Move(entry));
    }

    auto made = UniquePtr<FoliageChangeStep>::TryMake(FoliageAllocator(), world, Move(entries),
                                                      Move(levels));
    if (!made) {
        return Out::Failure(made.Error());
    }

    return Out::Success(UniquePtr<editor::StructuralStep>(Move(made.Value())));
}

Result<void> FoliageChangeStep::CheckApply() const noexcept {
    return world_->CheckSettle();
}

Result<void> FoliageChangeStep::Apply(bool toRedoSide) noexcept {
    changed_ = 0;
    auto first = Result<void>::Success();
    for (usize index = 0; index < entries_.Size(); ++index) {
        // 되돌리기는 뒤에서부터, 다시 하기는 앞에서부터다.
        Entry& entry = entries_[toRedoSide ? entries_.Size() - 1 - index : index];
        if (entry.isUndone == toRedoSide && !entry.isPartial) {
            continue;
        }

        auto applied = ApplyFoliageChange(*world_, entry.change, toRedoSide);
        ++changed_;
        entry.isPartial = !applied;
        if (applied) {
            entry.isUndone = toRedoSide;
            continue;
        }

        Log::Error(LogFoliageEditor,
                   "Foliage of one cell could not be moved to its recorded state: {Error}",
                   ErrorCodeName(applied.Error()));
        if (first) {
            first = Move(applied);
        }
    }

    return first;
}

usize FoliageChangeStep::AppendChanged(Array<ObjectHandle>&, Array<ObjectHandle>&) const noexcept {
    return changed_;
}

bool FoliageChangeStep::Covers(ObjectHandle) const noexcept {
    return false;
}

void FoliageChangeStep::VisitPackageAnchors(editor::PackageAnchorVisitor& visitor) const noexcept {
    levels_.Visit(visitor);
}

Result<bool> FoliageChangeStep::RemapObjects(const editor::ObjectRemapTable& table) noexcept {
    auto remapped = levels_.Remap(table);
    if (!remapped) {
        return remapped;
    }

    bool isChanged = remapped.Value();
    usize kept = 0;
    for (usize index = 0; index < entries_.Size(); ++index) {
        const ObjectHandle mapped = table.Map(entries_[index].change.cell);
        isChanged = isChanged || mapped != entries_[index].change.cell;
        if (mapped.IsNull()) {
            continue;
        }

        entries_[index].change.cell = mapped;
        if (kept != index) {
            entries_[kept] = Move(entries_[index]);
        }

        ++kept;
    }

    (void)entries_.TryRemoveAt(kept, entries_.Size() - kept);
    return Result<bool>::Success(isChanged);
}

usize FoliageChangeStep::SnapshotBytes() const noexcept {
    usize bytes = 0;
    for (const Entry& entry : entries_) {
        const FoliageBlockChange& change = entry.change;
        bytes +=
            (change.before.Size() + change.after.Size()) * sizeof(FoliageInstance) +
            (change.actorsBefore.Size() + change.actorsAfter.Size()) * sizeof(FoliageInstanceActor);
    }

    return bytes;
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
