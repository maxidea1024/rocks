#include "LevelLightingValues.h"

#include <Object/ObjectRegistry.h>
#include <StaticLighting/LevelLightingData.generated.h>
#include <StaticLighting/Lightmap/LightmapAtlas.generated.h>
#include <Texture/Texture.generated.h>
#include <Texture/Texture.h>

namespace rocks::bake_publish {

namespace LevelLightingValues_cpp {

namespace {

template <class T>
void Exchange(T& left, T& right) noexcept {
    T held = Move(left);
    left = Move(right);
    right = Move(held);
}

Result<void> ReadAtlases(const LevelLightingData& data,
                         Array<LightmapTextureHandles>& out) noexcept {
    if (auto reserved = out.TryReserve(data.atlases.Size()); !reserved) {
        return reserved;
    }

    for (usize index = 0; index < data.atlases.Size(); ++index) {
        const LightmapAtlas& atlas = data.atlases[index];
        (void)out.TryPushBack(
            LightmapTextureHandles{{atlas.hqCoefficients.Handle(), atlas.lqCoefficients.Handle(),
                                    atlas.skyOcclusion.Handle(), atlas.staticShadow.Handle()}});
    }

    return Result<void>::Success();
}

Result<void> WriteAtlases(ObjectRegistry& registry, const ObjectAccessContext& access,
                          ObjectHandle asset, LevelLightingData& data,
                          Span<const LightmapTextureHandles> atlases) noexcept {
    if (auto cleared = registry.ClearElements(access, asset, data.atlases); !cleared) {
        return cleared;
    }

    for (const LightmapTextureHandles& handles : atlases) {
        auto added = registry.AddElement(access, asset, data.atlases);
        if (!added) {
            return Result<void>::Failure(added.Error());
        }

        LightmapAtlas& atlas = data.atlases[added.Value()];
        ObjectRef<Texture2D>* const fields[LightmapTextureKindCount] = {
            &atlas.hqCoefficients, &atlas.lqCoefficients, &atlas.skyOcclusion, &atlas.staticShadow};
        for (uint32 kind = 0; kind < LightmapTextureKindCount; ++kind) {
            if (handles.textures[kind].IsNull()) {
                continue;
            }

            if (auto set = registry.SetElementReference(access, asset, data.atlases, added.Value(),
                                                        *fields[kind], handles.textures[kind]);
                !set) {
                return set;
            }
        }
    }

    return Result<void>::Success();
}

} // namespace

} // namespace LevelLightingValues_cpp

Result<void> LevelLightingValues::Swap(ObjectRegistry& registry, const ObjectAccessContext& access,
                                       ObjectHandle asset) noexcept {
    using namespace LevelLightingValues_cpp;
    auto borrowed = registry.ResolveForWrite<LevelLightingData>(access, asset);
    if (!borrowed) {
        return Result<void>::Failure(borrowed.Error());
    }

    auto pointer = borrowed.Value().Get();
    if (!pointer) {
        return Result<void>::Failure(pointer.Error());
    }

    LevelLightingData& data = *pointer.Value();
    Array<LightmapTextureHandles> held(atlases.GetAllocator());
    if (auto read = ReadAtlases(data, held); !read) {
        return read;
    }

    if (auto written = WriteAtlases(registry, access, asset, data, atlases.View()); !written) {
        isBroken = !WriteAtlases(registry, access, asset, data, held.View()).IsOk();
        return written;
    }

    // 여기부터는 실패하지 않는다.
    atlases = Move(held);
    Exchange(data.formatVersion, formatVersion);
    Exchange(data.publishId, publishId);
    Exchange(data.bakeSceneRevision, bakeSceneRevision);
    Exchange(data.checksum, checksum);
    Exchange(data.seed, seed);
    Exchange(data.backendVersion, backendVersion);
    Exchange(data.levelFingerprint, levelFingerprint);
    Exchange(data.bakeFingerprint, bakeFingerprint);
    Exchange(data.bakedBackend, bakedBackend);
    Exchange(data.bakedQuality, bakedQuality);
    Exchange(data.bakedSettings, bakedSettings);
    Exchange(data.fingerprintVersion, fingerprintVersion);
    Exchange(data.bakedLevels, bakedLevels);
    Exchange(data.bakedLevelInstances, bakedLevelInstances);
    Exchange(data.instances, instances);
    Exchange(data.lights, lights);
    Exchange(data.volumes, volumes);
    return Result<void>::Success();
}

} // namespace rocks::bake_publish
