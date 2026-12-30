// 고른 지형 component의 undo 기록(Docs/Design/Terrain 7.9.4절).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../TerrainEditorLog.h"
#include "TerrainSelectionStep.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Move.h>
#include <EditorBackend/Transactions/ObjectRemapTable.h>
#include <EditorBackend/Transactions/TransactionHistory.h>
#include <Terrain/World/TerrainInfo.h>
#include <Terrain/World/TerrainSelection.h>
#include <Terrain/World/TerrainWorldSubsystem.h>
#include <World/World.h>

namespace rocks {

namespace {

// list의 handle을 바꾸고 끝난 것을 뺀다(순서 유지). 바꿨거나 뺐는지를 돌려준다.
bool RemapSelectedComponents(Array<ObjectHandle>& list,
                             const editor::ObjectRemapTable& table) noexcept {
    bool isChanged = false;
    usize kept = 0;
    for (usize index = 0; index < list.Size(); ++index) {
        const ObjectHandle mapped = table.Map(list[index]);
        isChanged = isChanged || mapped != list[index];
        if (!mapped.IsNull()) {
            list[kept++] = mapped;
        }
    }

    (void)list.TryResize(kept); // 줄이기는 실패하지 않는다
    return isChanged;
}

Result<void> AddSelectionStep(editor::TransactionHistory& history, World& world,
                              const Guid& terrainGuid, Span<const ObjectHandle> before,
                              Span<const ObjectHandle> after) noexcept {
    auto made = UniquePtr<TerrainSelectionStep>::TryMake(TerrainAllocator(), world, terrainGuid);
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    if (auto filled = made.Value()->Init(before, after); !filled) {
        return filled;
    }

    if (auto reserved = history.ReserveStructural(); !reserved) {
        return reserved;
    }

    UniquePtr<editor::StructuralStep> step = Move(made.Value());
    auto recorded = history.RecordStructural(step);
    if (!recorded) {
        history.CancelReservation(1);
    }

    return recorded;
}

} // namespace

TerrainSelectionStep::TerrainSelectionStep(World& world, const Guid& terrainGuid) noexcept
    : world_(&world), terrainGuid_(terrainGuid) {
}

Result<void> TerrainSelectionStep::Record(editor::TransactionHistory& history, World& world,
                                          const Guid& terrainGuid, Span<const ObjectHandle> before,
                                          Span<const ObjectHandle> after) noexcept {
    auto recorded = AddSelectionStep(history, world, terrainGuid, before, after);
    if (!recorded) {
        Log::Error(LogTerrainEditor,
                   "The component selection of terrain {Terrain} could not be recorded: {Error}",
                   terrainGuid, ErrorCodeName(recorded.Error()));
    }

    return recorded;
}

Result<void> TerrainSelectionStep::Init(Span<const ObjectHandle> before,
                                        Span<const ObjectHandle> after) noexcept {
    before_.Clear();
    after_.Clear();
    if (auto copied = before_.TryAppend(before); !copied) {
        return copied;
    }

    return after_.TryAppend(after);
}

Result<void> TerrainSelectionStep::CheckApply() const noexcept {
    return Result<void>::Success();
}

Result<void> TerrainSelectionStep::Apply(bool toRedoSide) noexcept {
    changed_ = false;
    if (redoSide_ == toRedoSide) {
        return Result<void>::Success();
    }

    auto* subsystem = world_->GetSubsystem<TerrainWorldSubsystem>();
    const TerrainInfo* info = subsystem != nullptr ? subsystem->FindInfo(terrainGuid_) : nullptr;
    TerrainSelection* selection =
        subsystem != nullptr ? subsystem->FindSelection(terrainGuid_) : nullptr;
    if (info == nullptr || selection == nullptr) {
        redoSide_ = toRedoSide;
        return Result<void>::Success();
    }

    const Array<ObjectHandle>& target = toRedoSide ? before_ : after_;
    Array<ObjectHandle> present(TerrainAllocator());
    if (auto reserved = present.TryReserve(target.Size()); !reserved) {
        return reserved;
    }

    for (const ObjectHandle component : target) {
        if (info->ComponentKey(component).HasValue()) {
            (void)present.TryPushBack(component); // 자리를 확보했다
        }
    }

    const uint64 revision = selection->Revision();
    if (auto set = selection->SetComponents(present.View()); !set) {
        return set;
    }

    redoSide_ = toRedoSide;
    changed_ = selection->Revision() != revision;
    return Result<void>::Success();
}

usize TerrainSelectionStep::AppendChanged(Array<ObjectHandle>& revived,
                                          Array<ObjectHandle>& removed) const noexcept {
    (void)revived;
    (void)removed;
    return changed_ ? 1 : 0;
}

bool TerrainSelectionStep::Covers(ObjectHandle handle) const noexcept {
    (void)handle;
    return false;
}

Result<bool> TerrainSelectionStep::RemapObjects(const editor::ObjectRemapTable& table) noexcept {
    const bool isBeforeChanged = RemapSelectedComponents(before_, table);
    const bool isAfterChanged = RemapSelectedComponents(after_, table);
    return Result<bool>::Success(isBeforeChanged || isAfterChanged);
}

usize TerrainSelectionStep::SnapshotBytes() const noexcept {
    return (before_.Size() + after_.Size()) * sizeof(ObjectHandle);
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
