// 레벨 조명 자료 에셋의 표 검사와 찾기(Docs/Design/Ignis 14.6.4절).
#include <GraphicsTypes/PixelFormat.h>
#include <StaticLighting/LevelLightingData.h>

namespace rocks {

namespace {

// 깊이 표본 하나(half float)의 byte 수다.
constexpr uint64 StaticShadowDepthSampleBytes = 2;

// 볼륨 층 하나가 받는 형식 수의 최대다(SH·하늘 층의 BGRA8·RGBA8 — 9.5절).
constexpr usize VolumeLayerFormatChoices = 2;

// 볼륨 층 하나가 받는 형식들이다(UE ImportVolumetricLightmap.cpp:1075–1115와 모바일 RGBA8 변환
// ConvertBGRA8ToRGBA8ForLayer).
struct VolumeLayerFormats {
    graphics::PixelFormat formats[VolumeLayerFormatChoices];
    usize count;
};

constexpr VolumeLayerFormats VolumeIndirectionFormats = {{graphics::PixelFormat::RGBA8Uint}, 1};
constexpr VolumeLayerFormats VolumeAmbientFormats = {{graphics::PixelFormat::RG11B10Ufloat}, 1};
constexpr VolumeLayerFormats VolumeColorFormats = {
    {graphics::PixelFormat::BGRA8Unorm, graphics::PixelFormat::RGBA8Unorm}, 2};
constexpr VolumeLayerFormats VolumeShadowingFormats = {{graphics::PixelFormat::R8Unorm}, 1};

Result<void> LevelLightingCorrupt() noexcept {
    return Result<void>::Failure(ErrorCode::CorruptData);
}

bool LevelLightingKeyLodLess(const LightBakeKey& leftKey, uint32 leftLod,
                             const LightBakeKey& rightKey, uint32 rightLod) noexcept {
    if (leftKey != rightKey) {
        return LightBakeKeyLess(leftKey, rightKey);
    }

    return leftLod < rightLod;
}

// dimensions의 texel 수다. 음수 차원이면 false다(int32 세 값의 곱은 uint64에 들어간다).
bool VolumeTexelCount(const IntVec3& dimensions, uint64& texels) noexcept {
    if (dimensions.x < 0 || dimensions.y < 0 || dimensions.z < 0) {
        return false;
    }

    texels = static_cast<uint64>(dimensions.x) * static_cast<uint64>(dimensions.y) *
             static_cast<uint64>(dimensions.z);
    return true;
}

// 층이 비었거나, 받는 형식이고 byte 수가 texels × texel byte인지다.
bool VolumeLayerMatches(const VolumeLightmapLayer& layer, uint64 texels,
                        const VolumeLayerFormats& allowed) noexcept {
    if (layer.IsEmpty()) {
        return layer.data.rawBytes == 0;
    }

    bool known = false;
    for (usize index = 0; index < allowed.count; ++index) {
        known = known || layer.Format() == allowed.formats[index];
    }

    if (!known) {
        return false;
    }

    const uint64 texelBytes = graphics::GetPixelFormatInfo(layer.Format()).blockBytes;
    return texels != 0 && layer.data.rawBytes == texels * texelBytes;
}

bool VolumeBrickLayersEmpty(const VolumeLightmapData& data) noexcept {
    bool empty = data.ambientVector.IsEmpty() && data.skyBentNormal.IsEmpty() &&
                 data.directionalLightShadowing.IsEmpty();
    for (const VolumeLightmapLayer& layer : data.shCoefficients) {
        empty = empty && layer.IsEmpty();
    }

    return empty;
}

bool VolumeDataValid(const VolumeLightmapData& data) noexcept {
    uint64 indirectionTexels = 0;
    uint64 brickTexels = 0;
    if (!VolumeTexelCount(data.indirectionDimensions, indirectionTexels) ||
        !VolumeTexelCount(data.brickDataDimensions, brickTexels) || data.brickSize < 0) {
        return false;
    }

    if (!VolumeLayerMatches(data.indirection, indirectionTexels, VolumeIndirectionFormats)) {
        return false;
    }

    if (data.brickSize == 0) {
        return VolumeBrickLayersEmpty(data);
    }

    bool valid =
        VolumeLayerMatches(data.ambientVector, brickTexels, VolumeAmbientFormats) &&
        VolumeLayerMatches(data.skyBentNormal, brickTexels, VolumeColorFormats) &&
        VolumeLayerMatches(data.directionalLightShadowing, brickTexels, VolumeShadowingFormats);
    for (const VolumeLightmapLayer& layer : data.shCoefficients) {
        valid = valid && VolumeLayerMatches(layer, brickTexels, VolumeColorFormats);
    }

    return valid;
}

bool DepthMapValid(const StaticShadowDepthMap& map) noexcept {
    if (map.sizeX == 0 || map.sizeY == 0) {
        return map.sizeX == 0 && map.sizeY == 0 && map.depthSamples.IsEmpty() &&
               map.depthSamples.rawBytes == 0;
    }

    const uint64 bytes = static_cast<uint64>(map.sizeX) * static_cast<uint64>(map.sizeY) *
                         StaticShadowDepthSampleBytes;
    return !map.depthSamples.IsEmpty() && map.depthSamples.rawBytes == bytes;
}

} // namespace

Result<void> LevelLightingData::Validate() const noexcept {
    if (formatVersion != LevelLightingDataFormatVersion) {
        return LevelLightingCorrupt();
    }

    const int64 atlasCount = static_cast<int64>(atlases.Size());
    for (usize index = 0; index < instances.Size(); ++index) {
        const LightmapInstanceEntry& entry = instances[index];
        if (entry.key.IsNull() || entry.atlas < NoLightmapAtlas || entry.atlas >= atlasCount ||
            (entry.shadowChannelMask & ~StaticShadowChannelMaskBits) != 0) {
            return LevelLightingCorrupt();
        }

        if (index > 0) {
            const LightmapInstanceEntry& previous = instances[index - 1];
            if (!LevelLightingKeyLodLess(previous.key, previous.lod, entry.key, entry.lod)) {
                return LevelLightingCorrupt();
            }
        }
    }

    constexpr int32 LastShadowMapChannel = static_cast<int32>(StaticShadowChannelCount) - 1;
    for (usize index = 0; index < lights.Size(); ++index) {
        const LightBakeLightEntry& entry = lights[index];
        if (entry.key.IsNull() || entry.shadowMapChannel < NoShadowMapChannel ||
            entry.shadowMapChannel > LastShadowMapChannel || !DepthMapValid(entry.depthMap)) {
            return LevelLightingCorrupt();
        }

        if (index > 0 && !LightBakeKeyLess(lights[index - 1].key, entry.key)) {
            return LevelLightingCorrupt();
        }
    }

    for (usize index = 0; index < volumes.Size(); ++index) {
        const VolumeLightmapEntry& entry = volumes[index];
        if (!VolumeDataValid(entry.data)) {
            return LevelLightingCorrupt();
        }

        if (index > 0 && !GuidLess(volumes[index - 1].levelInstance, entry.levelInstance)) {
            return LevelLightingCorrupt();
        }
    }

    return Result<void>::Success();
}

const LightmapInstanceEntry* LevelLightingData::FindInstance(const LightBakeKey& key,
                                                             uint32 lod) const noexcept {
    usize low = 0;
    usize high = instances.Size();
    while (low < high) {
        const usize middle = low + (high - low) / 2;
        const LightmapInstanceEntry& entry = instances[middle];
        if (LevelLightingKeyLodLess(entry.key, entry.lod, key, lod)) {
            low = middle + 1;
        } else {
            high = middle;
        }
    }

    if (low < instances.Size() && instances[low].key == key && instances[low].lod == lod) {
        return &instances[low];
    }

    return nullptr;
}

const LightBakeLightEntry* LevelLightingData::FindLight(const LightBakeKey& key) const noexcept {
    usize low = 0;
    usize high = lights.Size();
    while (low < high) {
        const usize middle = low + (high - low) / 2;
        if (LightBakeKeyLess(lights[middle].key, key)) {
            low = middle + 1;
        } else {
            high = middle;
        }
    }

    if (low < lights.Size() && lights[low].key == key) {
        return &lights[low];
    }

    return nullptr;
}

const VolumeLightmapEntry* LevelLightingData::FindVolume(const Guid& levelInstance) const noexcept {
    usize low = 0;
    usize high = volumes.Size();
    while (low < high) {
        const usize middle = low + (high - low) / 2;
        if (GuidLess(volumes[middle].levelInstance, levelInstance)) {
            low = middle + 1;
        } else {
            high = middle;
        }
    }

    if (low < volumes.Size() && volumes[low].levelInstance == levelInstance) {
        return &volumes[low];
    }

    return nullptr;
}

} // namespace rocks
