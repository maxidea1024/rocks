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

// 두 지형이 같은 자리에 component를 가지는지다(지형의 칸 = 다른 지형의 칸 + keyOffset).
Result<bool> EditorGroupOverlaps(const TerrainInfo& info, const TerrainInfo& other,
                                 IntVec2 keyOffset) noexcept {
    IntVec2 minimum{};
    IntVec2 maximum{};
    IntVec2 otherMinimum{};
    IntVec2 otherMaximum{};
    if (!info.ComponentBounds(minimum, maximum) ||
        !other.ComponentBounds(otherMinimum, otherMaximum)) {
        return Result<bool>::Success(false);
    }

    otherMinimum = otherMinimum + keyOffset;
    otherMaximum = otherMaximum + keyOffset;
    if (minimum.x > otherMaximum.x || minimum.y > otherMaximum.y || maximum.x < otherMinimum.x ||
        maximum.y < otherMinimum.y) {
        return Result<bool>::Success(false);
    }

    // component가 적은 쪽을 훑는다.
    const bool walkInfo = info.ComponentCount() <= other.ComponentCount();
    const TerrainInfo& walked = walkInfo ? info : other;
    const TerrainInfo& searched = walkInfo ? other : info;
    const IntVec2 toSearched = walkInfo ? IntVec2{-keyOffset.x, -keyOffset.y} : keyOffset;
    Array<ObjectHandle> components(TerrainAllocator());
    if (auto listed = walked.ComponentsInRowMajorOrder(components); !listed) {
        return Result<bool>::Failure(listed.Error());
    }

    for (const ObjectHandle component : components) {
        const Optional<IntVec2> key = walked.ComponentKey(component);
        if (key.HasValue() && !searched.FindComponent(*key + toSearched).IsNull()) {
            return Result<bool>::Success(true);
        }
    }

    return Result<bool>::Success(false);
}

bool EditorGroupContains(Span<const Guid> guids, const Guid& guid) noexcept {
    for (const Guid& entry : guids) {
        if (entry == guid) {
            return true;
        }
    }

    return false;
}

// 없으면 더한다.
Result<void> EditorGroupAddUnique(Array<Guid>& guids, const Guid& guid) noexcept {
    return EditorGroupContains(guids.View(), guid) ? Result<void>::Success()
                                                   : guids.TryPushBack(guid);
}

// key 칸의 여덟 이웃 칸 가운데 자기 지형의 component가 없는 칸이 있는지다.
bool EditorGroupIsBorder(const TerrainInfo& info, IntVec2 key) noexcept {
    for (const IntVec2 offset : TerrainComponentKeys::Neighbors) {
        if (info.FindComponent(key + offset).IsNull()) {
            return true;
        }
    }

    return false;
}

// component의 Heightmap 병합과 그 proxy의 재저장을 예약한다.
Result<void> EditorGroupRequest(TerrainWorldSubsystem& subsystem, const Guid& terrainGuid,
                                ObjectHandle component, ObjectHandle proxy) noexcept {
    if (auto requested =
            subsystem.RequestMerge(terrainGuid, component, TerrainMergeKind::Heightmap);
        !requested) {
        return requested;
    }

    return subsystem.NoteProxyModified(terrainGuid, proxy);
}

} // namespace

bool TerrainEditorGroupWatch::Member::SameState(const Member& other) const noexcept {
    return terrainGuid == other.terrainGuid && serial == other.serial &&
           revision == other.revision && groupKey == other.groupKey &&
           componentSizeQuads == other.componentSizeQuads && hasOwner == other.hasOwner &&
           frame.translation == other.frame.translation && frame.rotation == other.frame.rotation &&
           frame.scale == other.frame.scale;
}

void TerrainEditorGroupWatch::Clear() noexcept {
    members_.Clear();
    mismatches_.Clear();
    removed_.Clear();
    left_.Clear();
    recheckAll_ = false;
}

bool TerrainEditorGroupWatch::ReadMember(TerrainWorldSubsystem& subsystem, const TerrainInfo& info,
                                         Member& out) noexcept {
    if (info.LodGroupKey() == 0) {
        return false;
    }

    const Optional<Transform> frame = subsystem.TerrainToWorld(info.TerrainGuid());
    if (!frame.HasValue()) {
        return false;
    }

    out.terrainGuid = info.TerrainGuid();
    out.serial = info.Serial();
    out.revision = info.ComponentsRevision();
    out.groupKey = info.LodGroupKey();
    out.componentSizeQuads = info.ComponentSizeQuads();
    out.hasOwner = !info.Owner().IsNull();
    out.frame = *frame;
    return true;
}

TerrainEditorGroupWatch::Member*
TerrainEditorGroupWatch::FindMember(Span<Member> members, const Guid& terrainGuid) noexcept {
    for (Member& member : members) {
        if (member.terrainGuid == terrainGuid) {
            return &member;
        }
    }

    return nullptr;
}

bool TerrainEditorGroupWatch::Touches(const Member& member, const Member& other) noexcept {
    IntVec2 offset{};
    if (member.groupKey != other.groupKey || !member.hasBounds || !other.hasBounds ||
        TerrainGroupNeighbors::Compare(member.componentSizeQuads, member.frame,
                                       other.componentSizeQuads, other.frame,
                                       offset) != TerrainGroupFit::Fits) {
        return false;
    }

    const IntVec2 minimum = other.minimum + offset;
    const IntVec2 maximum = other.maximum + offset;
    return member.minimum.x <= maximum.x + 1 && member.minimum.y <= maximum.y + 1 &&
           member.maximum.x >= minimum.x - 1 && member.maximum.y >= minimum.y - 1;
}

bool TerrainEditorGroupWatch::IsSettled() const noexcept {
    auto* subsystem = world_.GetSubsystem<TerrainWorldSubsystem>();
    if (subsystem == nullptr) {
        return members_.IsEmpty();
    }

    usize count = 0;
    for (usize index = 0; index < subsystem->InfoCount(); ++index) {
        Member now;
        if (!ReadMember(*subsystem, subsystem->InfoAt(index), now)) {
            continue;
        }

        if (count == members_.Size() || !members_[count].SameState(now)) {
            return false;
        }

        ++count;
    }

    return count == members_.Size();
}

Result<void> TerrainEditorGroupWatch::CollectMembers(TerrainWorldSubsystem& subsystem,
                                                     Array<Member>& out) const noexcept {
    for (usize index = 0; index < subsystem.InfoCount(); ++index) {
        const TerrainInfo& info = subsystem.InfoAt(index);
        Member member;
        if (!ReadMember(subsystem, info, member)) {
            continue;
        }

        member.hasBounds = info.ComponentBounds(member.minimum, member.maximum);
        const ObjectHandle proxy = member.hasOwner           ? info.Owner()
                                   : info.RegionCount() != 0 ? info.RegionAt(0)
                                                             : ObjectHandle{};
        if (auto level = world_.GetActorLevel(proxy)) {
            member.level = level.Value();
        }

        member.anchor = member.frame;
        member.changed = true;
        if (auto added = out.TryPushBack(Move(member)); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

void TerrainEditorGroupWatch::FollowMembers(Span<Member> members) noexcept {
    for (Member& before : members_) {
        before.changed = true;
    }

    for (Member& member : members) {
        Member* before = FindMember(members_.View(), member.terrainGuid);
        if (before == nullptr || before->serial != member.serial) {
            continue;
        }

        IntVec2 offset{};
        const bool stayed =
            before->groupKey == member.groupKey &&
            TerrainGroupNeighbors::Compare(before->componentSizeQuads, before->anchor,
                                           member.componentSizeQuads, member.frame,
                                           offset) == TerrainGroupFit::Fits &&
            offset == IntVec2{};
        if (stayed) {
            member.anchor = before->anchor;
        }

        member.dropMissing = before->dropMissing || !stayed;
        member.failed = before->failed;
        member.rowSources = Move(before->rowSources);
        member.changed = recheckAll_ || !before->SameState(member);
        before->changed = member.changed;
    }
}

void TerrainEditorGroupWatch::NoteDeparted(const TerrainWorldSubsystem& subsystem) noexcept {
    for (usize index = removed_.Size(); index-- > 0;) {
        if (subsystem.FindInfo(removed_[index]) != nullptr) {
            (void)removed_.TryRemoveAt(index);
        }
    }

    for (const Member& before : members_) {
        const TerrainInfo* info = subsystem.FindInfo(before.terrainGuid);
        Result<void> noted = Result<void>::Success();
        if (info == nullptr) {
            // TODO(TN12b): 레벨은 남고 region만 내려간 지형은 지운 것이 아니다.
            auto unloading = world_.IsLevelPendingDestroy(before.level);
            if (unloading && !unloading.Value()) {
                noted = EditorGroupAddUnique(removed_, before.terrainGuid);
            }
        } else if (info->Serial() == before.serial && info->LodGroupKey() == 0) {
            noted = EditorGroupAddUnique(left_, before.terrainGuid);
        }

        if (!noted) {
            Log::Warning(LogTerrainEditor,
                         "Terrain {Terrain} left its LOD group, but that could not be noted; "
                         "border normals may stay old: {Error}",
                         before.terrainGuid, ErrorCodeName(noted.Error()));
        }
    }
}

bool TerrainEditorGroupWatch::IsAffected(const Member& member,
                                         Span<const Member> members) const noexcept {
    if (member.changed || member.failed) {
        return true;
    }

    const auto related = [&](Span<const Member> others) noexcept {
        for (const Member& other : others) {
            if (other.changed &&
                (EditorGroupContains(member.rowSources.View(), other.terrainGuid) ||
                 Touches(member, other))) {
                return true;
            }
        }

        return false;
    };
    return related(members) || related(members_.View());
}

Result<bool> TerrainEditorGroupWatch::CheckComponent(const TerrainInfo& info,
                                                     const TerrainGroupNeighbors& group,
                                                     IntVec2 key, const TerrainNeighborEdges& edges,
                                                     bool dropMissing, uint8& dropped,
                                                     Array<Guid>& rowSources) const noexcept {
    bool stale = false;
    for (usize direction = 0; direction < TerrainNeighborEdges::DirectionCount; ++direction) {
        const IntVec2 target = key + TerrainComponentKeys::Neighbors[direction];
        if (!info.FindComponent(target).IsNull()) {
            continue;
        }

        const TerrainNeighborEdge& edge = edges.directions[direction];
        Guid source = edge.terrainGuid;
        if (const Optional<TerrainGroupCell> cell = group.FindCell(target); cell.HasValue()) {
            stale = stale || !group.IsRowCurrent(*cell, direction, edge);
            source = cell->terrainGuid;
        } else if (edge.IsEmpty()) {
            continue;
        } else if (dropMissing || !group.KeepsRow(source) ||
                   EditorGroupContains(removed_.View(), source)) {
            dropped = static_cast<uint8>(dropped | (1u << direction));
            stale = true;
            continue;
        }

        if (auto added = EditorGroupAddUnique(rowSources, source); !added) {
            return Result<bool>::Failure(added.Error());
        }
    }

    return Result<bool>::Success(stale);
}

Result<void> TerrainEditorGroupWatch::CheckTerrain(TerrainWorldSubsystem& subsystem,
                                                   const Guid& terrainGuid, bool dropMissing,
                                                   Array<Guid>& rowSources,
                                                   bool& requested) noexcept {
    rowSources.Clear();
    auto group = TerrainGroupNeighbors::Find(world_, terrainGuid);
    if (!group) {
        return Result<void>::Failure(group.Error());
    }

    const TerrainInfo* info = subsystem.FindInfo(terrainGuid);
    Array<ObjectHandle> components(TerrainAllocator());
    if (auto listed = info->ComponentsInRowMajorOrder(components); !listed) {
        return listed;
    }

    for (const ObjectHandle component : components) {
        const Optional<IntVec2> key = info->ComponentKey(component);
        if (!key.HasValue() || !EditorGroupIsBorder(*info, *key)) {
            continue;
        }

        uint8 dropped = 0;
        auto stale = world_.With<TerrainComponent>(
            component, [&](TerrainComponent& value) noexcept -> Result<bool> {
                const TerrainComponentEditData* data = value.EditData();
                return data == nullptr
                           ? Result<bool>::Success(false)
                           : CheckComponent(*info, group.Value(), *key, data->neighborEdges,
                                            dropMissing, dropped, rowSources);
            });
        if (!stale) {
            return Result<void>::Failure(stale.Error());
        }

        if (!stale.Value()) {
            continue;
        }

        if (auto asked =
                EditorGroupRequest(subsystem, terrainGuid, component, info->ComponentProxy(*key));
            !asked) {
            return asked;
        }

        requested = true;
        if (dropped == 0) {
            continue;
        }

        // 병합은 지운 지형과 내려간 지형을 구별하지 못하므로 여기서 비운다.
        auto cleared =
            world_.With<TerrainComponent>(component, [&](TerrainComponent& value) noexcept {
                TerrainNeighborEdges& edges = value.EditData()->neighborEdges;
                for (usize direction = 0; direction < TerrainNeighborEdges::DirectionCount;
                     ++direction) {
                    if ((dropped & (1u << direction)) != 0) {
                        edges.directions[direction].Clear();
                    }
                }
            });
        if (!cleared) {
            return Result<void>::Failure(cleared.Error());
        }
    }

    return Result<void>::Success();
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

            Mismatch mismatch;
            mismatch.first = left.terrainGuid;
            mismatch.second = right.terrainGuid;
            if (!left.changed && !right.changed) {
                // 앞의 판단을 잇는다.
                for (const Mismatch& known : mismatches_) {
                    if (known.first == mismatch.first && known.second == mismatch.second) {
                        if (auto added = found.TryPushBack(known); !added) {
                            return added;
                        }
                    }
                }

                continue;
            }

            IntVec2 offset{};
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

bool TerrainEditorGroupWatch::Check(bool retryFailed) noexcept {
    auto* subsystem = world_.GetSubsystem<TerrainWorldSubsystem>();
    if (subsystem == nullptr) {
        Clear();
        return false;
    }

    bool retry = false;
    if (retryFailed) {
        retry = !left_.IsEmpty();
        for (const Member& member : members_) {
            retry = retry || member.failed;
        }
    }

    if (!recheckAll_ && !retry && IsSettled()) {
        return false;
    }

    Array<Member> members(TerrainAllocator());
    if (auto collected = CollectMembers(*subsystem, members); !collected) {
        Log::Warning(LogTerrainEditor, "Terrain LOD groups could not be checked: {Error}",
                     ErrorCodeName(collected.Error()));
        return false;
    }

    FollowMembers(members.View());
    NoteDeparted(*subsystem);
    bool requested = false;
    const auto check = [&](const Guid& terrainGuid, bool dropMissing,
                           Array<Guid>& rowSources) noexcept {
        auto checked = CheckTerrain(*subsystem, terrainGuid, dropMissing, rowSources, requested);
        if (!checked) {
            Log::Warning(LogTerrainEditor,
                         "Terrain {Terrain} could not be compared with the other terrains of its "
                         "LOD group; border normals may stay old until the group changes or the "
                         "level is saved: {Error}",
                         terrainGuid, ErrorCodeName(checked.Error()));
        }

        return checked.IsOk();
    };
    for (usize index = left_.Size(); index-- > 0;) {
        const TerrainInfo* info = subsystem->FindInfo(left_[index]);
        Array<Guid> rowSources(TerrainAllocator());
        if (info == nullptr || info->LodGroupKey() != 0 || check(left_[index], false, rowSources)) {
            (void)left_.TryRemoveAt(index);
        }
    }

    for (Member& member : members) {
        // 주인이 로드되면 바뀐 지형이 되어 견준다.
        if (!member.hasOwner || !IsAffected(member, members.View())) {
            continue;
        }

        member.failed = !check(member.terrainGuid, member.dropMissing, member.rowSources);
        member.dropMissing = member.dropMissing && member.failed;
    }

    if (auto reported = ReportMismatches(*subsystem, members.View()); !reported) {
        Log::Warning(LogTerrainEditor,
                     "Terrains of the same LOD group could not be checked for alignment: {Error}",
                     ErrorCodeName(reported.Error()));
    }

    members_ = Move(members);
    recheckAll_ = false;
    return requested;
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
