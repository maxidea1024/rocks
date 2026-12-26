#include <MeshTools/Import/SkeletalMeshLodImport.h>

#include <MeshTools/Clothing/ClothingEditing.h>
#include <MeshTools/Import/SkeletalContentImport.h>
#include <MeshTools/Import/SkinWeightTransfer.h>
#include <MeshTools/MeshSectionEditing.h>

#include <Animation/BoneHierarchy.h>
#include <Core/Move.h>
#include <Core/Text/StringBuilder.h>
#include <Mesh/SkeletalMesh/SkeletalMesh.generated.h>
#include <Mesh/SkeletalMesh/SkeletalMesh.h>
#include <MeshSource/MeshSource.h>

#include "../SkeletalBoneRemap.h"
#include "../SkeletalMeshLodChoice.h"
#include "MeshLodImportSections.h"
#include "MorphFileRecords.h"

// 스킨 메시 LOD 임포트의 데이터 단계다(Docs/Design/MeshEditor 10.14절 3).
namespace rocks {

namespace {

// 프로필 속성 이름("SkinWeights-<프로필>")의 처음 용량이다(StringBuilder가 늘린다).
constexpr usize ProfileAttributeBytes = 128;

Result<void> FailBones(SkeletalLodDiagnostic* problem,
                       const SkeletalLodDiagnostic& reason) noexcept {
    if (problem != nullptr) {
        *problem = reason;
    }

    return Result<void>::Failure(ErrorCode::InvalidArgument);
}

// 파일 본 번호 → 메시 본 번호 표를 만들며 검사한다(UE와 같은 차례).
Result<void> MatchBones(const SkeletalMesh& mesh, Span<const SkeletonImportBone> bones,
                        NamePool& names, Array<int32>& map,
                        SkeletalLodDiagnostic* problem) noexcept {
    const BoneHierarchy& target = mesh.bones;
    if (bones.IsEmpty() || target.bones.IsEmpty()) {
        return FailBones(problem, {.issue = SkeletalLodIssue::NoBones});
    }

    Array<Name> fileNames(map.GetAllocator());
    for (const SkeletonImportBone& bone : bones) {
        auto name = names.TryIntern(bone.name);
        if (!name) {
            return Result<void>::Failure(name.Error());
        }

        if (auto pushed = fileNames.TryPushBack(name.Value()); !pushed) {
            return pushed;
        }
    }

    if (fileNames[0] != target.bones[0].name) {
        return FailBones(problem, {.issue = SkeletalLodIssue::RootBone,
                                   .bone = fileNames[0],
                                   .expected = target.bones[0].name});
    }

    for (usize index = 0; index < bones.Size(); ++index) {
        const int32 found = FindBoneIndex(target, fileNames[index]);
        if (found == NoParentBone) {
            return FailBones(problem,
                             {.issue = SkeletalLodIssue::MissingBone, .bone = fileNames[index]});
        }

        // 뿌리 하나만 부모가 없다. 리더가 부모 번호의 범위를 검증했다.
        const int32 fileParent = bones[index].parentIndex;
        const int32 targetParent = target.bones[static_cast<usize>(found)].parentIndex;
        const Name fileParentName =
            fileParent == NoParentBone ? Name{} : fileNames[static_cast<usize>(fileParent)];
        const Name targetParentName = targetParent == NoParentBone
                                          ? Name{}
                                          : target.bones[static_cast<usize>(targetParent)].name;
        if (index > 0 && fileParentName != targetParentName) {
            return FailBones(problem, {.issue = SkeletalLodIssue::BoneParent,
                                       .bone = fileNames[index],
                                       .found = fileParentName,
                                       .expected = targetParentName});
        }

        if (auto pushed = map.TryPushBack(found); !pushed) {
            return pushed;
        }
    }

    for (const BoneSocket& socket : mesh.sockets) {
        // 메시의 본이 아닌 부모(스켈레톤의 가상 본)는 파일에 있을 수 없다.
        bool present = FindBoneIndex(target, socket.boneName) == NoParentBone;
        for (const Name& name : fileNames) {
            present = present || name == socket.boneName;
        }

        if (!present) {
            return FailBones(problem, {.issue = SkeletalLodIssue::SocketBone,
                                       .bone = socket.boneName,
                                       .found = socket.name});
        }
    }

    return Result<void>::Success();
}

// from의 fromKey 영향을 to의 같은 정점에 옮긴다(두 원본의 정점 수가 같다).
Result<void> CopyInfluences(const MeshSource& from, uint32 fromKey, MeshSource& to,
                            uint32 toKey) noexcept {
    const uint32 vertices = from.Count(MeshElement::Vertex);
    for (uint32 vertex = 0; vertex < vertices; ++vertex) {
        if (auto set = to.SetInfluences(toKey, vertex, from.Influences(fromKey, vertex)); !set) {
            return set;
        }
    }

    return Result<void>::Success();
}

// 메시가 아는 가중치 프로필을 옛 원본에서 새 원본으로 옮긴다.
Result<void> CarryProfiles(const SkeletalMesh& mesh, const MeshSource& previous, NamePool& names,
                           MeshSource& source, Array<Name>& dropped) noexcept {
    const bool sameVertices =
        previous.Count(MeshElement::Vertex) == source.Count(MeshElement::Vertex);
    for (const SkinWeightProfileInfo& profile : mesh.skinWeightProfiles) {
        auto text = names.Acquire(profile.name);
        if (!text) {
            return Result<void>::Failure(text.Error());
        }

        StringBuilder<ProfileAttributeBytes> attribute(source.GetAllocator());
        if (auto written = attribute.TryAppendFormat("{}-{}", MeshAttributeName::SkinWeights,
                                                     text.Value().View());
            !written) {
            return written;
        }

        const uint32 old = previous.FindAttribute(MeshElement::Vertex, attribute.View());
        if (old == MeshNoAttribute) {
            continue;
        }

        uint32 key = source.FindAttribute(MeshElement::Vertex, attribute.View());
        if (!sameVertices) {
            // 파일에 같은 이름의 프로필이 있으면 그것이 남으므로 빠진 것이 아니다.
            if (key != MeshNoAttribute) {
                continue;
            }

            if (auto added = dropped.TryPushBack(profile.name); !added) {
                return added;
            }

            continue;
        }

        if (key == MeshNoAttribute) {
            auto added = source.AddAttribute(MeshElement::Vertex, attribute.View(),
                                             MeshValueType::BoneInfluences, 1);
            if (!added) {
                return Result<void>::Failure(added.Error());
            }

            key = added.Value();
        }

        if (auto copied = CopyInfluences(previous, old, source, key); !copied) {
            return copied;
        }
    }

    return Result<void>::Success();
}

// 있던 바인딩을 모두 떼어 out에 둔다.
Result<void> DetachCloth(SkeletalMesh& mesh, const ClothEditContext& context, uint32 lod,
                         Array<SkeletalMeshClothBinding>& out) noexcept {
    if (auto copied = out.TryAppend(mesh.sourceLods[lod].clothBindings.View()); !copied) {
        return copied;
    }

    for (const SkeletalMeshClothBinding& binding : out) {
        if (auto unbound = UnbindCloth(mesh, context, lod, binding.section); !unbound) {
            return Result<void>::Failure(unbound.Error());
        }
    }

    return Result<void>::Success();
}

// 떼었던 바인딩을 이름이 같은 새 묶음에 붙인다. 붙이지 못한 천은 unbound에 더한다.
Result<void> AttachCloth(SkeletalMesh& mesh, const ClothEditContext& context, uint32 lod,
                         Span<const SkeletalMeshClothBinding> bindings,
                         Span<const uint32> previousOf, Array<uint32>& unbound) noexcept {
    for (const SkeletalMeshClothBinding& binding : bindings) {
        usize section = 0;
        while (section < previousOf.Size() && previousOf[section] != binding.section) {
            ++section;
        }

        Result<void> bound = Result<void>::Failure(ErrorCode::NotFound);
        if (section < previousOf.Size()) {
            bound = BindCloth(mesh, context, lod, static_cast<uint32>(section), binding.dataIndex,
                              binding.clothLod);
        }

        if (bound) {
            continue;
        }

        if (bound.Error() == ErrorCode::OutOfMemory) {
            return bound;
        }

        if (auto added = unbound.TryPushBack(binding.dataIndex); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

} // namespace

Result<void> PrepareSkeletalLodSource(const SkeletalMesh& mesh,
                                      Span<const SkeletonImportBone> bones,
                                      const MeshSource* previous, NamePool& names,
                                      MeshSource& source, Array<Name>& dropped,
                                      SkeletalLodDiagnostic* problem) noexcept {
    if (problem != nullptr) {
        *problem = SkeletalLodDiagnostic{};
    }

    Array<int32> map(source.GetAllocator());
    if (auto matched = MatchBones(mesh, bones, names, map, problem); !matched) {
        return matched;
    }

    auto remapped = skeletal_mesh_import::RemapInfluences(source, map.View());
    if (!remapped) {
        return Result<void>::Failure(remapped.Error());
    }

    // 파일의 모든 본을 맞췄으므로, 거짓이면 원본의 본 번호가 파일의 본 수를 넘는다.
    if (!remapped.Value()) {
        return Result<void>::Failure(ErrorCode::CorruptData);
    }

    return previous != nullptr ? CarryProfiles(mesh, *previous, names, source, dropped)
                               : Result<void>::Success();
}

namespace {

// lod의 결과를 줄여 만드는 LOD다. 묶음이 lod의 것이라, lod의 묶음이 바뀌면 묶음 번호로 적은 값도
// 옮겨야 한다.
struct FollowerLod {
    explicit FollowerLod(Allocator& allocator) noexcept : bindings(allocator) {
    }

    uint32 lod = 0;
    Array<SkeletalMeshClothBinding> bindings;
};

bool FollowsLod(const SkeletalMesh& mesh, uint32 other, uint32 lod) noexcept {
    uint32 base = ChooseSkeletalLodBuild(mesh, other).reduceFrom;
    while (base != MeshNoIndex && base != lod) {
        base = ChooseSkeletalLodBuild(mesh, base).reduceFrom;
    }

    return base == lod;
}

Result<void> FindFollowers(const SkeletalMesh& mesh, uint32 lod, Array<FollowerLod>& out) noexcept {
    for (uint32 other = lod + 1; other < mesh.sourceLods.Size(); ++other) {
        if (!FollowsLod(mesh, other, lod)) {
            continue;
        }

        FollowerLod follower(out.GetAllocator());
        follower.lod = other;
        if (auto pushed = out.TryPushBack(Move(follower)); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

// 묶음 번호로 적은 머티리얼 맵을 새 묶음 차례로 out에 만든다.
Result<void> RemapMaterials(const Array<int32>& map, Span<const uint32> previousOf,
                            Array<int32>& out) noexcept {
    for (const uint32 old : previousOf) {
        const int32 slot = old < map.Size() ? map[old] : SkeletalMeshNoMaterialRemap;
        if (auto pushed = out.TryPushBack(slot); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

// 원본 LOD lod를 input으로 만들거나(lod == LOD 수) 바꾼다. 따로 넣은 LOD(1 이상)와 LOD 0의 형상만
// 바꾸기가 함께 쓴다. 둘의 차이는 축소 설정과 파일 기록뿐이다(LOD 0은 둘 다 그대로다).
Result<void> ReplaceLodSource(SkeletalMesh& mesh, const MeshLodImportContext& context, uint32 lod,
                              MeshLodImportInput&& input, Array<uint32>& unbound) noexcept {
    Allocator& allocator = context.registry.ObjectAllocator();
    Array<int32> slots(allocator);
    if (auto matched = mesh_import::EnsureGroupSlots(context, mesh.materialSlots, input.groups,
                                                     SkeletalMeshMaxMaterialSlots, slots);
        !matched) {
        return matched;
    }

    Array<uint32> previousOf(allocator);
    if (auto paired =
            mesh_import::MatchPreviousGroups(input.previousGroups, input.groups, previousOf);
        !paired) {
        return paired;
    }

    Array<MeshSectionInfoEntry> sections(allocator);
    const uint32 valueLod = lod < mesh.sourceLods.Size() ? SkeletalMeshSectionLod(mesh, lod) : lod;
    if (auto built = mesh_import::RebuildLodSections(mesh.sectionInfo.View(), lod, valueLod,
                                                     previousOf.View(), slots.View(), sections);
        !built) {
        return built;
    }

    Array<FollowerLod> followers(allocator);
    if (auto found = FindFollowers(mesh, lod, followers); !found) {
        return found;
    }

    for (const FollowerLod& follower : followers) {
        if (auto built = mesh_import::RebuildFollowerSections(
                sections, follower.lod, SkeletalMeshSectionLod(mesh, follower.lod) == follower.lod,
                previousOf.View(), slots.View());
            !built) {
            return built;
        }
    }

    // LOD 0의 항목을 물려받던, 묶음이 바뀌지 않는 LOD는 제 값을 지킨다. 다른 LOD에서 이어받는
    // LOD는 그 LOD가 지킨다.
    for (uint32 other = 1; lod == 0 && other < mesh.sourceLods.Size(); ++other) {
        const MeshSourceData* own = SectionSourceOf(mesh, other);
        if (own == nullptr || FollowsLod(mesh, other, lod) ||
            SkeletalMeshSectionLod(mesh, other) != other) {
            continue;
        }

        if (auto kept = mesh_import::KeepInheritedSections(mesh.sectionInfo.View(), other,
                                                           own->polygonGroupCount, sections);
            !kept) {
            return kept;
        }
    }

    const bool added = lod == mesh.sourceLods.Size();
    if (added) {
        SkeletalMeshSourceLod made(allocator);
        made.build.recomputeNormals = input.recomputeNormals;
        made.build.recomputeTangents = input.recomputeTangents;
        made.screenSize.defaultValue =
            mesh.sourceLods[lod - 1].screenSize.defaultValue * mesh_import::AddedLodScreenSizeScale;
        if (auto pushed = mesh.sourceLods.TryPushBack(Move(made)); !pushed) {
            return pushed;
        }

        for (usize index = 0; index < mesh.clothing.Size(); ++index) {
            if (auto grown = mesh.clothing[index].lodMap.TryPushBack(ClothNoLod); !grown) {
                return grown;
            }
        }
    }

    const ClothEditContext clothContext{.registry = &context.registry,
                                        .access = &context.access,
                                        .mesh = context.mesh,
                                        .names = &context.names};
    Array<SkeletalMeshClothBinding> bindings(allocator);
    if (auto detached = DetachCloth(mesh, clothContext, lod, bindings); !detached) {
        return detached;
    }

    for (FollowerLod& follower : followers) {
        if (auto detached = DetachCloth(mesh, clothContext, follower.lod, follower.bindings);
            !detached) {
            return detached;
        }

        Array<int32>& map = mesh.sourceLods[follower.lod].lodMaterialMap;
        Array<int32> remapped(allocator);
        if (map.IsEmpty()) {
            continue;
        }

        if (auto mapped = RemapMaterials(map, previousOf.View(), remapped); !mapped) {
            return mapped;
        }

        map = Move(remapped);
    }

    SkeletalMeshSourceLod& target = mesh.sourceLods[lod];
    Array<int32> materialMap(allocator);
    if (auto mapped = RemapMaterials(target.lodMaterialMap, previousOf.View(), materialMap);
        !mapped) {
        return mapped;
    }

    const bool base = lod == 0;
    if (!base) {
        mesh_import::DisableSkeletalReduction(target.reduction, lod);
        target.importFile = Move(input.file);
    }

    target.hasSource = true;
    target.source = Move(input.source);
    target.hasBakedSource = false;
    target.bakedSource = MeshSourceData(allocator);
    target.importedWithBase = base;
    KeepMorphFiles(target.morphFiles, input.keptMorphs);
    target.lodMaterialMap = Move(materialMap);
    mesh.sectionInfo = Move(sections);
    if (auto attached =
            AttachCloth(mesh, clothContext, lod, bindings.View(), previousOf.View(), unbound);
        !attached) {
        return attached;
    }

    for (const FollowerLod& follower : followers) {
        if (auto attached = AttachCloth(mesh, clothContext, follower.lod, follower.bindings.View(),
                                        previousOf.View(), unbound);
            !attached) {
            return attached;
        }
    }

    return Result<void>::Success();
}

} // namespace

Result<void> ImportSkeletalMeshLod(SkeletalMesh& mesh, const MeshLodImportContext& context,
                                   uint32 lod, MeshLodImportInput&& input,
                                   Array<uint32>& unbound) noexcept {
    const usize count = mesh.sourceLods.Size();
    if (lod == 0 || lod > count) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (lod == count && count >= SkeletalMeshMaxLods) {
        return Result<void>::Failure(ErrorCode::CapacityExceeded);
    }

    return ReplaceLodSource(mesh, context, lod, Move(input), unbound);
}

Result<uint32> PrepareSkeletalGeometry(const MeshSource& previous, MeshSource& source) noexcept {
    RemoveSkinWeights(source);
    return TransferSkinWeights(previous, source);
}

Result<void> ImportSkeletalGeometry(SkeletalMesh& mesh, const MeshLodImportContext& context,
                                    MeshLodImportInput&& input, Array<uint32>& unbound) noexcept {
    if (mesh.sourceLods.IsEmpty()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (auto replaced = ReplaceLodSource(mesh, context, 0, Move(input), unbound); !replaced) {
        return replaced;
    }

    mesh.contentSources.geometry = Move(input.file);
    mesh.contentSources.last = SkeletalMeshContent::Geometry;
    return Result<void>::Success();
}

} // namespace rocks
