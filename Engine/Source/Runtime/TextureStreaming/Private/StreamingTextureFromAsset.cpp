#include <Core/Math/MathUtility.h>
#include <Texture/Texture.h>
#include <TextureStreaming/StreamingTextureFromAsset.h>

namespace rocks::streaming {

namespace {

constexpr bool IsStreamingPowerOfTwo(uint32 value) noexcept {
    return value != 0 && (value & (value - 1)) == 0;
}

bool IsStreamingDimension(TextureDimension dimension) noexcept {
    return dimension == TextureDimension::Texture2D ||
           dimension == TextureDimension::Texture2DArray || dimension == TextureDimension::Volume;
}

float AssetScaleOf(TextureGroup group, const StreamingTextureOptions& options) noexcept {
    switch (group) {
    case TextureGroup::Terrain_Heightmap:
    case TextureGroup::Terrain_Weightmap:
        // 지형은 크기를 직접 정하므로 바꾼 배율을 쓰지 않는다(UE와 같다).
        return DefaultStreamingAssetScale;
    case TextureGroup::Lightmap:
        return math::Min(options.assetScale, options.lightmapScale);
    case TextureGroup::Shadowmap:
        return math::Min(options.assetScale, options.shadowmapScale);
    default:
        return options.assetScale;
    }
}

} // namespace

bool IsStreamingTexture(const Texture& texture) noexcept {
    const TexturePlatformData& data = texture.platformData;
    if (texture.neverStream != 0 || texture.virtualTextureStreaming != 0 ||
        texture.lodGroup == TextureGroup::UI || texture.availability != TextureAvailability::GPU ||
        texture.mipLoadOptions == TextureMipLoadOptions::OnlyFirstMip) {
        return false;
    }

    if (data.numMips <= 1 || data.residentTailMips >= data.numMips ||
        !IsStreamingDimension(data.dimension)) {
        return false;
    }

    return IsStreamingPowerOfTwo(data.sizeX) && IsStreamingPowerOfTwo(data.sizeY) &&
           (data.dimension != TextureDimension::Volume || IsStreamingPowerOfTwo(data.sizeZ));
}

Result<StreamingTextureDesc>
MakeStreamingTextureDesc(const Texture& texture, const StreamingTextureOptions& options) noexcept {
    using Made = Result<StreamingTextureDesc>;
    if (!IsStreamingTexture(texture)) {
        return Made::Failure(ErrorCode::InvalidArgument);
    }

    const TexturePlatformData& data = texture.platformData;
    if (data.numMips > MaxStreamingMips) {
        return Made::Failure(ErrorCode::Unsupported);
    }

    const bool consistent = data.mips.Size() == data.numMips && data.residentTailMips > 0 &&
                            data.streaming.numOptionalMips <= data.numMips - data.residentTailMips;
    if (!consistent) {
        return Made::Failure(ErrorCode::CorruptData);
    }

    StreamingTextureDesc desc;
    desc.revision = options.revision;
    desc.mipCount = data.numMips;
    desc.residentTailMips = data.residentTailMips;
    desc.optionalMips = data.streaming.numOptionalMips;
    desc.optionalMipsAvailable = options.optionalMipsAvailable;
    desc.streamedMips = data.streaming.numStreamedMips;
    desc.mipBias = options.mipBias;
    desc.cinematicMips =
        texture.numCinematicMipLevels > 0 ? static_cast<uint32>(texture.numCinematicMipLevels) : 0;
    desc.useCinematicMips = options.useCinematicMips;
    desc.assetScale = AssetScaleOf(texture.lodGroup, options);
    desc.forceResident =
        texture.globalForceMipLevelsToBeResident != 0 || texture.lodGroup == TextureGroup::Skybox;
    desc.terrain = texture.lodGroup == TextureGroup::Terrain_Heightmap ||
                   texture.lodGroup == TextureGroup::Terrain_Weightmap;
    desc.hierarchicalLod = texture.lodGroup == TextureGroup::HierarchicalLOD;
    desc.highPriority = data.streaming.highPriorityLoad;
    desc.lightmap =
        texture.lodGroup == TextureGroup::Lightmap || texture.lodGroup == TextureGroup::Shadowmap;

    // 쿠킹 목록은 큰 mip부터다. 작은 것부터 더해 mip 수마다의 합을 만든다.
    uint64 total = 0;
    for (uint32 count = 1; count <= data.numMips; ++count) {
        const uint64 bytes = data.mips[data.numMips - count].byteSize;
        if (bytes == 0 || !TryAdd(total, bytes, total)) {
            return Made::Failure(ErrorCode::CorruptData);
        }

        desc.mipBytes[count - 1] = total;
    }

    if (auto valid = ValidateStreamingTextureDesc(desc); !valid) {
        return Made::Failure(valid.Error());
    }

    return Made::Success(desc);
}

} // namespace rocks::streaming
