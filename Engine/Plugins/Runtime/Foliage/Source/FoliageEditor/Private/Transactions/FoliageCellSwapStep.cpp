#include "FoliageCellSwapStep.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../FoliageEditorLog.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Move.h>
#include <EditorBackend/Transactions/ObjectRemapTable.h>
#include <World/World.h>

namespace rocks {

FoliageCellSwapStep::FoliageCellSwapStep(World& world, Array<Entry>&& entries,
                                         FoliageStepLevels&& levels) noexcept
    : world_(&world), entries_(Move(entries)), levels_(Move(levels)) {
}

Result<UniquePtr<editor::StructuralStep>>
FoliageCellSwapStep::Make(World& world, Array<FoliageCellSwap>&& swaps) noexcept {
    using Out = Result<UniquePtr<editor::StructuralStep>>;
    Array<Entry> entries(FoliageAllocator());
    FoliageStepLevels levels;
    if (auto reserved = entries.TryReserve(swaps.Size()); !reserved) {
        return Out::Failure(reserved.Error());
    }

    for (FoliageCellSwap& swap : swaps) {
        if (auto added = levels.Add(world, swap.cell); !added) {
            return Out::Failure(added.Error());
        }

        Entry entry;
        entry.swap = Move(swap);
        (void)entries.TryPushBack(Move(entry));
    }

    auto made = UniquePtr<FoliageCellSwapStep>::TryMake(FoliageAllocator(), world, Move(entries),
                                                        Move(levels));
    if (!made) {
        return Out::Failure(made.Error());
    }

    return Out::Success(UniquePtr<editor::StructuralStep>(Move(made.Value())));
}

Result<void> FoliageCellSwapStep::CheckApply() const noexcept {
    return world_->CheckSettle();
}

Result<void> FoliageCellSwapStep::Apply(bool toRedoSide) noexcept {
    changed_ = 0;
    auto first = Result<void>::Success();
    for (Entry& entry : entries_) {
        if (entry.isUndone == toRedoSide) {
            continue;
        }

        auto swapped = SwapFoliageCell(*world_, entry.swap);
        if (swapped) {
            entry.isUndone = toRedoSide;
            ++changed_;
            continue;
        }

        Log::Error(LogFoliageEditor, "The data of one foliage cell could not be swapped: {Error}",
                   ErrorCodeName(swapped.Error()));
        if (first) {
            first = Move(swapped);
        }
    }

    return first;
}

usize FoliageCellSwapStep::AppendChanged(Array<ObjectHandle>&,
                                         Array<ObjectHandle>&) const noexcept {
    return changed_;
}

bool FoliageCellSwapStep::Covers(ObjectHandle) const noexcept {
    return false;
}

void FoliageCellSwapStep::VisitPackageAnchors(
    editor::PackageAnchorVisitor& visitor) const noexcept {
    levels_.Visit(visitor);
}

Result<bool> FoliageCellSwapStep::RemapObjects(const editor::ObjectRemapTable& table) noexcept {
    auto remapped = levels_.Remap(table);
    if (!remapped) {
        return remapped;
    }

    bool isChanged = remapped.Value();
    usize kept = 0;
    for (usize index = 0; index < entries_.Size(); ++index) {
        const ObjectHandle mapped = table.Map(entries_[index].swap.cell);
        isChanged = isChanged || mapped != entries_[index].swap.cell;
        if (mapped.IsNull()) {
            continue;
        }

        entries_[index].swap.cell = mapped;
        if (kept != index) {
            entries_[kept] = Move(entries_[index]);
        }

        ++kept;
    }

    (void)entries_.TryRemoveAt(kept, entries_.Size() - kept);
    return Result<bool>::Success(isChanged);
}

usize FoliageCellSwapStep::SnapshotBytes() const noexcept {
    usize bytes = 0;
    for (const Entry& entry : entries_) {
        bytes += entry.swap.data.ByteSize();
    }

    return bytes;
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
