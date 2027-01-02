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

namespace {

Result<void> ApplyRecordedFoliage(World& world, const FoliageBlockChange& change,
                                  bool toBefore) noexcept {
    return ApplyFoliageChange(world, change, toBefore);
}

Result<void> ApplyRecordedFoliage(World& world, const FoliageBaseChange& change,
                                  bool toBefore) noexcept {
    return ApplyFoliageBaseChange(world, change, toBefore);
}

Result<void> ApplyRecordedFoliage(World& world, const FoliageVolumeChange& change,
                                  bool toBefore) noexcept {
    return ApplyFoliageVolumeChange(world, change, toBefore);
}

template <class Change>
Result<void> TakeFoliageChanges(World& world, Array<Change>&& changes, FoliageStepLevels& levels,
                                Array<FoliageChangeStep::Entry<Change>>& out) noexcept {
    if (auto reserved = out.TryReserve(changes.Size()); !reserved) {
        return reserved;
    }

    for (Change& change : changes) {
        if (auto added = levels.Add(world, change.cell); !added) {
            return added;
        }

        FoliageChangeStep::Entry<Change> entry;
        entry.change = Move(change);
        (void)out.TryPushBack(Move(entry));
    }

    return Result<void>::Success();
}

usize FoliageRowBytes(const FoliageBaseRef& row) noexcept {
    return sizeof(FoliageBaseRef) + row.component.subPath.ByteCount();
}

usize FoliageRowBytes(const SoftEntityId& row) noexcept {
    return sizeof(SoftEntityId) + row.subPath.ByteCount();
}

} // namespace

FoliageChangeStep::FoliageChangeStep(World& world, Array<BlockEntry>&& blocks,
                                     Array<BaseEntry>&& bases, Array<VolumeEntry>&& volumes,
                                     FoliageStepLevels&& levels) noexcept
    : world_(&world), blocks_(Move(blocks)), bases_(Move(bases)), volumes_(Move(volumes)),
      levels_(Move(levels)) {
}

Result<UniquePtr<editor::StructuralStep>>
FoliageChangeStep::Make(World& world, Array<FoliageBlockChange>&& changes,
                        FoliageRowChanges&& rows) noexcept {
    using Out = Result<UniquePtr<editor::StructuralStep>>;
    Array<BlockEntry> blockEntries(FoliageAllocator());
    Array<BaseEntry> baseEntries(FoliageAllocator());
    Array<VolumeEntry> volumeEntries(FoliageAllocator());
    FoliageStepLevels levels;
    auto taken = TakeFoliageChanges(world, Move(changes), levels, blockEntries);
    if (taken) {
        taken = TakeFoliageChanges(world, Move(rows.bases), levels, baseEntries);
    }

    if (taken) {
        taken = TakeFoliageChanges(world, Move(rows.volumes), levels, volumeEntries);
    }

    if (!taken) {
        return Out::Failure(taken.Error());
    }

    auto made =
        UniquePtr<FoliageChangeStep>::TryMake(FoliageAllocator(), world, Move(blockEntries),
                                              Move(baseEntries), Move(volumeEntries), Move(levels));
    if (!made) {
        return Out::Failure(made.Error());
    }

    return Out::Success(UniquePtr<editor::StructuralStep>(Move(made.Value())));
}

Result<void> FoliageChangeStep::CheckApply() const noexcept {
    return world_->CheckSettle();
}

template <class Change>
void FoliageChangeStep::ApplyEach(Array<Entry<Change>>& entries, bool toRedoSide,
                                  Result<void>& first) noexcept {
    for (usize index = 0; index < entries.Size(); ++index) {
        // 되돌리기는 뒤에서부터, 다시 하기는 앞에서부터다.
        Entry<Change>& entry = entries[toRedoSide ? entries.Size() - 1 - index : index];
        if (entry.isUndone == toRedoSide && !entry.isPartial) {
            continue;
        }

        auto applied = ApplyRecordedFoliage(*world_, entry.change, toRedoSide);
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
}

Result<void> FoliageChangeStep::Apply(bool toRedoSide) noexcept {
    changed_ = 0;
    auto first = Result<void>::Success();
    ApplyEach(blocks_, toRedoSide, first);
    ApplyEach(bases_, toRedoSide, first);
    ApplyEach(volumes_, toRedoSide, first);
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

template <class Change>
bool FoliageChangeStep::RemapEach(Array<Entry<Change>>& entries,
                                  const editor::ObjectRemapTable& table) noexcept {
    bool isChanged = false;
    usize kept = 0;
    for (usize index = 0; index < entries.Size(); ++index) {
        const ObjectHandle mapped = table.Map(entries[index].change.cell);
        isChanged = isChanged || mapped != entries[index].change.cell;
        if (mapped.IsNull()) {
            continue;
        }

        entries[index].change.cell = mapped;
        if (kept != index) {
            entries[kept] = Move(entries[index]);
        }

        ++kept;
    }

    (void)entries.TryRemoveAt(kept, entries.Size() - kept);
    return isChanged;
}

Result<bool> FoliageChangeStep::RemapObjects(const editor::ObjectRemapTable& table) noexcept {
    auto remapped = levels_.Remap(table);
    if (!remapped) {
        return remapped;
    }

    const bool hasBlocks = RemapEach(blocks_, table);
    const bool hasBases = RemapEach(bases_, table);
    const bool hasVolumes = RemapEach(volumes_, table);
    return Result<bool>::Success(remapped.Value() || hasBlocks || hasBases || hasVolumes);
}

usize FoliageChangeStep::SnapshotBytes() const noexcept {
    usize bytes = 0;
    for (const BlockEntry& entry : blocks_) {
        const FoliageBlockChange& change = entry.change;
        bytes +=
            (change.before.Size() + change.after.Size()) * sizeof(FoliageInstance) +
            (change.actorsBefore.Size() + change.actorsAfter.Size()) * sizeof(FoliageInstanceActor);
    }

    for (const BaseEntry& entry : bases_) {
        bytes += FoliageRowBytes(entry.change.before) + FoliageRowBytes(entry.change.after);
    }

    for (const VolumeEntry& entry : volumes_) {
        bytes += FoliageRowBytes(entry.change.before) + FoliageRowBytes(entry.change.after);
    }

    return bytes;
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
