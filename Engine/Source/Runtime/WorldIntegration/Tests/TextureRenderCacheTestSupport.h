#pragma once

#include "../../AssetRuntime/Tests/LoaderTestSupport.h"
#include "../../RenderBase/Tests/RecordingDevice.h"

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Texture/RenderTargetTexture.generated.h>
#include <Texture/RenderTargetTexture.h>
#include <Texture/Texture.generated.h>
#include <Texture/Texture.h>

// 텍스처를 올리는 렌더 캐시 시험의 텍스처 내용과 장치 능력이다(TextureRenderCacheTests·
// MaterialRenderCacheTests).
namespace rocks::texture_cache_test {

// 시험 텍스처 크기·mip이다(2D RGBA8 4×4, mip 셋 — mip 0 스트리밍, mip 1·2 꼬리).
inline constexpr uint32 Side = 4;
inline constexpr uint32 MipCount = 3;
inline constexpr uint32 ResidentTailMips = 2;
// 스트리밍 시험의 큰 텍스처다. 16 × 16은 mip이 다섯이고, 작은 둘이 꼬리다.
inline constexpr uint32 LargeSide = 16;
inline constexpr uint32 LargeMips = 5;
inline constexpr uint32 Mip0Bytes = Side * Side * 4;
// 꼬리: mip 1(2×2 = 16 byte) 오프셋 0, mip 2(1×1 = 4 byte) 오프셋 16(16 byte 정렬). 배열과 3D는
// slice 수와 깊이만큼 길다(TailOffsetOf, TailBytesOf).
inline constexpr uint32 TailBytes = 20;
// 만들 수 있는 가장 큰 텍스처다.
inline constexpr uint32 MaxSide = 64;
inline constexpr uint32 MaxSlices = 4;
// 텍스처마다 바뀔 수 있는 texel byte의 시작 값의 수다.
inline constexpr uint32 MaxContentSeed = 64;

// 한 변이 side인 텍스처의 mip 수와, 그 mip 하나의 byte 수다.
inline uint32 MipCountOf(uint32 side) noexcept {
    uint32 count = 1;
    for (; side > 1; side >>= 1) {
        ++count;
    }

    return count;
}

inline uint32 MipBytesOf(uint32 side, uint32 level) noexcept {
    return (side >> level) * (side >> level) * 4;
}

// 쿠킹 데이터의 mip 하나가 틀린 모양이다.
enum class TextureMipFault : uint8 {
    None,
    // byte 수와 bulk가 똑같이 식보다 길거나 짧다.
    Long,
    Short,
    // byte 수와 bulk가 배열의 slice 하나만큼 짧다.
    Slice,
    // 폭, 높이, 깊이가 mip 사슬과 다르다.
    Width,
    Height,
    Depth
};

// 장면 텍스처 하나의 정의다.
struct TextureNode {
    uint64 id = 0;
    TextureAvailability availability = TextureAvailability::GPU;
    // 참이면 mip 0의 bulk ref를 비운다(변환의 CorruptEntry).
    bool emptyMipBulk = false;
    // 참이면 mip 0 byte 수를 1 늘린다(검사의 MipByteSize).
    bool wrongByteSize = false;
    // 쿠킹 알파 출력이다(판을 구별하는 데 쓴다 — TextureRenderInfo::swizzle.alpha).
    TextureSwizzle alpha = TextureSwizzle::One;
    TextureDimension dimension = TextureDimension::Texture2D;
    // mip 0의 한 변이다. 2의 거듭제곱이고 Side 이상, MaxSide 이하다. 꼬리는 늘 작은 mip 둘이다.
    uint32 side = Side;
    // Volume의 깊이(side 이하의 2의 거듭제곱)와 배열의 slice 수(MaxSlices 이하)다. mip 0의 texel
    // 수는 MaxSide² 이하여야 한다(payload의 길이).
    uint32 depth = 1;
    uint32 slices = 1;
    // 참이면 꼬리가 아닌 mip을 sidecar에 둔다. 큰 mip optionalMips개는 선택 sidecar에 둔다.
    bool sidecar = false;
    uint32 optionalMips = 0;
    // 거짓이면 선택 sidecar가 매니페스트에만 있고 파일은 없다. 내려받지 않은 배포와 같다.
    bool optionalInstalled = false;
    // mip faultyMip이 틀린 모양이다. 꼬리가 아닌 mip이어야 한다.
    TextureMipFault fault = TextureMipFault::None;
    uint32 faultyMip = 0;
    // mip byte의 시작 값이다(판을 구별하는 데 쓴다). 꼬리가 아닌 mip의 첫 byte는 seed + mip이다.
    uint32 seed = 0;
    // 메타에 적는 꼬리의 mip 수다. mip을 놓는 자리는 이 값과 상관없이 늘 작은 mip 둘이 꼬리다.
    uint32 tailMips = ResidentTailMips;
    // 그룹과, 품질 등급 Low와 메모리 등급 2의 최대 크기다.
    TextureGroup group = TextureGroup::World;
    int32 lowSize = -1;
    int32 smallestSize = -1;
};

inline uint32 MipDepthOf(const TextureNode& node, uint32 level) noexcept {
    return (node.depth >> level) != 0 ? node.depth >> level : 1u;
}

inline uint32 MipBytesOf(const TextureNode& node, uint32 level) noexcept {
    return MipBytesOf(node.side, level) * MipDepthOf(node, level) * node.slices;
}

// 꼬리에서 마지막 mip이 시작하는 자리와, 꼬리의 길이다. 앞 mip은 늘 16 byte의 배수다.
inline uint64 TailOffsetOf(const TextureNode& node) noexcept {
    return MipBytesOf(node, MipCountOf(node.side) - ResidentTailMips);
}

inline uint64 TailBytesOf(const TextureNode& node) noexcept {
    return TailOffsetOf(node) + MipBytesOf(node, MipCountOf(node.side) - 1);
}

// 모든 시험 텍스처가 함께 쓰는 mip byte다.
struct TexturePayload {
    explicit TexturePayload(Allocator& allocator) noexcept : mip0(allocator), tail(allocator) {
    }

    bool Fill() noexcept {
        bool filled = true;
        const uint32 bytes = MipBytesOf(MaxSide, 0) + MaxContentSeed + MipCountOf(MaxSide);
        for (uint32 index = 0; index < bytes; ++index) {
            // slice의 길이는 2의 거듭제곱이라, 소수로 나눈 나머지면 slice마다 내용이 다르다.
            filled = filled && mip0.TryPushBack(static_cast<uint8>(index % 251)).IsOk();
        }

        for (uint32 index = 0; index < TailBytes * MaxSlices; ++index) {
            filled = filled && tail.TryPushBack(static_cast<uint8>(0x80 + index)).IsOk();
        }

        return filled;
    }

    // node의 mip level의 byte다. 꼬리는 tail에 있다.
    Span<const uint8> MipBytes(const TextureNode& node, uint32 level) const noexcept {
        return mip0.View().Slice(node.seed + level, MipBytesOf(node, level));
    }

    Array<uint8> mip0;
    Array<uint8> tail;
};

// value를 node의 텍스처로 채운다. bulk는 패키지를 쓸 때 넘기는 원천이다.
inline bool FillTexture(Texture2D& value, const TextureNode& node, const TexturePayload& payload,
                        asset_test::TestBulkSource& bulk) noexcept {
    const uint32 mipCount = MipCountOf(node.side);
    const BulkDataRef tailRef =
        bulk.Add(2, payload.tail.View().Slice(0, static_cast<usize>(TailBytesOf(node))));
    value.availability = node.availability;
    TexturePlatformData& data = value.platformData;
    data.dimension = node.dimension;
    data.pixelFormat =
        static_cast<uint8>(graphics::PixelFormatNumber(graphics::PixelFormat::RGBA8Unorm));
    data.sizeX = node.side;
    data.sizeY = node.side;
    data.sizeZ = node.depth;
    data.numSlices = node.slices;
    data.numMips = mipCount;
    data.streaming.numOptionalMips = node.optionalMips;
    data.streaming.maxLodSizeLow = node.lowSize;
    data.streaming.maxLodSizeSmallest = node.smallestSize;
    value.lodGroup = node.group;
    data.residentTailMips = node.tailMips;
    data.tailBulk = tailRef;
    data.swizzleA = node.alpha;
    for (uint32 level = 0; level < mipCount; ++level) {
        TextureMipData mip;
        mip.sizeX = node.side >> level;
        mip.sizeY = node.side >> level;
        mip.sizeZ = MipDepthOf(node, level);
        mip.byteSize = MipBytesOf(node, level);
        mip.tailOffset = level + 1 == mipCount ? TailOffsetOf(node) : 0;
        Span<const uint8> bytes = payload.MipBytes(node, level);
        if (node.fault != TextureMipFault::None && level == node.faultyMip) {
            const bool isSlice = node.fault == TextureMipFault::Slice;
            const uint64 faultBytes = isSlice ? mip.byteSize / node.slices : 4u;
            const bool isLong = node.fault == TextureMipFault::Long;
            if (isLong || isSlice || node.fault == TextureMipFault::Short) {
                mip.byteSize = isLong ? mip.byteSize + faultBytes : mip.byteSize - faultBytes;
                bytes =
                    payload.mip0.View().Slice(node.seed + level, static_cast<usize>(mip.byteSize));
            }

            mip.sizeX += node.fault == TextureMipFault::Width ? 1u : 0u;
            mip.sizeY += node.fault == TextureMipFault::Height ? 1u : 0u;
            mip.sizeZ += node.fault == TextureMipFault::Depth ? 1u : 0u;
        }

        if (level + ResidentTailMips < mipCount) {
            // 꼬리의 bulk 번호가 2다.
            const PackageBulkPlacement placement = !node.sidecar ? PackageBulkPlacement::Package
                                                   : level < node.optionalMips
                                                       ? PackageBulkPlacement::Optional
                                                       : PackageBulkPlacement::Sidecar;
            mip.bulk = bulk.Add(level == 0 ? 1 : level + 2, bytes, placement);
        }

        if (level == 0) {
            mip.bulk = node.emptyMipBulk ? BulkDataRef{} : mip.bulk;
            mip.byteSize += node.wrongByteSize ? 1u : 0u;
        }

        if (!data.mips.TryPushBack(mip)) {
            return false;
        }
    }

    return true;
}

// 장면 2D render target 하나의 정의다.
struct RenderTargetNode {
    uint64 id = 0;
    uint32 sizeX = 8;
    uint32 sizeY = 4;
    RenderTargetTextureFormat format = RenderTargetTextureFormat::RGBA16Float;
    LinearColor clearColor = LinearColor(0.0f, 0.0f, 0.0f, 1.0f);
    bool supportsStorage = false;
    bool autoGenerateMips = false;
    TextureSamplerFilter filter = TextureSamplerFilter::Bilinear;
};

// value를 node의 render target으로 채운다(쿠킹한 모양 — platformData에는 샘플러만 있다).
inline void FillRenderTarget(RenderTargetTexture2D& value, const RenderTargetNode& node) noexcept {
    value.sizeX = node.sizeX;
    value.sizeY = node.sizeY;
    value.targetFormat = node.format;
    value.clearColor = node.clearColor;
    value.supportsStorage = node.supportsStorage;
    value.autoGenerateMips = node.autoGenerateMips;
    value.platformData.sampler.filter = node.filter;
}

// render target을 만들고 지우는 데 필요한 형식 능력이다(업로드에 쓰는 것을 뺀 나머지).
inline constexpr graphics::PixelFormatCaps RenderTargetFormatCaps =
    graphics::PixelFormatCaps::RenderTarget | graphics::PixelFormatCaps::Blendable |
    graphics::PixelFormatCaps::StorageWrite | graphics::PixelFormatCaps::StorageAtomic;

// 장치 능력: 넉넉한 한도와 모든 형식 능력(업로드 검사가 통과하게).
inline void EnableTextureUploads(render::testing::RecordingDevice& device) noexcept {
    constexpr uint32 LimitSide = 16384;
    constexpr uint32 LimitLayers = 2048;
    graphics::DeviceCaps& caps = device.MutableCaps();
    caps.limits.textureSize2D = LimitSide;
    caps.limits.textureSize3D = LimitSide;
    caps.limits.textureSizeCube = LimitSide;
    caps.limits.textureArrayLayers = LimitLayers;
    caps.features.textureCubeArray = true;
    caps.features.computeShaders = true;
    device.SetPixelFormatCaps(
        graphics::PixelFormatCaps::Sampled | graphics::PixelFormatCaps::Texture3D |
        graphics::PixelFormatCaps::TextureCube | graphics::PixelFormatCaps::Filterable |
        graphics::PixelFormatCaps::Mipmaps | RenderTargetFormatCaps);
}

} // namespace rocks::texture_cache_test
