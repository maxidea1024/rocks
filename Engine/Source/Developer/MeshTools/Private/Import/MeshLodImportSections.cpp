#include "MeshLodImportSections.h"

#include <MeshTools/Import/MeshLodImport.h>
#include <MeshTools/MeshSectionEditing.h>

#include <Base/NumericLimits.h>
#include <Core/Move.h>
#include <Core/Text/Name.h>
#include <MeshSource/MeshSourceTypes.h>

#include "../MeshSectionEntries.h"

// LOD 임포트의 슬롯·섹션 규칙이다(Docs/Design/MeshEditor 10.14절 2).
namespace rocks::mesh_import {

namespace {

// 앞에서 같은 이름이 몇 번 나왔는지다(이름이 같은 묶음을 차례로 맺는다).
usize EarlierSameNames(Span<const StringView> names, usize index) noexcept {
    usize count = 0;
    for (usize at = 0; at < index; ++at) {
        count += NameTextEquals(names[at], names[index]) ? 1 : 0;
    }

    return count;
}

// groups[index]와 이름·차례가 같은 옛 묶음이다(없으면 MeshNoIndex).
uint32 PreviousGroupOf(Span<const StringView> previous, Span<const StringView> groups,
                       usize index) noexcept {
    usize skip = EarlierSameNames(groups, index);
    for (usize at = 0; at < previous.Size(); ++at) {
        if (!NameTextEquals(previous[at], groups[index])) {
            continue;
        }

        if (skip == 0) {
            return static_cast<uint32>(at);
        }

        --skip;
    }

    return MeshNoIndex;
}

} // namespace

void DisableSkeletalReduction(SkeletalMeshReductionSettings& settings, uint32 lod) noexcept {
    settings.percentTriangles = 1.0f;
    settings.percentVertices = 1.0f;
    settings.maxTriangles = NumericLimits<uint32>::Max();
    settings.maxVertices = NumericLimits<uint32>::Max();
    settings.maxTrianglesFromPercent = NumericLimits<uint32>::Max();
    settings.maxVerticesFromPercent = NumericLimits<uint32>::Max();
    settings.maxDeviationPercent = 0.0f;
    settings.baseLod = static_cast<int32>(lod);
}

Result<void> EnsureGroupSlots(const MeshLodImportContext& context,
                              StructRefArray<MeshMaterialSlot>& target,
                              Span<const StringView> groups, usize maxSlots,
                              Array<int32>& out) noexcept {
    Allocator& allocator = context.registry.ObjectAllocator();
    Array<Name> missing(allocator);
    out.Clear();
    for (const StringView group : groups) {
        auto name = context.names.TryIntern(group);
        if (!name) {
            return Result<void>::Failure(name.Error());
        }

        int32 found = -1;
        for (usize slot = 0; found < 0 && slot < target.Size(); ++slot) {
            found = target[slot].importedSlotName == name.Value() ? static_cast<int32>(slot) : -1;
        }

        for (usize slot = 0; found < 0 && slot < missing.Size(); ++slot) {
            found = missing[slot] == name.Value() ? static_cast<int32>(target.Size() + slot) : -1;
        }

        if (found < 0) {
            found = static_cast<int32>(target.Size() + missing.Size());
            if (auto pushed = missing.TryPushBack(name.Value()); !pushed) {
                return pushed;
            }
        }

        if (auto pushed = out.TryPushBack(found); !pushed) {
            return pushed;
        }
    }

    if (target.Size() + missing.Size() > maxSlots) {
        return Result<void>::Failure(ErrorCode::CapacityExceeded);
    }

    for (const Name& name : missing) {
        auto added = context.registry.AddElement(context.access, context.mesh, target);
        if (!added) {
            return Result<void>::Failure(added.Error());
        }

        MeshMaterialSlot& slot = target[added.Value()];
        slot.slotName = name;
        slot.importedSlotName = name;
    }

    return Result<void>::Success();
}

Result<void> MatchPreviousGroups(Span<const StringView> previous, Span<const StringView> groups,
                                 Array<uint32>& out) noexcept {
    out.Clear();
    for (usize index = 0; index < groups.Size(); ++index) {
        if (auto pushed = out.TryPushBack(PreviousGroupOf(previous, groups, index)); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

Result<void> RebuildLodSections(Span<const MeshSectionInfoEntry> table, uint32 lod, uint32 valueLod,
                                Span<const uint32> previousOf, Span<const int32> slots,
                                Array<MeshSectionInfoEntry>& out) noexcept {
    out.Clear();
    for (const MeshSectionInfoEntry& entry : table) {
        if (entry.lod == static_cast<int32>(lod)) {
            continue;
        }

        if (auto kept = out.TryPushBack(entry); !kept) {
            return kept;
        }
    }

    for (usize section = 0; section < previousOf.Size(); ++section) {
        MeshSectionInfo info;
        info.materialIndex = slots[section];
        if (const uint32 old = previousOf[section]; old != MeshNoIndex) {
            info = SectionInfoForEdit(table, valueLod, old);
        }

        // 항목이 없어도 같은 값이면 넣지 않는다(LOD 0 항목을 물려받는다).
        if (auto set = SetSectionInfo(out, lod, static_cast<uint32>(section), info); !set) {
            return Result<void>::Failure(set.Error());
        }
    }

    return Result<void>::Success();
}

Result<void> RebuildFollowerSections(Array<MeshSectionInfoEntry>& table, uint32 follower,
                                     bool ownsValues, Span<const uint32> previousOf,
                                     Span<const int32> slots) noexcept {
    Array<MeshSectionInfoEntry> next(table.GetAllocator());
    const Span<const uint32> groups = ownsValues ? previousOf : Span<const uint32>();
    if (auto built = RebuildLodSections(table.View(), follower, follower, groups, slots, next);
        !built) {
        return built;
    }

    // LOD 0과 값이 같아 넣지 않은 섹션이 있으면 모두 이어받는 것으로 읽힌다.
    if (ownsValues) {
        if (auto listed = mesh_sections::ListAllSections(next, follower, follower,
                                                         static_cast<uint32>(previousOf.Size()));
            !listed) {
            return listed;
        }
    }

    table = Move(next);
    return Result<void>::Success();
}

Result<void> KeepInheritedSections(Span<const MeshSectionInfoEntry> old, uint32 lod,
                                   uint32 sections, Array<MeshSectionInfoEntry>& table) noexcept {
    for (uint32 section = 0; section < sections; ++section) {
        if (auto set = SetSectionInfo(table, lod, section, SectionInfoForEdit(old, lod, section));
            !set) {
            return Result<void>::Failure(set.Error());
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::mesh_import
