// 주인 지형 편집을 열린 region에 전파(Docs/Design/Terrain 2.7절 TN2d6).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "TerrainEditorLog.h"

#include <Base/Guid.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Guid.h>
#include <Core/Move.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <Object/EditChange.h>
#include <Terrain/Actors/Terrain.generated.h>
#include <Terrain/Actors/TerrainSharedProperties.h>
#include <Terrain/World/TerrainInfo.h>
#include <Terrain/World/TerrainWorldSubsystem.h>
#include <TerrainEditor/TerrainEditorPropagation.h>
#include <World/World.h>

namespace rocks {

namespace {

// 전파 편집 하나의 실패와 region 거부를 Error 로그로 남긴다. what은 전파한 값의 이름이다.
void EditorPropagationReport(const char* what, const Guid& terrainGuid, usize regionCount,
                             const Result<EditOutcome>& edited) noexcept {
    if (!edited) {
        Log::Error(LogTerrainEditor,
                   "Terrain {Terrain} {What} could not be copied to its {Count} region(s): {Error}",
                   terrainGuid, StringView(what), regionCount, ErrorCodeName(edited.Error()));
        return;
    }

    const EditOutcome& outcome = edited.Value();
    if (outcome.failed != 0 || outcome.partial != 0) {
        Log::Error(LogTerrainEditor,
                   "Terrain {Terrain} {What} could not be copied to {Failed} of its {Count} "
                   "region(s): {Error}",
                   terrainGuid, StringView(what), outcome.failed + outcome.partial, regionCount,
                   ErrorCodeName(outcome.firstError));
    }
}

} // namespace

bool TerrainEditorPropagation::EditsSharedProperty(const EditBatch& batch) noexcept {
    if (batch.items.IsEmpty()) {
        return !HasEditKind(batch.kind, EditChangeKind::Interactive);
    }

    for (const EditItem& item : batch.items) {
        const EditChangeKind kind = batch.kind == EditChangeKind::General ? item.kind : batch.kind;
        if (!HasEditKind(kind, EditChangeKind::Interactive) && !item.path.steps.IsEmpty() &&
            FindTerrainSharedPropertyByField(item.path.steps[0].fieldId) != nullptr) {
            return true;
        }
    }

    return false;
}

TerrainEditorPropagation::PendingOwner*
TerrainEditorPropagation::FindOrAdd(ObjectHandle terrain, uint64 transaction) noexcept {
    for (PendingOwner& owner : pending_) {
        if (owner.terrain == terrain && owner.transaction == transaction) {
            return &owner;
        }
    }

    PendingOwner made;
    made.terrain = terrain;
    made.transaction = transaction;
    if (auto added = pending_.TryPushBack(made); !added) {
        Log::Error(LogTerrainEditor,
                   "An edit of terrain actor {Slot}:{Generation} will not be copied to its "
                   "regions: {Error}",
                   terrain.slot, terrain.generation, ErrorCodeName(added.Error()));
        return nullptr;
    }

    return &pending_[pending_.Size() - 1];
}

void TerrainEditorPropagation::MarkShared(ObjectHandle terrain, uint64 transaction) noexcept {
    if (PendingOwner* owner = FindOrAdd(terrain, transaction)) {
        owner->shared = true;
    }
}

void TerrainEditorPropagation::MarkTransform(ObjectHandle terrain, uint64 transaction) noexcept {
    if (PendingOwner* owner = FindOrAdd(terrain, transaction)) {
        owner->transform = true;
    }
}

bool TerrainEditorPropagation::AnyOf(uint64 transaction) const noexcept {
    for (const PendingOwner& owner : pending_) {
        if (owner.transaction == transaction) {
            return true;
        }
    }

    return false;
}

void TerrainEditorPropagation::ClearTransaction(uint64 transaction) noexcept {
    for (usize index = pending_.Size(); index > 0; --index) {
        if (pending_[index - 1].transaction == transaction) {
            (void)pending_.TryRemoveAt(index - 1, 1);
        }
    }
}

void TerrainEditorPropagation::FlushTransaction(uint64 transaction) noexcept {
    // 쓰기가 관찰자를 다시 부르므로 항목을 먼저 떼어 낸다(region 쓰기는 다시 표시되지 않아 같은
    // transaction의 항목은 줄기만 한다).
    usize index = 0;
    while (index < pending_.Size()) {
        if (pending_[index].transaction != transaction) {
            ++index;
            continue;
        }

        const PendingOwner owner = pending_[index];
        (void)pending_.TryRemoveAt(index, 1);
        FlushOwner(owner);
    }
}

void TerrainEditorPropagation::FlushAll() noexcept {
    // 쓰기가 관찰자를 다시 부르므로 목록을 먼저 떼어 낸다.
    const Array<PendingOwner> owners(Move(pending_));
    pending_.Clear();
    for (const PendingOwner& owner : owners) {
        FlushOwner(owner);
    }
}

void TerrainEditorPropagation::FlushOwner(const PendingOwner& owner) noexcept {
    if (world_.IsPendingDestroy(owner.terrain)) {
        return;
    }

    auto guid = world_.With<Terrain>(owner.terrain,
                                     [](Terrain& value) noexcept { return value.terrainGuid; });
    if (!guid) {
        // 편집 뒤 없앤 주인은 전파할 것이 없다.
        if (guid.Error() != ErrorCode::StaleHandle && guid.Error() != ErrorCode::Destroyed) {
            Log::Error(LogTerrainEditor,
                       "An edit of terrain actor {Slot}:{Generation} could not be copied to its "
                       "regions: {Error}",
                       owner.terrain.slot, owner.terrain.generation, ErrorCodeName(guid.Error()));
        }

        return;
    }

    const auto* subsystem = world_.GetSubsystem<TerrainWorldSubsystem>();
    const TerrainInfo* info = subsystem != nullptr ? subsystem->FindInfo(guid.Value()) : nullptr;
    if (info == nullptr || info->Owner() != owner.terrain || info->RegionCount() == 0) {
        return;
    }

    // 쓰기가 지형 색인을 바꿀 수 있으므로 region 목록을 먼저 옮긴다.
    Array<ObjectHandle> regions(TerrainAllocator());
    for (usize index = 0; index < info->RegionCount(); ++index) {
        const ObjectHandle region = info->RegionAt(index);
        // 파괴 대기 region은 정리될 때까지 색인에 남는데, 편집이 거부해 나머지 region까지 막는다.
        if (world_.IsPendingDestroy(region)) {
            continue;
        }

        if (auto added = regions.TryPushBack(region); !added) {
            Log::Error(LogTerrainEditor,
                       "Terrain {Terrain} could not list its regions to copy an edit: {Error}",
                       guid.Value(), ErrorCodeName(added.Error()));
            return;
        }
    }

    if (owner.shared) {
        EditorPropagationReport("shared properties", guid.Value(), regions.Size(),
                                CopyTerrainSharedProperties(world_, owner.terrain, regions.View()));
    }

    if (owner.transform) {
        EditorPropagationReport("transform", guid.Value(), regions.Size(),
                                EditTerrainRegionTransforms(world_, owner.terrain, regions.View()));
    }
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
