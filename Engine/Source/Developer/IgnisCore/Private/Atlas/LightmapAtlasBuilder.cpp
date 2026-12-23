#include <IgnisCore/Atlas/LightmapAtlasBuilder.h>

#include <Base/InitializerList.h>
#include <IgnisCore/Atlas/GenerateLightmapMips.h>
#include <IgnisCore/Lightmap/BakedAllocationLayers.h>
#include <Platform/Memory.h>

namespace rocks::ignis {

namespace LightmapAtlasBuilder_cpp {

constexpr usize ColorBytes = 4;

void CopyColor(const Array<uint8>& from, usize source, Array<uint8>& to, usize target) noexcept {
    platform::MemoryCopy(&to[target * ColorBytes], &from[source * ColorBytes], ColorBytes);
}

bool ResizeColor(Array<uint8>& out, const LightmapMipChain& chain) noexcept {
    return static_cast<bool>(out.TryResize(chain.TexelCount() * ColorBytes));
}

} // namespace LightmapAtlasBuilder_cpp

usize LightmapAtlasBuilder::LowerHalf() const noexcept {
    return static_cast<usize>(images_.size.width) * images_.size.height;
}

ErrorCode LightmapAtlasBuilder::Prepare() noexcept {
    using namespace LightmapAtlasBuilder_cpp;
    const LightmapAtlasSize& size = images_.size;
    const LightmapMipChain single(size.width, size.height);
    const LightmapMipChain stacked(size.width, size.height * 2);
    const usize texels = LowerHalf();
    const uint32 lightmapLayers = size.layers & ~BakedShadowLayers;
    if ((lightmapLayers != 0 && !lightmapMapped_.TryResize(texels)) ||
        ((size.layers & BakedHighQualityLayer) != 0 &&
         !ResizeColor(images_.hqCoefficients, stacked)) ||
        ((size.layers & BakedLowQualityLayer) != 0 &&
         !ResizeColor(images_.lqCoefficients, stacked)) ||
        ((size.layers & BakedSkyOcclusionLayer) != 0 &&
         !ResizeColor(images_.skyOcclusion, single))) {
        return ErrorCode::OutOfMemory;
    }

    const uint32 shadows = size.layers & BakedShadowLayers;
    if (shadows == 0) {
        return ErrorCode::None;
    }

    images_.shadowBytesPerTexel =
        shadows == BakedShadowLayer(0) ? 1 : static_cast<uint32>(ColorBytes);
    return images_.staticShadow.TryResize(single.TexelCount() * images_.shadowBytesPerTexel) &&
                   shadowMapped_.TryResize(texels * images_.shadowBytesPerTexel)
               ? ErrorCode::None
               : ErrorCode::OutOfMemory;
}

void LightmapAtlasBuilder::CopyLightmap(const BakedAllocation& baked, usize source,
                                        usize target) noexcept {
    using namespace LightmapAtlasBuilder_cpp;
    lightmapMapped_[target] = 1;
    if ((baked.layers & BakedHighQualityLayer) != 0) {
        CopyColor(baked.coefficients[LightmapHqCoefficientIndex], source, images_.hqCoefficients,
                  target);
        CopyColor(baked.coefficients[LightmapHqCoefficientIndex + 1], source,
                  images_.hqCoefficients, LowerHalf() + target);
    }

    if ((baked.layers & BakedLowQualityLayer) != 0) {
        CopyColor(baked.coefficients[LightmapLqCoefficientIndex], source, images_.lqCoefficients,
                  target);
        CopyColor(baked.coefficients[LightmapLqCoefficientIndex + 1], source,
                  images_.lqCoefficients, LowerHalf() + target);
    }

    if ((baked.layers & BakedSkyOcclusionLayer) != 0) {
        CopyColor(baked.skyOcclusion, source, images_.skyOcclusion, target);
    }
}

void LightmapAtlasBuilder::CopyShadow(const BakedAllocation& baked, usize source,
                                      usize target) noexcept {
    const uint32 stride = images_.shadowBytesPerTexel;
    for (uint32 channel = 0; channel < StaticShadowChannelCount; ++channel) {
        const uint32 layer = BakedShadowLayer(channel);
        if ((baked.layers & layer) == 0 || (baked.coverage[source] & layer) == 0) {
            continue;
        }

        // 채널이 하나뿐인 텍스처는 채널 0만 쓴다.
        const usize byte = target * stride + channel;
        images_.staticShadow[byte] = baked.shadows[channel][source];
        shadowMapped_[byte] = 1;
    }
}

ErrorCode LightmapAtlasBuilder::Add(const BakedAllocation& baked,
                                    const LightmapAtlasPlacement& placement) noexcept {
    const LightmapAtlasSize& size = images_.size;
    if ((baked.layers & ~size.layers) != 0 || placement.x > size.width ||
        baked.key.width > size.width - placement.x || placement.y > size.height ||
        baked.key.height > size.height - placement.y) {
        return ErrorCode::InvalidArgument;
    }

    if (baked.layers == 0) {
        return ErrorCode::None;
    }

    for (uint32 y = 0; y < baked.key.height; ++y) {
        for (uint32 x = 0; x < baked.key.width; ++x) {
            const usize source = static_cast<usize>(y) * baked.key.width + x;
            const usize target = static_cast<usize>(placement.y + y) * size.width + placement.x + x;
            if ((baked.coverage[source] & BakedLightmapCoverage) != 0) {
                CopyLightmap(baked, source, target);
            }

            CopyShadow(baked, source, target);
        }
    }

    return ErrorCode::None;
}

ErrorCode LightmapAtlasBuilder::Finish() noexcept {
    const LightmapAtlasSize& size = images_.size;
    const LightmapMipChain single(size.width, size.height);
    const LightmapMipChain stacked(size.width, size.height * 2);
    if (!images_.skyOcclusion.IsEmpty()) {
        if (const ErrorCode error = GenerateLightmapMips(single, images_.skyOcclusion.View(),
                                                         lightmapMapped_.View(), allocator_);
            error != ErrorCode::None) {
            return error;
        }
    }

    if (!images_.staticShadow.IsEmpty()) {
        if (const ErrorCode error =
                GenerateShadowMips(single, images_.shadowBytesPerTexel, images_.staticShadow.View(),
                                   shadowMapped_.View(), allocator_);
            error != ErrorCode::None) {
            return error;
        }
    }

    shadowMapped_ = Array<uint8>(allocator_);
    if (lightmapMapped_.IsEmpty()) {
        return ErrorCode::None;
    }

    // 계수 텍스처는 두 절반의 덮음이 같다.
    const usize half = LowerHalf();
    if (!lightmapMapped_.TryResize(half * 2)) {
        return ErrorCode::OutOfMemory;
    }

    platform::MemoryCopy(&lightmapMapped_[half], lightmapMapped_.Data(), half);
    for (Array<uint8>* coefficients : {&images_.hqCoefficients, &images_.lqCoefficients}) {
        if (coefficients->IsEmpty()) {
            continue;
        }

        if (const ErrorCode error = GenerateLightmapMips(stacked, coefficients->View(),
                                                         lightmapMapped_.View(), allocator_);
            error != ErrorCode::None) {
            return error;
        }
    }

    lightmapMapped_ = Array<uint8>(allocator_);
    return ErrorCode::None;
}

} // namespace rocks::ignis
