#include "KeepExtracted.h"

#include "../ExtractState.h"
#include "BakeExtractCache.h"
#include "ExtractKeys.h"

namespace rocks::bake_extract {

namespace KeepExtracted_cpp {

namespace {

void KeepMeshes(ExtractState& state, BakeExtractCache& cache) noexcept {
    for (MeshAsset& mesh : state.meshes) {
        if (!mesh.isComplete || mesh.isPassing) {
            continue;
        }

        if (mesh.straightMesh == MeshAsset::NotBent) {
            cache.meshes.Keep(mesh.asset, Move(static_cast<MeshBuild&>(mesh)));
            continue;
        }

        BentMeshBuild bent(state.allocator);
        bent.curveHash = mesh.curveHash;
        bent.lods = Move(mesh.lods);
        bent.materialBounds = mesh.materialBounds;
        bent.dependencies = Move(mesh.dependencies);
        if (auto key = BentMeshKey(mesh.asset, mesh.shapeKey)) {
            cache.bentMeshes.Keep(key.Value(), Move(bent));
        }
    }
}

void KeepMaterial(BakeExtractCache& cache, MaterialRecord& record) noexcept {
    if (record.isComplete) {
        cache.materials.Keep(record.buildKey, Move(static_cast<MaterialBuild&>(record)));
    }
}

void KeepMaterials(ExtractState& state, BakeExtractCache& cache) noexcept {
    for (MaterialRecord& record : state.materials) {
        KeepMaterial(cache, record);
    }

    for (MaterialRecord& record : state.skyMaterials) {
        KeepMaterial(cache, record);
    }

    KeepMaterial(cache, state.cloudMaterial);
    for (UniquePtr<MaterialTranslationRecord>& translation : state.translations) {
        const ContentHash key = translation->key;
        cache.translations.Keep(key, Move(translation));
    }
}

void KeepTextures(ExtractState& state, BakeExtractCache& cache) noexcept {
    for (MaterialTextureCheck& check : state.materialTextureChecks) {
        // 번호를 매긴 것은 추출 상태로 옮겨 썼다.
        if (check.number != bake_material::NoBakeTextureSource) {
            check.source = Move(state.materialTextures[check.number]);
            check.number = bake_material::NoBakeTextureSource;
        }

        if (check.isComplete && !check.isPassing) {
            cache.materialTextures.Keep(check.texture, Move(check));
        }
    }
}

} // namespace

} // namespace KeepExtracted_cpp

void KeepExtracted(ExtractState& state) noexcept {
    using namespace KeepExtracted_cpp;
    if (state.cache == nullptr) {
        return;
    }

    KeepMeshes(state, *state.cache);
    KeepMaterials(state, *state.cache);
    KeepTextures(state, *state.cache);
    state.cache->Trim(BakeExtractCache::MaxMeshBytes);
}

} // namespace rocks::bake_extract
