#include "SkeletalMeshLodRegroup.h"

#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Mesh/SkeletalMesh/SkeletalMesh.h>
#include <Mesh/SkeletalMesh/SkeletalMeshSourceLod.h>
#include <MeshTools/MeshSectionEditing.h>

#include "Clothing/ClothSectionMove.h"
#include "Import/MeshLodImportSections.h"
#include "MeshSectionEntries.h"
#include "SkeletalMeshLodBuild.h"
#include "SkeletalMeshLodChoice.h"

// LOD 설정을 고칠 때 섹션 값 지키기다(Docs/Design/MeshEditor 19.2절).
namespace rocks {

namespace {

namespace skeletal_mesh_lod_regroup {

bool HasEntries(const SkeletalMesh& mesh, uint32 lod) noexcept {
    for (const MeshSectionInfoEntry& entry : mesh.sectionInfo) {
        if (entry.lod == static_cast<int32>(lod)) {
            return true;
        }
    }

    return false;
}

// lod를 만드는 동안 어느 단계에서든 섹션 section을 빼는지다.
bool IsSectionGone(const SkeletalMesh& mesh, uint32 lod, uint32 section) noexcept {
    for (;;) {
        const SkeletalLodBuildChoice choice = ChooseSkeletalLodBuild(mesh, lod);
        if (!choice.reduces) {
            return false;
        }

        if (mesh_cook::DropsSection(mesh, lod, choice, section)) {
            return true;
        }

        if (choice.reduceFrom == MeshNoIndex) {
            return false;
        }

        lod = choice.reduceFrom;
    }
}

// 새 섹션 [0, groups)마다의 옛 섹션 번호다(없으면 MeshNoIndex).
Result<void> PairSections(Span<const StringView> before, uint32 beforeCount,
                          Span<const StringView> after, uint32 groups,
                          Array<uint32>& previousOf) noexcept {
    if (before.Size() == beforeCount && after.Size() == groups) {
        return mesh_import::MatchPreviousGroups(before, after, previousOf);
    }

    if (auto reserved = previousOf.TryReserve(groups); !reserved) {
        return reserved;
    }

    for (uint32 section = 0; section < groups; ++section) {
        (void)previousOf.TryPushBack(section < beforeCount ? section : MeshNoIndex);
    }

    return Result<void>::Success();
}

// LOD from의 머티리얼 맵을 새 섹션 차례로 바꿔 LOD lod에 쓴다. 짝이 없는 섹션은 lod가 줄이는 기준
// LOD의 값이다.
Result<void> RemapMaterials(SkeletalMesh& mesh, uint32 from, uint32 lod, uint32 reduceFrom,
                            Span<const uint32> previousOf) noexcept {
    const Array<int32>& map = mesh.sourceLods[from].lodMaterialMap;
    Array<int32> made(map.GetAllocator());
    bool any = false;
    for (usize section = 0; section < previousOf.Size(); ++section) {
        const uint32 old = previousOf[section];
        const bool paired = old != MeshNoIndex;
        const usize index = paired ? old : section;
        int32 slot = SkeletalMeshNoMaterialRemap;
        if (paired || reduceFrom != MeshNoIndex) {
            const Array<int32>& used = paired ? map : mesh.sourceLods[reduceFrom].lodMaterialMap;
            slot = index < used.Size() ? used[index] : SkeletalMeshNoMaterialRemap;
        }

        any = any || slot != SkeletalMeshNoMaterialRemap;
        if (auto pushed = made.TryPushBack(slot); !pushed) {
            return pushed;
        }
    }

    if (!any) {
        made.Clear();
    }

    mesh.sourceLods[lod].lodMaterialMap = Move(made);
    return Result<void>::Success();
}

} // namespace skeletal_mesh_lod_regroup

} // namespace

uint32 SkeletalMeshLodRegroup::DataOf(uint32 dataLod, bool baked,
                                      Span<const StringView>& names) const noexcept {
    const StoredSources& stored = stored_[dataLod];
    names = baked ? stored.names.bakedSource : stored.names.source;
    return baked ? stored.bakedId : stored.sourceId;
}

Result<void> SkeletalMeshLodRegroup::Read(const SkeletalMesh& mesh,
                                          Span<const SkeletalLodGroupNames> groups) noexcept {
    using namespace skeletal_mesh_lod_regroup;
    const auto count = static_cast<uint32>(mesh.sourceLods.Size());
    for (uint32 lod = 0; lod < count; ++lod) {
        StoredSources stored;
        stored.sourceId = lod * 2;
        stored.bakedId = lod * 2 + 1;
        if (lod < groups.Size()) {
            stored.names = groups[lod];
        }

        if (auto pushed = stored_.TryPushBack(stored); !pushed) {
            return pushed;
        }
    }

    for (uint32 lod = 0; lod < count; ++lod) {
        LodState state(lods_.GetAllocator());
        const SkeletalLodBuildChoice choice = ChooseSkeletalLodBuild(mesh, lod);
        if (choice.hasInput) {
            const uint32 sections = choice.data->polygonGroupCount;
            state.cooked = true;
            state.readsItself = choice.sectionLod == lod;
            state.ownsEntries = state.readsItself && HasEntries(mesh, lod);
            state.dataId = DataOf(choice.dataLod, choice.baked, state.names);
            if (!state.values.TryReserve(sections) || !state.dropped.TryReserve(sections)) {
                return Result<void>::Failure(ErrorCode::OutOfMemory);
            }

            for (uint32 section = 0; section < sections; ++section) {
                (void)state.values.TryPushBack(
                    SectionInfoForEdit(mesh.sectionInfo.View(), choice.sectionLod, section));
                (void)state.dropped.TryPushBack(IsSectionGone(mesh, lod, section) ? uint8{1}
                                                                                  : uint8{0});
            }
        }

        if (auto pushed = lods_.TryPushBack(Move(state)); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

void SkeletalMeshLodRegroup::MoveSource(uint32 from, uint32 to) noexcept {
    stored_[to].sourceId = stored_[from].sourceId;
    stored_[to].names.source = stored_[from].names.source;
}

void SkeletalMeshLodRegroup::RemoveLods(uint32 lod, usize count) noexcept {
    (void)lods_.TryRemoveAt(lod, count);
    (void)stored_.TryRemoveAt(lod, count);
}

Result<void> SkeletalMeshLodRegroup::CopySectionValues(SkeletalMesh& mesh,
                                                       uint32 lod) const noexcept {
    using namespace skeletal_mesh_lod_regroup;
    const uint32 from = lod - 1;
    Array<int32>& priorities = mesh.sourceLods[lod].sectionsToPrioritize;
    priorities.Clear();
    if (auto copied = priorities.TryAppend(mesh.sourceLods[from].sectionsToPrioritize.View());
        !copied) {
        return copied;
    }

    const SkeletalLodBuildChoice before = ChooseSkeletalLodBuild(mesh, from);
    const SkeletalLodBuildChoice after = ChooseSkeletalLodBuild(mesh, lod);
    Span<const StringView> beforeNames;
    Span<const StringView> afterNames;
    if (!before.hasInput || !after.hasInput ||
        DataOf(before.dataLod, before.baked, beforeNames) ==
            DataOf(after.dataLod, after.baked, afterNames)) {
        Array<int32>& map = mesh.sourceLods[lod].lodMaterialMap;
        map.Clear();
        return map.TryAppend(mesh.sourceLods[from].lodMaterialMap.View());
    }

    Array<uint32> previousOf(lods_.GetAllocator());
    if (auto paired = PairSections(beforeNames, before.data->polygonGroupCount, afterNames,
                                   after.data->polygonGroupCount, previousOf);
        !paired) {
        return paired;
    }

    mesh_sections::RenumberSections(priorities, previousOf.View());
    return RemapMaterials(mesh, from, lod, after.reduceFrom, previousOf.View());
}

Result<void> SkeletalMeshLodRegroup::WriteLod(SkeletalMesh& mesh, uint32 lod, bool keepAll,
                                              Array<LostClothBinding>& lost) const noexcept {
    using namespace skeletal_mesh_lod_regroup;
    Allocator& allocator = lods_.GetAllocator();
    const LodState& old = lods_[lod];
    const SkeletalLodBuildChoice choice = ChooseSkeletalLodBuild(mesh, lod);
    if (!old.cooked || !choice.hasInput) {
        return Result<void>::Success();
    }

    Span<const StringView> names;
    const bool moved = DataOf(choice.dataLod, choice.baked, names) != old.dataId;
    // 자기 항목 없이 LOD 0의 항목을 물려받던 LOD도, 원본이 그대로면 LOD 0이 바뀌어도 값을 지킨다.
    const bool readsItself = choice.sectionLod == lod;
    // 다른 LOD를 줄이다가 제 원본으로 돌아온 LOD다. 이어받을 LOD가 없으므로 이어받던 값을 적는다.
    const bool returns = moved && readsItself && !old.readsItself;
    const bool keeps =
        keepAll || returns || old.ownsEntries || (!moved && old.readsItself && readsItself);
    if (!moved && !keeps) {
        return Result<void>::Success();
    }

    const uint32 groups = choice.data->polygonGroupCount;
    Array<uint32> previousOf(allocator);
    if (auto paired = PairSections(moved ? old.names : Span<const StringView>{},
                                   static_cast<uint32>(old.values.Size()),
                                   moved ? names : Span<const StringView>{}, groups, previousOf);
        !paired) {
        return paired;
    }

    if (moved) {
        // 옛 섹션 번호로 적은 항목이다.
        if (auto erased = mesh_sections::ReplaceLodSections(mesh.sectionInfo, lod, {}); !erased) {
            return erased;
        }
    }

    if (keeps) {
        const uint32 from = SkeletalMeshSectionLod(mesh, lod);
        Array<MeshSectionInfo> wanted(allocator);
        if (auto reserved = wanted.TryReserve(groups); !reserved) {
            return reserved;
        }

        bool differs = false;
        for (uint32 section = 0; section < groups; ++section) {
            const MeshSectionInfo now = SectionInfoForEdit(mesh.sectionInfo.View(), from, section);
            const uint32 before = previousOf[section];
            MeshSectionInfo value = before != MeshNoIndex ? old.values[before] : now;
            if ((keepAll || returns) && before != MeshNoIndex && old.dropped[before] != 0) {
                const bool gone = choice.reduceFrom != MeshNoIndex
                                      ? IsSectionGone(mesh, lod, section)
                                      : choice.reduces && mesh_cook::IsSectionDropped(value, lod);
                value.disabled = value.disabled || !gone;
            }

            differs = differs || !mesh_sections::SameSectionInfo(value, now);
            (void)wanted.TryPushBack(value);
        }

        if (differs) {
            if (auto written =
                    mesh_sections::ReplaceLodSections(mesh.sectionInfo, lod, wanted.View());
                !written) {
                return written;
            }
        }
    }

    if (!moved) {
        return Result<void>::Success();
    }

    if (auto mapped = RemapMaterials(mesh, lod, lod, choice.reduceFrom, previousOf.View());
        !mapped) {
        return mapped;
    }

    mesh_sections::RenumberSections(mesh.sourceLods[lod].sectionsToPrioritize, previousOf.View());
    Array<SkeletalMeshClothBinding> bindings(allocator);
    if (auto detached = cloth_section_move::DetachCloth(mesh, lod, bindings); !detached) {
        return detached;
    }

    return cloth_section_move::AttachCloth(mesh, lod, bindings.View(), previousOf.View(), lost);
}

Result<void> SkeletalMeshLodRegroup::Write(SkeletalMesh& mesh, bool keepAll,
                                           Array<LostClothBinding>& lost) const noexcept {
    // 뒤 LOD는 앞 LOD의 값을 이어받으므로 앞에서부터 고친다.
    const usize count = math::Min(lods_.Size(), mesh.sourceLods.Size());
    for (uint32 lod = 0; lod < count; ++lod) {
        if (auto written = WriteLod(mesh, lod, keepAll, lost); !written) {
            return written;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks
