#include <Core/Math/MathUtility.h>
#include <TextureStreaming/TextureGroupLimits.h>

namespace rocks::streaming {

namespace {

constexpr int32 QualityUnset = -1;
constexpr uint32 LastMemoryTier = 2;

// 긴 변이 size texel 이상이 되는 가장 작은 mip 수다. mip 수 M의 긴 변은 2^(M − 1)이다.
uint32 MipsForSize(uint32 size) noexcept {
    uint32 mips = 1;
    while ((uint64{1} << (mips - 1)) < size) {
        ++mips;
    }

    return mips;
}

bool IsQualityValid(int32 quality) noexcept {
    return quality >= QualityUnset &&
           quality < static_cast<int32>(TextureGroupLimits::QualityCount);
}

} // namespace

bool AreTextureGroupLevelsValid(const TextureGroupLevels& levels) noexcept {
    return IsQualityValid(levels.quality) && IsQualityValid(levels.maxQuality) &&
           levels.memoryTier <= LastMemoryTier;
}

TextureMipLimit SelectTextureMipLimit(const TextureGroupLimits& limits,
                                      const TextureGroupLevels& levels) noexcept {
    TextureMipLimit result;
    const auto limitTo = [&result](uint32 size) noexcept {
        if (size != 0) {
            const uint32 mips = MipsForSize(size);
            result.maxMips = result.maxMips == 0 ? mips : math::Min(result.maxMips, mips);
        }
    };

    int32 quality = levels.quality;
    if (levels.maxQuality != QualityUnset) {
        quality =
            quality == QualityUnset ? levels.maxQuality : math::Min(quality, levels.maxQuality);
    }

    if (quality != QualityUnset) {
        limitTo(limits.qualitySizes[quality]);
    }

    if (levels.memoryTier == 1) {
        limitTo(limits.smallerSize);
        result.mipBias = limits.smallerBias;
    } else if (levels.memoryTier == LastMemoryTier) {
        limitTo(limits.smallestSize);
        result.mipBias = limits.smallestBias;
    }

    return result;
}

} // namespace rocks::streaming
