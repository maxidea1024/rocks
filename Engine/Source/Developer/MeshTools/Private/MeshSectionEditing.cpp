#include "MeshSectionEntries.h"
#include "SkeletalMeshLodChoice.h"
#include "StaticMeshLodInputs.h"

#include <Core/Text/Name.h>
#include <Mesh/SkeletalMesh/SkeletalMesh.h>
#include <Mesh/SkeletalMesh/SkeletalMeshSourceLod.h>
#include <Mesh/StaticMesh/StaticMesh.h>
#include <Mesh/StaticMesh/StaticMeshSourceLod.h>
#include <MeshSource/MeshSource.h>
#include <MeshSource/MeshSourceData.h>
#include <MeshTools/MeshSectionEditing.h>

// 메시 섹션 정보·슬롯 대응 공용 함수(Docs/Design/MeshEditor 8.5절).
namespace rocks {
namespace {

using mesh_sections::SameSectionInfo;

const MeshSectionInfoEntry* FindEntry(Span<const MeshSectionInfoEntry> table, uint32 lod,
                                      uint32 section) noexcept {
    for (const MeshSectionInfoEntry& entry : table) {
        if (entry.lod == static_cast<int32>(lod) && entry.section == static_cast<int32>(section)) {
            return &entry;
        }
    }

    return nullptr;
}

// (lod, section) 정렬 자리다(첫 뒤 항목, 없으면 끝).
usize SortedPosition(Span<const MeshSectionInfoEntry> table, uint32 lod, uint32 section) noexcept {
    const int32 entryLod = static_cast<int32>(lod);
    const int32 entrySection = static_cast<int32>(section);
    for (usize index = 0; index < table.Size(); ++index) {
        const MeshSectionInfoEntry& entry = table[index];
        if (entry.lod > entryLod || (entry.lod == entryLod && entry.section > entrySection)) {
            return index;
        }
    }

    return table.Size();
}

// (lod, section) 항목을 value로 고치거나 넣는다. 계약: 넣을 자리의 용량을 미리 잡았다.
void WriteEntry(Array<MeshSectionInfoEntry>& table, uint32 lod, uint32 section,
                const MeshSectionInfo& value) noexcept {
    for (MeshSectionInfoEntry& entry : table) {
        if (entry.lod == static_cast<int32>(lod) && entry.section == static_cast<int32>(section)) {
            entry.info = value;
            return;
        }
    }

    MeshSectionInfoEntry entry;
    entry.lod = static_cast<int32>(lod);
    entry.section = static_cast<int32>(section);
    entry.info = value;
    (void)table.TryInsert(entry, SortedPosition(table.View(), lod, section));
}

// lod의 섹션 값을 value로 쓴다. from은 지금 값을 읽는 LOD다. 다른 LOD에서 이어받던 것이면 lod의
// 섹션을 모두 이어받던 값으로 적은 뒤 바꾼다(하나만 적으면 쿠킹이 쓰지 않는다). data는 그 LOD의
// 원본 자료다(쿠킹에서 빠지는 LOD면 null).
Result<bool> SetInheritedSectionInfo(Array<MeshSectionInfoEntry>& table, const MeshSourceData* data,
                                     uint32 from, uint32 lod, uint32 section,
                                     const MeshSectionInfo& value) noexcept {
    if (from == lod) {
        return SetSectionInfo(table, lod, section, value);
    }

    if (SameSectionInfo(SectionInfoForEdit(table.View(), from, section), value)) {
        return Result<bool>::Success(false);
    }

    const uint32 groups = data != nullptr ? data->polygonGroupCount : 0;
    if (auto reserved = table.TryReserve(table.Size() + groups + 1); !reserved) {
        return Result<bool>::Failure(reserved.Error());
    }

    if (auto listed = mesh_sections::ListAllSections(table, from, lod, groups); !listed) {
        return Result<bool>::Failure(listed.Error());
    }

    WriteEntry(table, lod, section, value);
    return Result<bool>::Success(true);
}

// 명시 슬롯 번호 하나를 지운 슬롯 removed에 맞춰 고친다(크면 하나 줄임, 같으면 -1). 바뀌면 참이다.
bool ShiftExplicit(int32& index, uint32 removed) noexcept {
    if (index < 0) {
        return false;
    }

    const uint32 value = static_cast<uint32>(index);
    if (value > removed) {
        --index;
        return true;
    }

    if (value == removed) {
        index = -1;
        return true;
    }

    return false;
}

// 섹션 정보 항목의 명시 번호를 고친다.
bool ShiftEntries(Array<MeshSectionInfoEntry>& table, uint32 removed) noexcept {
    bool changed = false;
    for (MeshSectionInfoEntry& entry : table) {
        changed = ShiftExplicit(entry.info.materialIndex, removed) || changed;
    }

    return changed;
}

} // namespace

MeshSectionChoice ChooseSectionInfo(Span<const MeshSectionInfoEntry> table, uint32 lod,
                                    uint32 section) noexcept {
    MeshSectionChoice choice;
    const MeshSectionInfoEntry* entry = FindEntry(table, lod, section);
    bool fallback = false;
    if (entry == nullptr) {
        entry = FindEntry(table, 0, section);
        fallback = lod != 0;
    }

    if (entry != nullptr) {
        choice.found = true;
        choice.info = entry->info;
        if (fallback) {
            choice.info.disabled = false;
            choice.info.generateUpToLodIndex = -1;
        }
    }

    return choice;
}

const MeshSourceData* SectionSourceOf(const StaticMesh& mesh, uint32 lod) noexcept {
    const mesh_cook::LodData data = mesh_cook::FindLodData(mesh, lod);
    return data.IsCooked() ? &mesh_cook::LodDataSource(mesh, data) : nullptr;
}

const MeshSourceData* SectionSourceOf(const SkeletalMesh& mesh, uint32 lod) noexcept {
    return ChooseSkeletalLodBuild(mesh, lod).data;
}

Result<void> ReadGroupSlotNames(const MeshSource& source, Array<StringView>& out) noexcept {
    const uint32 groups = source.Count(MeshElement::PolygonGroup);
    const uint32 attribute =
        source.FindAttribute(MeshElement::PolygonGroup, MeshAttributeName::MaterialSlotName);
    if (auto reserved = out.TryReserve(out.Size() + groups); !reserved) {
        return reserved;
    }

    for (uint32 group = 0; group < groups; ++group) {
        const StringView name =
            attribute == MeshNoAttribute ? StringView{} : source.NameValue(attribute, 0, group);
        (void)out.TryPushBack(name);
    }

    return Result<void>::Success();
}

uint32 MatchMaterialSlot(StringView groupSlotName, Span<const StringView> slotNames) noexcept {
    for (uint32 slot = 0; slot < slotNames.Size(); ++slot) {
        if (NameTextEquals(slotNames[slot], groupSlotName)) {
            return slot;
        }
    }

    return MeshNoIndex;
}

Result<void> ResolveSectionSlots(Span<const StringView> groupSlotNames,
                                 Span<const StringView> slotNames,
                                 Span<const MeshSectionInfoEntry> table, uint32 lod,
                                 Span<const int32> lodMaterialMap,
                                 Array<SectionSlot>& out) noexcept {
    out.Clear();
    if (auto reserved = out.TryReserve(groupSlotNames.Size()); !reserved) {
        return reserved;
    }

    const usize slotCount = slotNames.Size();
    for (uint32 section = 0; section < groupSlotNames.Size(); ++section) {
        SectionSlot slot;
        const MeshSectionChoice choice = ChooseSectionInfo(table, lod, section);
        const int32 remap =
            section < lodMaterialMap.Size() ? lodMaterialMap[section] : SkeletalMeshNoMaterialRemap;
        if (remap >= 0 && static_cast<usize>(remap) < slotCount) {
            slot = {static_cast<uint32>(remap), SectionSlotOrigin::Map};
        } else if (choice.found && choice.info.materialIndex >= 0) {
            slot = {static_cast<uint32>(choice.info.materialIndex), SectionSlotOrigin::Entry};
        } else if (const uint32 matched = MatchMaterialSlot(groupSlotNames[section], slotNames);
                   matched != MeshNoIndex) {
            slot = {matched, SectionSlotOrigin::Name};
        } else {
            slot = {section, SectionSlotOrigin::Group};
        }

        (void)out.TryPushBack(slot);
    }

    return Result<void>::Success();
}

MeshSectionInfo SectionInfoForEdit(Span<const MeshSectionInfoEntry> table, uint32 lod,
                                   uint32 section) noexcept {
    const MeshSectionChoice choice = ChooseSectionInfo(table, lod, section);
    if (choice.found) {
        return choice.info;
    }

    MeshSectionInfo info;
    info.materialIndex = -1;
    return info;
}

Result<bool> SetSectionInfo(Array<MeshSectionInfoEntry>& table, uint32 lod, uint32 section,
                            const MeshSectionInfo& value) noexcept {
    for (MeshSectionInfoEntry& entry : table) {
        if (entry.lod == static_cast<int32>(lod) && entry.section == static_cast<int32>(section)) {
            if (SameSectionInfo(entry.info, value)) {
                return Result<bool>::Success(false);
            }

            entry.info = value;
            return Result<bool>::Success(true);
        }
    }

    if (SameSectionInfo(SectionInfoForEdit(table.View(), lod, section), value)) {
        return Result<bool>::Success(false);
    }

    MeshSectionInfoEntry entry;
    entry.lod = static_cast<int32>(lod);
    entry.section = static_cast<int32>(section);
    entry.info = value;
    if (auto inserted = table.TryInsert(entry, SortedPosition(table.View(), lod, section));
        !inserted) {
        return Result<bool>::Failure(inserted.Error());
    }

    return Result<bool>::Success(true);
}

Result<void> mesh_sections::ListAllSections(Array<MeshSectionInfoEntry>& table, uint32 from,
                                            uint32 lod, uint32 groups) noexcept {
    if (auto reserved = table.TryReserve(table.Size() + groups); !reserved) {
        return reserved;
    }

    // from이 LOD 0이 아니면 LOD 0 항목과 다를 수 있으므로 값이 같아도 적는다.
    for (uint32 group = 0; group < groups; ++group) {
        WriteEntry(table, lod, group, SectionInfoForEdit(table.View(), from, group));
    }

    return Result<void>::Success();
}

// 두 섹션 정보의 모든 필드가 같은지다(MeshSectionInfo에 필드를 더하면 여기도 더한다).
bool mesh_sections::SameSectionInfo(const MeshSectionInfo& left,
                                    const MeshSectionInfo& right) noexcept {
    return left.materialIndex == right.materialIndex &&
           left.enableCollision == right.enableCollision && left.castShadow == right.castShadow &&
           left.visibleInRayTracing == right.visibleInRayTracing &&
           left.affectDistanceFieldLighting == right.affectDistanceFieldLighting &&
           left.forceOpaque == right.forceOpaque && left.disabled == right.disabled &&
           left.generateUpToLodIndex == right.generateUpToLodIndex &&
           left.recomputeTangent == right.recomputeTangent &&
           left.recomputeTangentsVertexMaskChannel == right.recomputeTangentsVertexMaskChannel;
}

Result<void> mesh_sections::ReplaceLodSections(Array<MeshSectionInfoEntry>& table, uint32 lod,
                                               Span<const MeshSectionInfo> values) noexcept {
    if (auto reserved = table.TryReserve(table.Size() + values.Size()); !reserved) {
        return reserved;
    }

    for (usize index = table.Size(); index-- > 0;) {
        if (table[index].lod == static_cast<int32>(lod)) {
            (void)table.TryRemoveAt(index);
        }
    }

    for (uint32 section = 0; section < values.Size(); ++section) {
        WriteEntry(table, lod, section, values[section]);
    }

    return Result<void>::Success();
}

void mesh_sections::RenumberSections(Array<int32>& sections,
                                     Span<const uint32> previousOf) noexcept {
    usize kept = 0;
    for (usize index = 0; index < sections.Size(); ++index) {
        for (usize section = 0; section < previousOf.Size(); ++section) {
            if (previousOf[section] != MeshNoIndex &&
                static_cast<int32>(previousOf[section]) == sections[index]) {
                sections[kept] = static_cast<int32>(section);
                ++kept;
                break;
            }
        }
    }

    (void)sections.TryRemoveAt(kept, sections.Size() - kept);
}

bool mesh_sections::DropSectionInfoFrom(Array<MeshSectionInfoEntry>& table, usize count) noexcept {
    // 표는 LOD 차례다.
    usize kept = 0;
    while (kept < table.Size() && table[kept].lod < static_cast<int32>(count)) {
        ++kept;
    }

    if (kept == table.Size()) {
        return false;
    }

    (void)table.TryRemoveAt(kept, table.Size() - kept);
    return true;
}

void mesh_sections::RemoveSectionInfoLod(Array<MeshSectionInfoEntry>& table, uint32 lod) noexcept {
    // 표는 (LOD, 섹션) 차례다. 지운 LOD의 항목을 빼고 뒤를 당겨도 차례가 남는다.
    const int32 gone = static_cast<int32>(lod);
    usize kept = 0;
    for (usize index = 0; index < table.Size(); ++index) {
        MeshSectionInfoEntry entry = table[index];
        if (entry.lod == gone) {
            continue;
        }

        entry.lod -= entry.lod > gone ? 1 : 0;
        table[kept++] = entry;
    }

    if (kept < table.Size()) {
        (void)table.TryRemoveAt(kept, table.Size() - kept);
    }
}

uint32 StaticMeshSectionLod(const StaticMesh& mesh, uint32 lod) noexcept {
    return mesh_cook::FindSectionLod(mesh, lod);
}

uint32 SkeletalMeshSectionLod(const SkeletalMesh& mesh, uint32 lod) noexcept {
    return ChooseSkeletalLodBuild(mesh, lod).sectionLod;
}

MeshSectionInfo StaticMeshSectionInfoForEdit(const StaticMesh& mesh, uint32 lod,
                                             uint32 section) noexcept {
    return SectionInfoForEdit(mesh.sectionInfo.View(), StaticMeshSectionLod(mesh, lod), section);
}

MeshSectionInfo SkeletalMeshSectionInfoForEdit(const SkeletalMesh& mesh, uint32 lod,
                                               uint32 section) noexcept {
    return SectionInfoForEdit(mesh.sectionInfo.View(), SkeletalMeshSectionLod(mesh, lod), section);
}

Result<bool> SetStaticMeshSectionInfo(StaticMesh& mesh, uint32 lod, uint32 section,
                                      const MeshSectionInfo& value) noexcept {
    return lod < mesh.sourceLods.Size()
               ? SetInheritedSectionInfo(mesh.sectionInfo, SectionSourceOf(mesh, lod),
                                         StaticMeshSectionLod(mesh, lod), lod, section, value)
               : Result<bool>::Failure(ErrorCode::InvalidArgument);
}

Result<bool> SetSkeletalMeshSectionInfo(SkeletalMesh& mesh, uint32 lod, uint32 section,
                                        const MeshSectionInfo& value) noexcept {
    return lod < mesh.sourceLods.Size()
               ? SetInheritedSectionInfo(mesh.sectionInfo, SectionSourceOf(mesh, lod),
                                         SkeletalMeshSectionLod(mesh, lod), lod, section, value)
               : Result<bool>::Failure(ErrorCode::InvalidArgument);
}

Result<bool> ShiftSlotIndicesAfterRemove(StaticMesh& mesh, Span<const Array<SectionSlot>> resolved,
                                         uint32 removed) noexcept {
    if (resolved.Size() != mesh.sourceLods.Size()) {
        return Result<bool>::Failure(ErrorCode::InvalidArgument);
    }

    bool changed = ShiftEntries(mesh.sectionInfo, removed);
    for (uint32 lod = 0; lod < resolved.Size(); ++lod) {
        // 이어받는 LOD는 기준 LOD의 항목을 읽는다.
        if (StaticMeshSectionLod(mesh, lod) != lod) {
            continue;
        }

        const Array<SectionSlot>& slots = resolved[lod];
        for (uint32 section = 0; section < slots.Size(); ++section) {
            const SectionSlot& slot = slots[section];
            if (slot.origin != SectionSlotOrigin::Group || slot.slot <= removed) {
                continue;
            }

            MeshSectionInfo info = SectionInfoForEdit(mesh.sectionInfo.View(), lod, section);
            info.materialIndex = static_cast<int32>(slot.slot - 1);
            auto set = SetSectionInfo(mesh.sectionInfo, lod, section, info);
            if (!set) {
                return set;
            }

            changed = set.Value() || changed;
        }
    }

    return Result<bool>::Success(changed);
}

Result<bool> ShiftSlotIndicesAfterRemove(SkeletalMesh& mesh,
                                         Span<const Array<SectionSlot>> resolved,
                                         uint32 removed) noexcept {
    if (resolved.Size() != mesh.sourceLods.Size()) {
        return Result<bool>::Failure(ErrorCode::InvalidArgument);
    }

    bool changed = ShiftEntries(mesh.sectionInfo, removed);
    for (uint32 lod = 0; lod < resolved.Size(); ++lod) {
        Array<int32>& map = mesh.sourceLods[lod].lodMaterialMap;
        for (int32& remap : map) {
            changed = ShiftExplicit(remap, removed) || changed;
        }

        const Array<SectionSlot>& slots = resolved[lod];
        for (uint32 section = 0; section < slots.Size(); ++section) {
            const SectionSlot& slot = slots[section];
            if (slot.origin != SectionSlotOrigin::Group || slot.slot <= removed) {
                continue;
            }

            if (map.Size() <= section) {
                if (auto reserved = map.TryReserve(section + 1); !reserved) {
                    return Result<bool>::Failure(reserved.Error());
                }

                while (map.Size() <= section) {
                    (void)map.TryPushBack(SkeletalMeshNoMaterialRemap);
                }
            }

            map[section] = static_cast<int32>(slot.slot - 1);
            changed = true;
        }
    }

    return Result<bool>::Success(changed);
}

} // namespace rocks
