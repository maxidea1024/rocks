#include "FillLevelLightingValues.h"

#include "../Fingerprint/BakeFingerprints.h"
#include "../Lightmap/FindPublishLevel.h"
#include "LevelLightingValues.h"

#include <Ignis/BakeExtractResult.h>
#include <Ignis/BakedVolumeParts.h>
#include <IgnisCore/Backend/BakeResultFile.h>
#include <IgnisCore/Lightmap/BakedAllocationLayers.h>
#include <IgnisCore/Volume/BakedVolume.h>
#include <IgnisCore/Worker/FormatBakeVersion.h>

namespace rocks::bake_publish {

namespace FillLevelLightingValues_cpp {

namespace {

Result<void> FillHeader(const LevelLightingInput& input, LevelLightingValues& out) noexcept {
    const BakeExtractResult& extracted = *input.desc.extracted;
    const ignis::BakeResultFile& result = *input.desc.result;
    const BakeSceneSettings& settings = extracted.scene.settings;
    const bool isGpu = result.backend == ignis::BakeBackendKind::Gpu;
    out.publishId = input.publishId;
    out.bakeSceneRevision = result.sceneRevision;
    out.checksum = result.checksum;
    out.seed = settings.seed;
    out.bakedBackend = isGpu ? LightBakeBackend::Gpu : LightBakeBackend::Cpu;
    out.bakedQuality = settings.quality;
    out.bakedSettings = LightBakeWorldSettingsFrom(settings);
    out.fingerprintVersion = bake_extract::BakeFingerprintVersion;
    // 볼륨을 뺀 자료는 온전하지 않다. 지문을 비워 다시 구울 때까지 최신으로 보지 않게 한다.
    out.bakeFingerprint = input.isVolumeDropped ? 0 : extracted.bakeFingerprint;
    for (const BakeLevelFingerprint& fingerprint : extracted.levelFingerprints) {
        if (fingerprint.level == extracted.publishLevels[input.level]) {
            out.levelFingerprint = fingerprint.fingerprint;
        }
    }

    // 굽지 않는 레벨의 빈 자료에는 판이 없다.
    if (extracted.status == BakeExtractStatus::Ok) {
        auto version = ignis::FormatBakeVersion(out.backendVersion.GetAllocator(), result.backend,
                                                result.backendVersion, result.denoiser.View());
        if (!version) {
            return Result<void>::Failure(version.Error());
        }

        out.backendVersion = Move(version.Value());
    }

    if (auto reserved = out.bakedLevels.TryReserve(extracted.bakedLevels.Size()); !reserved) {
        return reserved;
    }

    for (const AssetId& level : extracted.bakedLevels) {
        (void)out.bakedLevels.TryPushBack(level.value);
    }

    return out.bakedLevelInstances.TryAppend(extracted.bakedLevelInstances.View());
}

Result<void> AppendLightKeys(const BakeScene& scene, Span<const uint32> lights,
                             Array<LightBakeKey>& out) noexcept {
    if (auto reserved = out.TryReserve(lights.Size()); !reserved) {
        return reserved;
    }

    for (const uint32 light : lights) {
        (void)out.TryPushBack(scene.lights[light].key);
    }

    return Result<void>::Success();
}

Result<void> FillBakedEntry(const LevelLightingInput& input, const BakedLightmapEntry& baked,
                            LightmapInstanceEntry& entry) noexcept {
    if (baked.atlas != ignis::BakeNoIndex) {
        entry.atlas = static_cast<int32>(input.desc.atlases[baked.atlas].indexInLevel);
        entry.lightmapCoordinateScaleBias = baked.coordinateScaleBias;
        entry.shadowmapCoordinateScaleBias = baked.coordinateScaleBias;
        entry.shadowChannelMask = static_cast<uint8>((baked.layers & ignis::BakedShadowLayers) >>
                                                     ignis::BakedShadowLayerShift);
        entry.invUniformPenumbraSize = baked.invUniformPenumbraSize;
        for (usize row = 0; row < LightmapCoefficientCount; ++row) {
            entry.scaleVectors[row] = baked.quantization.scaleVectors[row];
            entry.addVectors[row] = baked.quantization.addVectors[row];
        }
    }

    const BakeScene& scene = input.desc.extracted->scene;
    if (auto listed = AppendLightKeys(scene, baked.irrelevantLights.View(), entry.irrelevantLights);
        !listed) {
        return listed;
    }

    return AppendLightKeys(scene, baked.relevantStaticLights.View(), entry.relevantStaticLights);
}

// 라이트맵을 구운 인스턴스와, 라이트맵 없이 직접광만 가린 인스턴스의 항목이다(9.6절). 뒤의 것은
// atlas가 없고 광원 목록이 빈다. 인스턴스는 (key, lod) 순서이고 할당은 인스턴스 번호 순서다.
Result<void> FillInstances(const LevelLightingInput& input, LevelLightingValues& out) noexcept {
    const BakeExtractResult& extracted = *input.desc.extracted;
    const BakeScene& scene = extracted.scene;
    for (usize number = 0; number < scene.instances.Size(); ++number) {
        const BakeInstance& instance = scene.instances[number];
        if (extracted.instanceFingerprints[number] == 0 ||
            FindPublishLevel(extracted, extracted.instanceLevels[number]) != input.level) {
            continue;
        }

        LightmapInstanceEntry entry(out.instances.GetAllocator());
        entry.key = instance.key;
        entry.lod = instance.lod;
        entry.inputFingerprint = extracted.instanceFingerprints[number];
        entry.owner = extracted.instanceOwners[number].id;
        entry.ownerIsPlacement = extracted.instanceOwners[number].isPlacement;
        if (instance.allocation != BakeNoAllocation) {
            const BakedLightmapEntry& baked = input.desc.entries[instance.allocation];
            if (auto filled = FillBakedEntry(input, baked, entry); !filled) {
                return filled;
            }
        }

        if (auto pushed = out.instances.TryPushBack(Move(entry)); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

StaticShadowDepthMap DepthMapOf(const LevelLightingInput& input, uint32 light) noexcept {
    StaticShadowDepthMap out;
    for (usize index = 0; index < input.desc.depthMaps.Size(); ++index) {
        const ignis::BakeDepthMapUnitData& map = input.desc.depthMaps[index];
        if (map.unit.light == light) {
            out.worldToLight = map.worldToLight;
            out.sizeX = map.unit.rect.width;
            out.sizeY = map.unit.rect.height;
            out.depthSamples = input.depthSamples[index];
        }
    }

    return out;
}

Result<void> FillLights(const LevelLightingInput& input, LevelLightingValues& out) noexcept {
    const BakeExtractResult& extracted = *input.desc.extracted;
    const BakeScene& scene = extracted.scene;
    for (uint32 light = 0; light < scene.lights.Size(); ++light) {
        if (FindPublishLevel(extracted, extracted.lightLevels[light]) != input.level) {
            continue;
        }

        LightBakeLightEntry entry;
        entry.key = scene.lights[light].key;
        entry.shadowMapChannel = scene.shadowChannels[light];
        entry.hasStaticLighting = scene.lights[light].mobility == BakeLightMobility::Static;
        entry.depthMap = DepthMapOf(input, light);
        entry.inputFingerprint = extracted.lightFingerprints[light];
        if (auto pushed = out.lights.TryPushBack(entry); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

VolumeLightmapLayer LayerOf(graphics::PixelFormat format, const BulkDataRef& data) noexcept {
    VolumeLightmapLayer out;
    if (!data.IsEmpty()) {
        out.pixelFormat = static_cast<uint8>(format);
        out.data = data;
    }

    return out;
}

Result<void> FillVolumes(const LevelLightingInput& input, LevelLightingValues& out) noexcept {
    using graphics::PixelFormat;
    const BakeScene& scene = input.desc.extracted->scene;
    for (const StagedVolumePart& staged : input.volumes) {
        const BakedVolumeParts& volume = *input.desc.volume;
        VolumeLightmapEntry entry(out.volumes.GetAllocator());
        entry.levelInstance = staged.part->levelInstance;
        VolumeLightmapData& data = entry.data;
        data.bounds = volume.bounds;
        data.indirectionDimensions = volume.indexCells;
        data.indirection = LayerOf(PixelFormat::RGBA8Uint, staged.indirection);
        data.brickSize = ignis::BakeVolumeBrickSize;
        data.brickDataDimensions = staged.part->atlasBricks * ignis::BakedVolumeBrickSize;
        data.ambientVector = LayerOf(PixelFormat::RG11B10Ufloat, staged.ambientVector);
        for (uint32 layer = 0; layer < VolumeLightmapShLayerCount; ++layer) {
            data.shCoefficients[layer] =
                LayerOf(PixelFormat::RGBA8Unorm, staged.shCoefficients[layer]);
        }

        data.skyBentNormal = LayerOf(PixelFormat::RGBA8Unorm, staged.skyBentNormal);
        data.directionalLightShadowing =
            LayerOf(PixelFormat::R8Unorm, staged.directionalLightShadowing);
        if (auto added = data.subLevelBrickPositions.TryAppend(staged.part->brickCells.View());
            !added) {
            return added;
        }

        // 간접광은 광원의 영향 범위 밖까지 닿으므로 장면의 Static 광원 전부다.
        for (const BakeLight& light : scene.lights) {
            if (light.mobility == BakeLightMobility::Static) {
                if (auto added = data.includedStaticLights.TryPushBack(light.key); !added) {
                    return added;
                }
            }
        }

        if (auto added = out.volumes.TryPushBack(Move(entry)); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

} // namespace

} // namespace FillLevelLightingValues_cpp

Result<void> FillLevelLightingValues(const LevelLightingInput& input,
                                     LevelLightingValues& out) noexcept {
    using namespace FillLevelLightingValues_cpp;
    if (auto filled = FillHeader(input, out); !filled) {
        return filled;
    }

    if (auto filled = FillInstances(input, out); !filled) {
        return filled;
    }

    if (auto filled = FillLights(input, out); !filled) {
        return filled;
    }

    if (auto filled = FillVolumes(input, out); !filled) {
        return filled;
    }

    return out.atlases.TryAppend(input.textures);
}

} // namespace rocks::bake_publish
