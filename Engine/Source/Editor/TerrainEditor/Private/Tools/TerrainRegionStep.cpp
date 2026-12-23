// 선택 영역의 undo 기록(Docs/Design/Terrain 8.9.6절).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../TerrainEditorLog.h"
#include "TerrainRegionRecord.h"
#include "TerrainRegionStep.h"
#include "TerrainToolTarget.h"
#include "TerrainToolTransaction.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Move.h>
#include <EditorBackend/Transactions/TransactionHistory.h>
#include <Terrain/TerrainAllocator.h>
#include <Terrain/World/TerrainSelection.h>
#include <Terrain/World/TerrainWorldSubsystem.h>
#include <World/World.h>

namespace rocks {

namespace {

using RegionRecordResult = Result<SharedPtr<TerrainRegionRecord>>;

TerrainSelection* FindRegionSelection(World& world, const Guid& terrainGuid) noexcept {
    auto* subsystem = world.GetSubsystem<TerrainWorldSubsystem>();
    return subsystem != nullptr ? subsystem->FindSelection(terrainGuid) : nullptr;
}

RegionRecordResult AddRegionStep(editor::TransactionHistory& history, World& world,
                                 const Guid& terrainGuid) noexcept {
    const TerrainSelection* selection = FindRegionSelection(world, terrainGuid);
    if (selection == nullptr) {
        return RegionRecordResult::Failure(ErrorCode::NotFound);
    }

    auto record = SharedPtr<TerrainRegionRecord>::TryMake(TerrainAllocator(),
                                                          selection->ComponentSizeQuads());
    if (!record) {
        return record;
    }

    auto made = UniquePtr<TerrainRegionStep>::TryMake(TerrainAllocator(), world, terrainGuid,
                                                      record.Value());
    if (!made) {
        return RegionRecordResult::Failure(made.Error());
    }

    if (auto reserved = history.ReserveStructural(); !reserved) {
        return RegionRecordResult::Failure(reserved.Error());
    }

    UniquePtr<editor::StructuralStep> step = Move(made.Value());
    if (auto recorded = history.RecordStructural(step); !recorded) {
        history.CancelReservation(1);
        return RegionRecordResult::Failure(recorded.Error());
    }

    return record;
}

} // namespace

TerrainRegionStep::TerrainRegionStep(World& world, const Guid& terrainGuid,
                                     const SharedPtr<TerrainRegionRecord>& record) noexcept
    : world_(&world), terrainGuid_(terrainGuid), record_(record) {
}

TerrainRegionStep::~TerrainRegionStep() = default;

RegionRecordResult TerrainRegionStep::Record(editor::TransactionHistory& history, World& world,
                                             const Guid& terrainGuid) noexcept {
    auto recorded = AddRegionStep(history, world, terrainGuid);
    if (!recorded) {
        Log::Error(LogTerrainEditor,
                   "The region selection of terrain {Terrain} could not be recorded: {Error}",
                   terrainGuid, ErrorCodeName(recorded.Error()));
    }

    return recorded;
}

Result<void> TerrainRegionStep::ClearTiles(TerrainToolTarget& target,
                                           Span<const IntVec2> keys) noexcept {
    TerrainSelection* selection = target.Selection();
    if (selection == nullptr || !selection->HasAnyRegion()) {
        return Result<void>::Success();
    }

    SharedPtr<TerrainRegionRecord> record;
    Array<float> tile(TerrainAllocator());
    for (const IntVec2& key : keys) {
        if (auto copied = selection->CopyTile(key, tile); !copied) {
            return copied;
        }

        // 비울 것이 없는 칸은 기록하지 않는다.
        if (tile.IsEmpty()) {
            continue;
        }

        if (!record) {
            auto recorded = Record(target.History(), target.GetWorld(), target.TerrainGuid());
            if (!recorded) {
                return Result<void>::Failure(recorded.Error());
            }

            record = Move(recorded.Value());
        }

        if (auto captured = record->CaptureTile(*selection, key); !captured) {
            return captured;
        }

        tile.Clear();
        if (auto cleared = selection->SwapTile(key, tile); !cleared) {
            return cleared;
        }
    }

    return Result<void>::Success();
}

Result<void> TerrainRegionStep::Clear(TerrainToolTarget& target) noexcept {
    const TerrainSelection* selection = target.Selection();
    if (selection == nullptr || !selection->HasAnyRegion()) {
        return Result<void>::Success();
    }

    Array<IntVec2> keys(TerrainAllocator());
    if (auto listed = selection->RegionTiles(keys); !listed) {
        return listed;
    }

    TerrainToolTransaction transaction(target, "Clearing Region Selection");
    if (auto opened = transaction.Open(); !opened) {
        return opened;
    }

    if (auto cleared = ClearTiles(target, keys.View()); !cleared) {
        transaction.Cancel();
        return cleared;
    }

    transaction.Close();
    return Result<void>::Success();
}

Result<void> TerrainRegionStep::CheckApply() const noexcept {
    return Result<void>::Success();
}

Result<void> TerrainRegionStep::Apply(bool toRedoSide) noexcept {
    changed_ = 0;
    TerrainSelection* selection = FindRegionSelection(*world_, terrainGuid_);
    if (selection == nullptr) {
        return Result<void>::Success();
    }

    const uint64 revision = selection->Revision();
    auto moved = record_->Apply(*selection, toRedoSide);
    if (!moved) {
        changed_ = selection->Revision() != revision ? 1 : 0;
        return Result<void>::Failure(moved.Error());
    }

    changed_ = moved.Value();
    return Result<void>::Success();
}

usize TerrainRegionStep::AppendChanged(Array<ObjectHandle>& revived,
                                       Array<ObjectHandle>& removed) const noexcept {
    (void)revived;
    (void)removed;
    return changed_;
}

bool TerrainRegionStep::Covers(ObjectHandle handle) const noexcept {
    (void)handle;
    return false;
}

Result<bool> TerrainRegionStep::RemapObjects(const editor::ObjectRemapTable& table) noexcept {
    (void)table;
    return Result<bool>::Success(false);
}

usize TerrainRegionStep::SnapshotBytes() const noexcept {
    return record_->Bytes();
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
