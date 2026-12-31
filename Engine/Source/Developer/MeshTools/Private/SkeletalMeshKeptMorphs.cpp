#include "SkeletalMeshKeptMorphs.h"

#include "Import/MorphFileRecords.h"
#include "SkeletalMeshLodChoice.h"

#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <Mesh/SkeletalMesh/SkeletalMesh.generated.h>
#include <Mesh/SkeletalMesh/SkeletalMesh.h>
#include <Mesh/SkeletalMesh/SkeletalMeshSourceLod.h>
#include <MeshTools/Import/MorphTargetImport.h>
#include <Object/ObjectRegistry.h>

namespace rocks::skeletal_mesh_import {

namespace skeletal_mesh_kept_morphs_file {

namespace {

// 옛 LOD 하나의 기록과 그 morph가 든 원본이다. 옛 메시를 빌린 동안 읽고, 놓은 뒤에 쓴다.
struct PreviousLod {
    explicit PreviousLod(Allocator& allocator) noexcept : files(allocator), source(allocator) {
    }

    uint32 lod = 0;
    // morph가 baked에 있었다.
    bool baked = false;
    bool hadBaked = false;
    bool loaded = false;
    Array<SkeletalMeshMorphFile> files;
    MeshSource source;
};

Result<void> ReadPreviousLod(AssetImportContext& context, ObjectHandle output, NamePool& names,
                             const SkeletalMesh& mesh, uint32 index, PreviousLod& out) noexcept {
    const SkeletalMeshSourceLod& lod = mesh.sourceLods[index];
    out.lod = index;
    out.hadBaked = lod.hasBakedSource;
    Array<Name> all(out.files.GetAllocator());
    for (const SkeletalMeshMorphFile& entry : lod.morphFiles) {
        if (auto added = all.TryPushBack(entry.morph); !added) {
            return added;
        }
    }

    if (auto copied = CopyMorphFiles(lod.morphFiles.View(), all.View(), out.files); !copied) {
        return copied;
    }

    const SkeletalLodBuildChoice choice = ChooseSkeletalLodBuild(mesh, index);
    if (!choice.hasInput || choice.reduceFrom != MeshNoIndex) {
        return Result<void>::Success();
    }

    auto bulk = context.OutputBulk(output);
    if (!bulk) {
        return Result<void>::Failure(bulk.Error());
    }

    out.baked = choice.baked;
    const auto read = out.source.Load(*choice.data, *bulk.Value(), names);
    if (!read && read.Error() == ErrorCode::OutOfMemory) {
        return Result<void>::Failure(read.Error());
    }

    // 깨진 옛 원본이 그것을 고치는 재임포트를 막지 않게 한다. morph는 빠지고 경고가 남는다.
    out.loaded = read.IsOk();
    return Result<void>::Success();
}

// 새 파일의 LOD count개가 대신하는 LOD를 out에, 새 파일에 없어 빠지는 LOD를 lost에 더한다. 파일로
// 넣은 morph가 있는 것만이다.
Result<void> ReadPrevious(AssetImportContext& context, ObjectHandle output, NamePool& names,
                          usize count, Allocator& allocator, Array<PreviousLod>& out,
                          Array<uint32>& lost) noexcept {
    auto borrowed = context.Registry().Resolve<SkeletalMesh>(context.Access(), output);
    if (!borrowed) {
        return Result<void>::Failure(borrowed.Error());
    }

    auto value = borrowed.Value().Get();
    if (!value) {
        return Result<void>::Failure(value.Error());
    }

    const SkeletalMesh& mesh = *value.Value();
    for (usize index = 0; index < mesh.sourceLods.Size(); ++index) {
        const SkeletalMeshSourceLod& lod = mesh.sourceLods[index];
        if (lod.morphFiles.IsEmpty()) {
            continue;
        }

        if (index >= count) {
            // 따로 넣은 LOD는 통째로 남는다(ChooseKeptLods).
            if (auto added = lod.importedWithBase ? lost.TryPushBack(static_cast<uint32>(index))
                                                  : Result<void>::Success();
                !added) {
                return added;
            }

            continue;
        }

        PreviousLod entry(allocator);
        auto read =
            ReadPreviousLod(context, output, names, mesh, static_cast<uint32>(index), entry);
        if (read) {
            read = out.TryPushBack(Move(entry));
        }

        if (!read) {
            return read;
        }
    }

    return Result<void>::Success();
}

// 옛 원본의 자리를 새로 채우는 원본이다. 쿠킹이 읽는 쪽이 달라졌으면 null이다.
const MeshSource* CounterpartOf(const PreviousLod& previous,
                                const SkeletalMeshImportLod& lod) noexcept {
    if (previous.baked) {
        return lod.bakedSource;
    }

    return previous.hadBaked == (lod.bakedSource != nullptr) ? lod.source : nullptr;
}

} // namespace

} // namespace skeletal_mesh_kept_morphs_file

using namespace skeletal_mesh_kept_morphs_file;

Result<void> KeepImportedMorphs(AssetImportContext& context, ObjectHandle output, NamePool& names,
                                Span<const SkeletalMeshImportLod> lods, Allocator& allocator,
                                Array<KeptLodMorphs>& out) noexcept {
    Array<PreviousLod> previous(allocator);
    Array<uint32> lost(allocator);
    if (auto read = ReadPrevious(context, output, names, lods.Size(), allocator, previous, lost);
        !read) {
        return context.Fail(AssetDiagnosticCode::None, read.Error());
    }

    for (const uint32 lod : lost) {
        if (auto warned = context.Warn(AssetDiagnosticCode::ImportedMorphDropped, lod); !warned) {
            return warned;
        }
    }

    for (const PreviousLod& old : previous) {
        KeptLodMorphs entry(allocator);
        entry.lod = old.lod;
        entry.baked = old.baked;
        CarriedMorphs carried(allocator);
        const MeshSource* const fresh = old.loaded ? CounterpartOf(old, lods[old.lod]) : nullptr;
        auto step = fresh != nullptr ? entry.source.CopyFrom(*fresh) : Result<void>::Success();
        if (step && fresh != nullptr) {
            step = CarryMorphTargets(old.files.View(), old.source, names, entry.source, carried);
        }

        if (step) {
            step = CopyMorphFiles(old.files.View(), carried.kept.View(), entry.files);
        }

        const bool dropped = entry.files.Size() != old.files.Size();
        if (step && !entry.files.IsEmpty()) {
            step = out.TryPushBack(Move(entry));
        }

        if (!step) {
            return context.Fail(AssetDiagnosticCode::None, step.Error(), old.lod);
        }

        if (dropped) {
            if (auto warned = context.Warn(AssetDiagnosticCode::ImportedMorphDropped, old.lod);
                !warned) {
                return warned;
            }
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::skeletal_mesh_import
