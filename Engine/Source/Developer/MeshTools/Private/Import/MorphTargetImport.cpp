#include <MeshTools/Import/MorphTargetImport.h>

#include "../SkeletalMeshLodChoice.h"
#include "MorphFileRecords.h"

#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <Mesh/SkeletalMesh/SkeletalMesh.h>
#include <Mesh/SkeletalMesh/SkeletalMeshSourceLod.h>
#include <MeshSource/MeshSource.h>
#include <MeshTools/Import/MorphShapeImport.h>

namespace rocks {

namespace morph_target_import_file {

namespace {

bool HoldsName(Span<const Name> names, Name name) noexcept {
    for (const Name& held : names) {
        if (held == name) {
            return true;
        }
    }

    return false;
}

} // namespace

} // namespace morph_target_import_file

using namespace morph_target_import_file;

// ---- 기록 ----

void KeepMorphFiles(Array<SkeletalMeshMorphFile>& files, Span<const Name> kept) noexcept {
    for (usize index = files.Size(); index > 0; --index) {
        if (!HoldsName(kept, files[index - 1].morph)) {
            (void)files.TryRemoveAt(index - 1);
        }
    }
}

Result<void> CopyMorphFiles(Span<const SkeletalMeshMorphFile> files, Span<const Name> kept,
                            Array<SkeletalMeshMorphFile>& out) noexcept {
    for (const SkeletalMeshMorphFile& entry : files) {
        if (!HoldsName(kept, entry.morph)) {
            continue;
        }

        SkeletalMeshMorphFile copy(out.GetAllocator());
        copy.morph = entry.morph;
        auto copied = copy.file.root.TryAssign(entry.file.root.View());
        if (copied) {
            copied = copy.file.path.TryAssign(entry.file.path.View());
        }

        if (copied) {
            copied = out.TryPushBack(Move(copy));
        }

        if (!copied) {
            return copied;
        }
    }

    return Result<void>::Success();
}

const SkeletalMeshMorphFile* FindMorphFile(const SkeletalMeshSourceLod& lod, Name morph) noexcept {
    for (const SkeletalMeshMorphFile& entry : lod.morphFiles) {
        if (entry.morph == morph) {
            return &entry;
        }
    }

    return nullptr;
}

// ---- 원본 ----

MorphTargetBase FindMorphTargetBase(const SkeletalMesh& mesh, uint32 lod) noexcept {
    if (lod >= mesh.sourceLods.Size() || lod >= SkeletalMeshMaxLods) {
        return {};
    }

    const SkeletalLodBuildChoice choice = ChooseSkeletalLodBuild(mesh, lod);
    // 앞 LOD를 줄이는 LOD는 자기 원본을 쓰지 않는다.
    return choice.hasInput && choice.reduceFrom == MeshNoIndex
               ? MorphTargetBase{.source = choice.data,
                                 .normals = !choice.settings.recomputeNormals}
               : MorphTargetBase{};
}

Result<void> ImportMorphTarget(SkeletalMesh& mesh, uint32 lod, Name morph, MeshSourceData&& source,
                               MeshLodImportFile&& file) noexcept {
    const MorphTargetBase base = FindMorphTargetBase(mesh, lod);
    if (base.source == nullptr || morph.IsNone()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    SkeletalMeshSourceLod& target = mesh.sourceLods[lod];
    SkeletalMeshMorphFile* entry = nullptr;
    for (SkeletalMeshMorphFile& known : target.morphFiles) {
        if (known.morph == morph) {
            entry = &known;
        }
    }

    if (entry == nullptr) {
        SkeletalMeshMorphFile made(target.morphFiles.GetAllocator());
        if (auto added = target.morphFiles.TryPushBack(Move(made)); !added) {
            return added;
        }

        entry = &target.morphFiles[target.morphFiles.Size() - 1];
    }

    entry->morph = morph;
    entry->file = Move(file);
    (base.source == &target.bakedSource ? target.bakedSource : target.source) = Move(source);
    return Result<void>::Success();
}

// ---- 옮기기 ----

Result<void> CarryMorphTargets(Span<const SkeletalMeshMorphFile> files, const MeshSource& previous,
                               NamePool& names, MeshSource& source, CarriedMorphs& out) noexcept {
    if (files.IsEmpty()) {
        return Result<void>::Success();
    }

    const bool matches = CompareMorphShape(previous, source) == MorphShapeIssue::None;
    for (const SkeletalMeshMorphFile& entry : files) {
        const auto name = names.Acquire(entry.morph);
        if (!name) {
            return Result<void>::Failure(name.Error());
        }

        const bool kept = matches && HasMorphShape(previous, name.Value().View());
        if (kept) {
            if (auto carried = CarryMorphShape(previous, name.Value().View(), source); !carried) {
                return carried;
            }
        }

        if (auto added = (kept ? out.kept : out.dropped).TryPushBack(entry.morph); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks
