// LOD 그룹 이웃의 드나듦과 이동(Docs/Design/Terrain 9.3.1절).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "TerrainEditorLog.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Guid.h>
#include <Core/Move.h>
#include <Core/Optional.h>
#include <Core/Text/StringView.h>
#include <Terrain/Components/TerrainComponent.generated.h>
#include <Terrain/Edit/TerrainComponentEditData.h>
#include <Terrain/Edit/TerrainNeighborEdges.h>
#include <Terrain/World/TerrainInfo.h>
#include <Terrain/World/TerrainMergeKind.h>
#include <Terrain/World/TerrainWorldSubsystem.h>
#include <TerrainEditor/TerrainEditorGroupWatch.h>
#include <TerrainTools/World/TerrainComponentKeys.h>
#include <TerrainTools/World/TerrainGroupCell.h>
#include <TerrainTools/World/TerrainGroupNeighbors.h>
#include <World/World.h>

namespace rocks {

namespace {

// 어긋난 까닭의 로그 문구다.
StringView EditorGroupFitReason(TerrainGroupFit fit) noexcept {
    switch (fit) {
    case TerrainGroupFit::Fits:
        return StringView("they have components at the same place");
    case TerrainGroupFit::ComponentSize:
        return StringView("their component sizes differ");
    case TerrainGroupFit::Scale:
        return StringView("their scales differ");
    case TerrainGroupFit::Rotation:
        return StringView("their rotations differ");
    case TerrainGroupFit::Grid:
        return StringView("their component grids do not line up");
    case TerrainGroupFit::Height:
        return StringView("their base heights differ");
    }

    return StringView("they do not fit");
}

// component에 이웃 줄이 하나라도 있는지다.
bool EditorGroupHasRows(const TerrainComponentEditData& data) noexcept {
    for (const TerrainNeighborEdge& edge : data.neighborEdges.directions) {
        if (!edge.heights.IsEmpty()) {
            return true;
        }
    }

    return false;
}

// 두 지형이 같은 자리에 component를 가지는지다(지형의 칸 = 다른 지형의 칸 + keyOffset).
Result<bool> EditorGroupOverlaps(const TerrainInfo& info, const TerrainInfo& other,
                                 IntVec2 keyOffset) noexcept {
    Array<ObjectHandle> components(TerrainAllocator());
    if (auto listed = info.ComponentsInRowMajorOrder(components); !listed) {
        return Result<bool>::Failure(listed.Error());
    }

    for (const ObjectHandle component : components) {
        const Optional<IntVec2> key = info.ComponentKey(component);
        if (key.HasValue() && !other.FindComponent(*key - keyOffset).IsNull()) {
            return Result<bool>::Success(true);
        }
    }

    return Result<bool>::Success(false);
}

} // namespace

bool TerrainEditorGroupWatch::Member::operator==(const Member& other) const noexcept {
    return terrainGuid == other.terrainGuid && serial == other.serial &&
           revision == other.revision && groupKey == other.groupKey &&
           componentSizeQuads == other.componentSizeQuads &&
           frame.translation == other.frame.translation && frame.rotation == other.frame.rotation &&
           frame.scale == other.frame.scale;
}

void TerrainEditorGroupWatch::Clear() noexcept {
    members_.Clear();
    relations_.Clear();
    mismatches_.Clear();
}

Result<void> TerrainEditorGroupWatch::CollectMembers(TerrainWorldSubsystem& subsystem,
                                                     Array<Member>& out) const noexcept {
    for (usize index = 0; index < subsystem.InfoCount(); ++index) {
        const TerrainInfo& info = subsystem.InfoAt(index);
        if (info.LodGroupKey() == 0) {
            continue;
        }

        // 위치를 읽을 수 없는 지형은 이웃이 될 수 없다.
        const Optional<Transform> frame = subsystem.TerrainToWorld(info.TerrainGuid());
        if (!frame.HasValue()) {
            continue;
        }

        Member member;
        member.terrainGuid = info.TerrainGuid();
        member.serial = info.Serial();
        member.revision = info.ComponentsRevision();
        member.groupKey = info.LodGroupKey();
        member.componentSizeQuads = info.ComponentSizeQuads();
        member.frame = *frame;
        if (auto added = out.TryPushBack(member); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

const TerrainEditorGroupWatch::Member*
TerrainEditorGroupWatch::FindMember(Span<const Member> members, const Guid& terrainGuid) noexcept {
    for (const Member& member : members) {
        if (member.terrainGuid == terrainGuid) {
            return &member;
        }
    }

    return nullptr;
}

bool TerrainEditorGroupWatch::IsNeighborRemoved(ObjectHandle component,
                                                usize direction) const noexcept {
    for (const Relation& relation : relations_) {
        if (relation.component != component || relation.direction != direction) {
            continue;
        }

        const auto* subsystem = world_.GetSubsystem<TerrainWorldSubsystem>();
        const TerrainInfo* info =
            subsystem != nullptr ? subsystem->FindInfo(relation.neighborTerrain) : nullptr;
        if (info != nullptr && info->ComponentKey(relation.neighborComponent).HasValue()) {
            // 옮겼거나 그룹을 바꿨다.
            return true;
        }

        // TODO(TN12b): 레벨은 남고 region만 내려간 이웃은 지운 것이 아니다.
        auto unloading = world_.IsLevelPendingDestroy(relation.neighborLevel);
        return unloading && !unloading.Value();
    }

    return false;
}

Result<bool> TerrainEditorGroupWatch::CheckComponent(const TerrainInfo& info,
                                                     const TerrainGroupNeighbors& group,
                                                     IntVec2 key, TerrainComponentEditData& data,
                                                     bool dropMissing,
                                                     Array<Relation>& relations) const noexcept {
    const ObjectHandle component = info.FindComponent(key);
    bool stale = false;
    for (usize direction = 0; direction < TerrainNeighborEdges::DirectionCount; ++direction) {
        const IntVec2 target = key + TerrainComponentKeys::Neighbors[direction];
        if (!info.FindComponent(target).IsNull()) {
            continue;
        }

        Array<uint16>& row = data.neighborEdges.directions[direction].heights;
        if (const Optional<TerrainGroupCell> cell = group.FindCell(target); cell.HasValue()) {
            Relation relation;
            relation.component = component;
            relation.direction = direction;
            relation.neighborTerrain = cell->terrainGuid;
            relation.neighborComponent = cell->component;
            const TerrainInfo* neighbor =
                world_.GetSubsystem<TerrainWorldSubsystem>()->FindInfo(cell->terrainGuid);
            if (auto level = world_.GetActorLevel(neighbor->ComponentProxy(cell->key))) {
                relation.neighborLevel = level.Value();
            }

            if (auto added = relations.TryPushBack(relation); !added) {
                return Result<bool>::Failure(added.Error());
            }

            stale = stale || !group.IsRowCurrent(*cell, direction, row.View());
            continue;
        }

        if (!row.IsEmpty() && (dropMissing || IsNeighborRemoved(component, direction))) {
            row.Clear();
            stale = true;
        }
    }

    return Result<bool>::Success(stale);
}

bool TerrainEditorGroupWatch::Request(TerrainWorldSubsystem& subsystem, const Guid& terrainGuid,
                                      ObjectHandle component, ObjectHandle proxy) noexcept {
    auto requested = subsystem.RequestMerge(terrainGuid, component, TerrainMergeKind::Heightmap);
    if (requested) {
        requested = subsystem.NoteProxyModified(terrainGuid, proxy);
    }

    if (!requested) {
        Log::Warning(LogTerrainEditor,
                     "Terrain {Terrain} merge next to another terrain of its LOD group could not "
                     "be requested: {Error}",
                     terrainGuid, ErrorCodeName(requested.Error()));
        return false;
    }

    return true;
}

Result<bool> TerrainEditorGroupWatch::CheckTerrain(TerrainWorldSubsystem& subsystem,
                                                   const Member& member,
                                                   Array<Relation>& relations) noexcept {
    auto group = TerrainGroupNeighbors::Find(world_, member.terrainGuid);
    if (!group) {
        return Result<bool>::Failure(group.Error());
    }

    const TerrainInfo* info = subsystem.FindInfo(member.terrainGuid);
    Array<ObjectHandle> components(TerrainAllocator());
    if (auto listed = info->ComponentsInRowMajorOrder(components); !listed) {
        return Result<bool>::Failure(listed.Error());
    }

    // 이 지형이 움직였거나 그룹을 바꿨으면 남은 줄은 앞 자리의 것이다.
    const Member* before = FindMember(members_.View(), member.terrainGuid);
    const bool dropMissing = before != nullptr && before->serial == member.serial &&
                             (before->groupKey != member.groupKey ||
                              !(before->frame.translation == member.frame.translation) ||
                              !(before->frame.rotation == member.frame.rotation) ||
                              !(before->frame.scale == member.frame.scale));
    bool requested = false;
    for (const ObjectHandle component : components) {
        const Optional<IntVec2> key = info->ComponentKey(component);
        if (!key.HasValue()) {
            continue;
        }

        Result<bool> checked = Result<bool>::Success(false);
        auto read = world_.With<TerrainComponent>(component, [&](TerrainComponent& value) noexcept {
            if (TerrainComponentEditData* data = value.EditData()) {
                checked = CheckComponent(*info, group.Value(), *key, *data, dropMissing, relations);
            }
        });
        if (!read || !checked) {
            return Result<bool>::Failure(!read ? read.Error() : checked.Error());
        }

        if (checked.Value() &&
            Request(subsystem, member.terrainGuid, component, info->ComponentProxy(*key))) {
            requested = true;
        }
    }

    return Result<bool>::Success(requested);
}

bool TerrainEditorGroupWatch::RequestLeft(TerrainWorldSubsystem& subsystem,
                                          const TerrainInfo& info) noexcept {
    Array<ObjectHandle> components(TerrainAllocator());
    if (auto listed = info.ComponentsInRowMajorOrder(components); !listed) {
        Log::Warning(LogTerrainEditor,
                     "Terrain {Terrain} left its LOD group, but its components could not be "
                     "listed; border normals may stay old: {Error}",
                     info.TerrainGuid(), ErrorCodeName(listed.Error()));
        return false;
    }

    bool requested = false;
    for (const ObjectHandle component : components) {
        ObjectHandle proxy;
        auto hasRows =
            world_.With<TerrainComponent>(component, [&](TerrainComponent& value) noexcept {
                proxy = value.GetOwner();
                const TerrainComponentEditData* data = value.EditData();
                return data != nullptr && EditorGroupHasRows(*data);
            });
        if (hasRows && hasRows.Value() &&
            Request(subsystem, info.TerrainGuid(), component, proxy)) {
            requested = true;
        }
    }

    return requested;
}

Result<void> TerrainEditorGroupWatch::ReportMismatches(const TerrainWorldSubsystem& subsystem,
                                                       Span<const Member> members) noexcept {
    Array<Mismatch> found(TerrainAllocator());
    for (usize first = 0; first < members.Size(); ++first) {
        for (usize second = first + 1; second < members.Size(); ++second) {
            const Member& left = members[first];
            const Member& right = members[second];
            if (left.groupKey != right.groupKey) {
                continue;
            }

            IntVec2 offset{};
            Mismatch mismatch;
            mismatch.first = left.terrainGuid;
            mismatch.second = right.terrainGuid;
            mismatch.fit = TerrainGroupNeighbors::Compare(
                left.componentSizeQuads, left.frame, right.componentSizeQuads, right.frame, offset);
            if (mismatch.fit == TerrainGroupFit::Fits) {
                auto overlaps = EditorGroupOverlaps(*subsystem.FindInfo(left.terrainGuid),
                                                    *subsystem.FindInfo(right.terrainGuid), offset);
                if (!overlaps) {
                    return Result<void>::Failure(overlaps.Error());
                }

                if (!overlaps.Value()) {
                    continue;
                }
            }

            if (auto added = found.TryPushBack(mismatch); !added) {
                return added;
            }
        }
    }

    for (const Mismatch& mismatch : found) {
        bool reported = false;
        for (const Mismatch& known : mismatches_) {
            reported = reported || known == mismatch;
        }

        if (!reported) {
            Log::Warning(LogTerrainEditor,
                         "Terrains {First} and {Second} are in the same LOD group, but {Reason}; "
                         "seams may appear between them",
                         mismatch.first, mismatch.second, EditorGroupFitReason(mismatch.fit));
        }
    }

    mismatches_ = Move(found);
    return Result<void>::Success();
}

bool TerrainEditorGroupWatch::Check() noexcept {
    auto* subsystem = world_.GetSubsystem<TerrainWorldSubsystem>();
    if (subsystem == nullptr) {
        Clear();
        return false;
    }

    Array<Member> members(TerrainAllocator());
    if (auto collected = CollectMembers(*subsystem, members); !collected) {
        Log::Warning(LogTerrainEditor, "Terrain LOD groups could not be checked: {Error}",
                     ErrorCodeName(collected.Error()));
        return false;
    }

    bool same = members.Size() == members_.Size();
    for (usize index = 0; same && index < members.Size(); ++index) {
        same = members[index] == members_[index];
    }

    if (same) {
        return false;
    }

    bool requested = false;
    for (const Member& before : members_) {
        const TerrainInfo* info = subsystem->FindInfo(before.terrainGuid);
        if (info != nullptr && info->Serial() == before.serial && info->LodGroupKey() == 0) {
            requested = RequestLeft(*subsystem, *info) || requested;
        }
    }

    Array<Relation> relations(TerrainAllocator());
    for (const Member& member : members) {
        auto checked = CheckTerrain(*subsystem, member, relations);
        if (!checked) {
            Log::Warning(LogTerrainEditor,
                         "Terrain {Terrain} could not be compared with the other terrains of its "
                         "LOD group; border normals may stay old: {Error}",
                         member.terrainGuid, ErrorCodeName(checked.Error()));
            continue;
        }

        requested = checked.Value() || requested;
    }

    if (auto reported = ReportMismatches(*subsystem, members.View()); !reported) {
        Log::Warning(LogTerrainEditor,
                     "Terrains of the same LOD group could not be checked for alignment: {Error}",
                     ErrorCodeName(reported.Error()));
    }

    members_ = Move(members);
    relations_ = Move(relations);
    return requested;
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
