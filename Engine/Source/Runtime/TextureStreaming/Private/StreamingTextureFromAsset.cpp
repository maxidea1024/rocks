#include <Core/Math/MathUtility.h>
#include <GraphicsTypes/PixelFormat.h>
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

// 메타의 0 이하는 "값이 없음"이다.
constexpr uint32 ValueOrZero(int32 value) noexcept {
    return value > 0 ? static_cast<uint32>(value) : 0;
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

TextureGroupLimits MakeTextureGroupLimits(const TextureStreamingMeta& meta) noexcept {
    const uint32 cooked = ValueOrZero(meta.lodBias);
    const auto biasOf = [cooked](int32 value) noexcept {
        const uint32 bias = ValueOrZero(value);
        return bias > cooked ? bias - cooked : 0;
    };

    TextureGroupLimits limits;
    limits.qualitySizes[0] = ValueOrZero(meta.maxLodSizeLow);
    limits.qualitySizes[1] = ValueOrZero(meta.maxLodSizeMedium);
    limits.qualitySizes[2] = ValueOrZero(meta.maxLodSizeHigh);
    limits.qualitySizes[3] = ValueOrZero(meta.maxLodSizeEpic);
    limits.smallerSize = ValueOrZero(meta.maxLodSizeSmaller);
    limits.smallestSize =
        meta.maxLodSizeSmallest > 0 ? ValueOrZero(meta.maxLodSizeSmallest) : limits.smallerSize;
    limits.smallerBias = biasOf(meta.lodBiasSmaller);
    limits.smallestBias =
        meta.lodBiasSmallest > 0 ? biasOf(meta.lodBiasSmallest) : limits.smallerBias;
    return limits;
}

uint32 TopMipsToSkip(const Texture& texture, const TextureGroupLevels& levels) noexcept {
    // UI는 mip을 줄이면 바로 흐려진다.
    const TexturePlatformData& data = texture.platformData;
    const auto format = graphics::PixelFormatFromNumber(data.pixelFormat);
    if (texture.lodGroup == TextureGroup::UI || data.numMips <= 1 ||
        data.mips.Size() != data.numMips || !format) {
        return 0;
    }

    TextureGroupLevels fixed = levels;
    fixed.quality = -1;
    const TextureMipLimit limit =
        SelectTextureMipLimit(MakeTextureGroupLimits(data.streaming), fixed);
    uint32 skipped = data.numMips - limit.Apply(data.numMips, 1);
    // BC 텍스처의 가장 큰 mip은 폭과 높이가 블록의 배수여야 한다. 맞는 mip까지 되돌아간다.
    const graphics::PixelFormatInfo& info = graphics::GetPixelFormatInfo(format.Value());
    while (skipped != 0 && info.topLevelBlockAligned &&
           (data.mips[skipped].sizeX % info.blockWidth != 0 ||
            data.mips[skipped].sizeY % info.blockHeight != 0)) {
        --skipped;
    }

    return skipped;
}

} // namespace rocks::streaming
