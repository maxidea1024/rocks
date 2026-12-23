#include "SkeletalMeshKeptLods.h"

#include <Animation/BoneHierarchy.h>
#include <Material/Material.generated.h>
#include <Material/MaterialBase.generated.h>
#include <Mesh/SkeletalMesh/SkeletalMesh.generated.h>
#include <Mesh/SkeletalMesh/SkeletalMeshSourceLod.h>
#include <MeshSource/MeshSource.h>
#include <Object/ObjectRegistry.h>

#include "MeshImportCommon.h"

// 스킨 메시 재임포트가 남길 LOD의 본 번호 맞추기다(Docs/Design/MeshEditor 10장 MXD19).
namespace rocks::skeletal_mesh_import {
namespace {

// 남길 LOD 하나의 메모리 원본이다. 옛 메시를 빌린 동안 읽고, 놓은 뒤에 쓴다.
struct LoadedLod {
    explicit LoadedLod(Allocator& allocator) noexcept : source(allocator), bakedSource(allocator) {
    }

    uint32 lod = 0;
    bool hasSource = false;
    bool hasBakedSource = false;
    MeshSource source;
    MeshSource bakedSource;
};

// 옛 본 번호 → 새 본 번호 표를 만든다(없는 본은 NoParentBone). 번호가 하나라도 바뀌면 참이다.
Result<bool> MapBones(const BoneHierarchy& old, const BoneHierarchy& bones,
                      Array<int32>& out) noexcept {
    bool changed = false;
    for (usize index = 0; index < old.bones.Size(); ++index) {
        const int32 bone = FindBoneIndex(bones, old.bones[index].name);
        changed = changed || bone != static_cast<int32>(index);
        if (auto pushed = out.TryPushBack(bone); !pushed) {
            return Result<bool>::Failure(pushed.Error());
        }
    }

    return Result<bool>::Success(changed);
}

// mesh의 영향(기본 가중치와 가중치 프로필) 본 번호를 map으로 바꾼다. 쓰는 본이 없으면 거짓이다.
Result<bool> RemapInfluences(MeshSource& mesh, Span<const int32> map) noexcept {
    const uint32 vertices = mesh.Count(MeshElement::Vertex);
    for (uint32 attribute = 0; attribute < mesh.AttributeCount(); ++attribute) {
        if (mesh.AttributeInfo(attribute).type != MeshValueType::BoneInfluences) {
            continue;
        }

        for (uint32 vertex = 0; vertex < vertices; ++vertex) {
            // Load가 개수 상한을 검증했다.
            BoneInfluence influences[MeshMaxSourceInfluences];
            const Span<const BoneInfluence> old = mesh.Influences(attribute, vertex);
            for (usize index = 0; index < old.Size(); ++index) {
                const uint32 bone = old[index].boneIndex;
                if (bone >= map.Size() || map[bone] == NoParentBone) {
                    return Result<bool>::Success(false);
                }

                influences[index] = old[index];
                influences[index].boneIndex = static_cast<uint16>(map[bone]);
            }

            if (auto set = mesh.SetInfluences(attribute, vertex,
                                              Span<const BoneInfluence>(influences, old.Size()));
                !set) {
                return Result<bool>::Failure(set.Error());
            }
        }
    }

    return Result<bool>::Success(true);
}

// 옛 메시에서 남길 LOD를 고르고, 본 번호가 바뀌었으면 그 LOD의 원본을 읽는다. 원본을 읽다
// 실패하면 failedLod가 그 LOD의 옛 번호다.
Result<void> ReadKeptLods(AssetImportContext& context, ObjectHandle output, NamePool& names,
                          const BoneHierarchy& bones, usize importedCount, Allocator& allocator,
                          mesh_import::KeptLods& kept, Array<int32>& boneMap,
                          Array<LoadedLod>& loaded, uint64& failedLod) noexcept {
    auto borrowed = context.Registry().Resolve<SkeletalMesh>(context.Access(), output);
    if (!borrowed) {
        return Result<void>::Failure(borrowed.Error());
    }

    auto value = borrowed.Value().Get();
    if (!value) {
        return Result<void>::Failure(value.Error());
    }

    const SkeletalMesh& mesh = *value.Value();
    if (auto chosen = mesh_import::ChooseKeptLods(context, mesh.sourceLods, importedCount, kept);
        !chosen || kept.lods.IsEmpty()) {
        return chosen;
    }

    auto changed = MapBones(mesh.bones, bones, boneMap);
    if (!changed) {
        return Result<void>::Failure(changed.Error());
    }

    if (!changed.Value()) {
        return Result<void>::Success();
    }

    auto bulk = context.OutputBulk(output);
    if (!bulk) {
        return Result<void>::Failure(bulk.Error());
    }

    for (const uint32 index : kept.lods) {
        const SkeletalMeshSourceLod& lod = mesh.sourceLods[index];
        failedLod = index;
        LoadedLod entry(allocator);
        entry.lod = index;
        entry.hasSource = lod.hasSource;
        entry.hasBakedSource = lod.hasBakedSource;
        if (lod.hasSource) {
            if (auto read = entry.source.Load(lod.source, *bulk.Value(), names); !read) {
                return read;
            }
        }

        if (lod.hasBakedSource) {
            if (auto read = entry.bakedSource.Load(lod.bakedSource, *bulk.Value(), names); !read) {
                return read;
            }
        }

        if (auto pushed = loaded.TryPushBack(Move(entry)); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

} // namespace

Result<void> KeepSkeletalLods(AssetImportContext& context, ObjectHandle output, NamePool& names,
                              const BoneHierarchy& bones, usize importedCount, Allocator& allocator,
                              mesh_import::KeptLods& kept,
                              Array<RemappedLodSource>& remapped) noexcept {
    Array<int32> boneMap(allocator);
    Array<LoadedLod> loaded(allocator);
    uint64 failedLod = 0;
    if (auto read = ReadKeptLods(context, output, names, bones, importedCount, allocator, kept,
                                 boneMap, loaded, failedLod);
        !read) {
        return context.Fail(AssetDiagnosticCode::None, read.Error(), failedLod);
    }

    if (loaded.IsEmpty()) {
        return Result<void>::Success();
    }

    kept.lods.Clear();
    kept.anySource = false;
    for (LoadedLod& entry : loaded) {
        auto source = RemapInfluences(entry.source, boneMap.View());
        auto baked = RemapInfluences(entry.bakedSource, boneMap.View());
        if (!source || !baked) {
            return context.Fail(AssetDiagnosticCode::None, !source ? source.Error() : baked.Error(),
                                entry.lod);
        }

        if (!source.Value() || !baked.Value()) {
            if (auto warned = context.Warn(AssetDiagnosticCode::KeptLodDropped, entry.lod);
                !warned) {
                return warned;
            }

            continue;
        }

        RemappedLodSource result(allocator);
        result.lod = entry.lod;
        Result<void> step = Result<void>::Success();
        if (entry.hasSource) {
            step = mesh_import::StoreMesh(context, output, names, entry.source, result.source,
                                          allocator);
        }

        if (step && entry.hasBakedSource) {
            step = mesh_import::StoreMesh(context, output, names, entry.bakedSource,
                                          result.bakedSource, allocator);
        }

        if (step) {
            step = kept.lods.TryPushBack(entry.lod);
            kept.anySource = kept.anySource || entry.hasSource || entry.hasBakedSource;
        }

        if (step) {
            step = remapped.TryPushBack(Move(result));
        }

        if (!step) {
            return context.Fail(AssetDiagnosticCode::None, step.Error(), entry.lod);
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::skeletal_mesh_import
