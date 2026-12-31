// 없어진 지형 component의 이웃 병합 예약(Docs/Design/Terrain 7.9.3절).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "TerrainEditorLog.h"

#include <Core/Containers/Array.h>
#include <Core/Containers/HashSet.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Guid.h>
#include <Core/Move.h>
#include <Core/Optional.h>
#include <Object/ObjectHandle.h>
#include <Terrain/World/TerrainInfo.h>
#include <Terrain/World/TerrainMergeKind.h>
#include <Terrain/World/TerrainWorldSubsystem.h>
#include <TerrainEditor/TerrainEditorComponentWatch.h>
#include <TerrainTools/World/TerrainComponentKeys.h>
#include <TerrainTools/World/TerrainHeightChanges.h>
#include <World/World.h>

namespace rocks {

Result<void> TerrainEditorComponentWatch::Record(const TerrainInfo& info, Entry& entry) noexcept {
    Array<ObjectHandle> components(TerrainAllocator());
    if (auto listed = info.ComponentsInRowMajorOrder(components); !listed) {
        return listed;
    }

    entry.keys.Clear();
    if (auto reserved = entry.keys.TryReserve(components.Size()); !reserved) {
        return reserved;
    }

    for (const ObjectHandle component : components) {
        if (const Optional<IntVec2> key = info.ComponentKey(component); key.HasValue()) {
            (void)entry.keys.TryPushBack(*key);
        }
    }

    entry.terrainGuid = info.TerrainGuid();
    entry.serial = info.Serial();
    entry.revision = info.ComponentsRevision();
    return Result<void>::Success();
}

void TerrainEditorComponentWatch::AddBaseline(const TerrainInfo& info) noexcept {
    Entry entry;
    auto recorded = Record(info, entry);
    if (recorded) {
        recorded = entries_.TryPushBack(Move(entry));
    }

    if (!recorded) {
        Log::Warning(LogTerrainEditor,
                     "Terrain {Terrain} components could not be listed; borders next to deleted "
                     "components may keep old normals: {Error}",
                     info.TerrainGuid(), ErrorCodeName(recorded.Error()));
    }
}

usize TerrainEditorComponentWatch::FindEntry(const Guid& terrainGuid) const noexcept {
    usize index = 0;
    while (index < entries_.Size() && entries_[index].terrainGuid != terrainGuid) {
        ++index;
    }

    return index;
}

bool TerrainEditorComponentWatch::RequestNeighbors(TerrainWorldSubsystem& subsystem,
                                                   const TerrainInfo& info,
                                                   const Entry& entry) noexcept {
    bool requested = false;
    for (const IntVec2& key : entry.keys) {
        if (!info.FindComponent(key).IsNull()) {
            continue;
        }

        for (const IntVec2& offset : TerrainComponentKeys::Neighbors) {
            const ObjectHandle neighbor = info.FindComponent(key + offset);
            if (neighbor.IsNull()) {
                continue;
            }

            if (auto reserved = subsystem.RequestMerge(info.TerrainGuid(), neighbor,
                                                       TerrainMergeKind::Heightmap);
                !reserved) {
                Log::Warning(LogTerrainEditor,
                             "Terrain {Terrain} merge next to a deleted component could not be "
                             "requested: {Error}",
                             info.TerrainGuid(), ErrorCodeName(reserved.Error()));
                continue;
            }

            requested = true;
        }
    }

    return requested;
}

void TerrainEditorComponentWatch::NoteCells(const TerrainInfo& info, const Entry& entry,
                                            TerrainHeightChanges& changes) noexcept {
    // 색인 번호가 다르면 모든 칸을 새로 놓았다(Resize). 앞의 칸은 격자가 달라 견줄 수 없다.
    const bool isSameIndex = entry.serial == info.Serial();
    HashSet<uint64> known(TerrainAllocator());
    Array<ObjectHandle> components(TerrainAllocator());
    Result<void> noted = info.ComponentsInRowMajorOrder(components);
    for (usize index = 0; noted && isSameIndex && index < entry.keys.Size(); ++index) {
        const IntVec2 key = entry.keys[index];
        if (auto added = known.Add(TerrainComponentKeys::Pack(key)); !added) {
            noted = Result<void>::Failure(added.Error());
        } else if (info.FindComponent(key).IsNull()) {
            noted = changes.AddComponent(info.TerrainGuid(), key, info.ComponentSizeQuads());
        }
    }

    for (usize index = 0; noted && index < components.Size(); ++index) {
        const Optional<IntVec2> key = info.ComponentKey(components[index]);
        if (key.HasValue() && !known.Contains(TerrainComponentKeys::Pack(*key))) {
            noted = changes.AddComponent(info.TerrainGuid(), *key, info.ComponentSizeQuads());
        }
    }

    if (!noted) {
        Log::Error(LogTerrainEditor,
                   "Terrain {Terrain} added or deleted components could not be recorded; objects "
                   "placed on them keep their old place: {Error}",
                   info.TerrainGuid(), ErrorCodeName(noted.Error()));
    }
}

void TerrainEditorComponentWatch::DropGone(const TerrainWorldSubsystem& subsystem) noexcept {
    for (usize index = entries_.Size(); index > 0; --index) {
        if (subsystem.FindInfo(entries_[index - 1].terrainGuid) == nullptr) {
            (void)entries_.TryRemoveAt(index - 1);
        }
    }
}

void TerrainEditorComponentWatch::Rebase() noexcept {
    entries_.Clear();
    const auto* subsystem = world_.GetSubsystem<TerrainWorldSubsystem>();
    if (subsystem == nullptr) {
        return;
    }

    for (usize index = 0; index < subsystem->InfoCount(); ++index) {
        AddBaseline(subsystem->InfoAt(index));
    }
}

void TerrainEditorComponentWatch::Clear() noexcept {
    entries_.Clear();
}

bool TerrainEditorComponentWatch::Check(TerrainHeightChanges* changes) noexcept {
    auto* subsystem = world_.GetSubsystem<TerrainWorldSubsystem>();
    if (subsystem == nullptr) {
        entries_.Clear();
        return false;
    }

    if (!entries_.IsEmpty()) {
        DropGone(*subsystem);
    }

    // 에디터가 레벨의 일부만 열 때 정한다(9.8.1절): 스트리밍으로 드나든 region의 칸은 편집이
    // 아니므로 견주지 않는다.
    bool requested = false;
    for (usize index = 0; index < subsystem->InfoCount(); ++index) {
        const TerrainInfo& info = subsystem->InfoAt(index);
        const usize found = FindEntry(info.TerrainGuid());
        if (found == entries_.Size()) {
            AddBaseline(info);
            continue;
        }

        Entry& entry = entries_[found];
        if (entry.serial == info.Serial() && entry.revision == info.ComponentsRevision()) {
            continue;
        }

        if (changes != nullptr) {
            NoteCells(info, entry, *changes);
        }

        if (entry.serial == info.Serial()) {
            // spline 변조의 원점이 지형의 최소 정점이고, 새 component에는 spline이 아직 없다.
            (void)subsystem->RequestSplineUpdate(info.TerrainGuid());
            requested = RequestNeighbors(*subsystem, info, entry) || requested;
        }

        if (auto recorded = Record(info, entry); !recorded) {
            Log::Warning(LogTerrainEditor,
                         "Terrain {Terrain} components could not be listed; its whole height merge "
                         "is requested instead: {Error}",
                         info.TerrainGuid(), ErrorCodeName(recorded.Error()));
            (void)entries_.TryRemoveAt(found);
            if (subsystem->RequestFullMerge(info.TerrainGuid(), TerrainMergeKind::Heightmap)) {
                requested = true;
            }
        }
    }

    return requested;
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
