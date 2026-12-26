// 표시 런타임 머티리얼 나누어 쓰기다(Docs/Design/Terrain 7.8.4절).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "TerrainDisplayMaterialCache.h"

#include <Core/Error.h>
#include <Core/Text/Name.h>
#include <Core/Text/NamePool.h>
#include <Core/Assert.h>
#include <World/Materials/RenderMaterialScene.h>

namespace rocks::terrain {

Result<void> TerrainDisplayMaterialCache::Apply(RenderMaterialScene& materials, NamePool& names,
                                                const TerrainDisplayMaterialKey& key,
                                                RuntimeMaterialId& id) noexcept {
    const TerrainDisplayMaterialInfo& info = TerrainDisplayMaterials::Info(key.material);
    ROCKS_ASSERT(key.vectorCount <= info.vectors.Size() && key.scalarCount <= info.scalars.Size() &&
                 key.textureCount <= info.textures.Size());
    if (id.IsNull()) {
        auto made = materials.CreateRuntimeMaterial(info.asset);
        if (!made) {
            return Result<void>::Failure(made.Error());
        }

        id = made.Value();
    }

    for (usize index = 0; index < key.vectorCount; ++index) {
        auto name = names.TryIntern(info.vectors[index]);
        if (!name) {
            return Result<void>::Failure(name.Error());
        }

        if (auto set = materials.SetVector(id, name.Value(), key.vectors[index]); !set) {
            return set;
        }
    }

    for (usize index = 0; index < key.scalarCount; ++index) {
        auto name = names.TryIntern(info.scalars[index]);
        if (!name) {
            return Result<void>::Failure(name.Error());
        }

        if (auto set = materials.SetScalar(id, name.Value(), key.scalars[index]); !set) {
            return set;
        }
    }

    for (usize index = 0; index < key.textureCount; ++index) {
        if (key.textures[index] == SlotHandle{}) {
            continue;
        }

        auto name = names.TryIntern(info.textures[index]);
        if (!name) {
            return Result<void>::Failure(name.Error());
        }

        if (auto set = materials.SetInsertedTexture(id, name.Value(), key.textures[index]); !set) {
            return set;
        }
    }

    return Result<void>::Success();
}

Result<RuntimeMaterialId>
TerrainDisplayMaterialCache::Use(RenderMaterialScene& materials, NamePool& names,
                                 const TerrainDisplayMaterialKey& key) noexcept {
    if (const RuntimeMaterialId* existing = ids_.Find(key)) {
        const RuntimeMaterialId id = *existing;
        Entry* entry = entries_.Find(id);
        ROCKS_ASSERT(entry != nullptr);
        ++entry->users;
        return Result<RuntimeMaterialId>::Success(id);
    }

    RuntimeMaterialId id;
    auto kept = Apply(materials, names, key, id);
    if (kept) {
        if (auto added = ids_.Insert(key, id); !added) {
            kept = Result<void>::Failure(added.Error());
        } else if (auto entered = entries_.Insert(id, Entry{key, 1}); !entered) {
            (void)ids_.Erase(key);
            kept = Result<void>::Failure(entered.Error());
        }
    }

    if (!kept) {
        if (!id.IsNull()) {
            materials.ReleaseRuntimeMaterial(id);
        }

        return Result<RuntimeMaterialId>::Failure(kept.Error());
    }

    return Result<RuntimeMaterialId>::Success(id);
}

void TerrainDisplayMaterialCache::Release(RenderMaterialScene* materials,
                                          RuntimeMaterialId id) noexcept {
    Entry* entry = entries_.Find(id);
    ROCKS_ASSERT(entry != nullptr && entry->users > 0);
    if (--entry->users > 0) {
        return;
    }

    (void)ids_.Erase(entry->key);
    (void)entries_.Erase(id);
    if (materials != nullptr) {
        materials->ReleaseRuntimeMaterial(id);
    }
}

} // namespace rocks::terrain

#endif // ROCKS_WITH_EDITOR_DATA
