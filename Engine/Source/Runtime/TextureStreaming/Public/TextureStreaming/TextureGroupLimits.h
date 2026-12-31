#pragma once

#include <Base/Types.h>

namespace rocks::streaming {

// 텍스처 그룹이 정한 최대 크기다(Docs/Design/TextureStreaming 5.10.2절). 쿠킹이 텍스처마다 적어
// 두며, 등급(TextureGroupLevels)이 어느 값을 쓸지 고른다. 크기는 긴 변의 texel 수이고 0이면 없다.
// 에셋에서는 MakeTextureGroupLimits(StreamingTextureFromAsset.h)로 만든다.
struct TextureGroupLimits {
    static constexpr uint32 QualityCount = 4;

    // 품질 등급 Low, Medium, High, Epic의 최대 크기다.
    uint32 qualitySizes[QualityCount] = {};
    // 메모리 등급 1과 2의 최대 크기와, 위에서 더 빼는 mip 수다.
    uint32 smallerSize = 0;
    uint32 smallestSize = 0;
    uint32 smallerBias = 0;
    uint32 smallestBias = 0;

    friend constexpr bool operator==(const TextureGroupLimits&,
                                     const TextureGroupLimits&) noexcept = default;
};

// 그룹의 최대 크기를 고르는 등급이다. 기본값은 아무것도 줄이지 않는다.
struct TextureGroupLevels {
    // 품질 등급(0–3)이다. −1이면 쓰지 않는다. 실행 중에 바꿀 수 있다.
    int32 quality = -1;
    // 품질 등급의 상한(0–3)이다. −1이면 없다. quality가 −1이어도 이 등급의 크기는 넘지 않는다.
    int32 maxQuality = -1;
    // 메모리 등급이다. 0은 보통, 1은 메모리가 적은 기기, 2는 더 적은 기기다.
    uint32 memoryTier = 0;

    friend constexpr bool operator==(const TextureGroupLevels&,
                                     const TextureGroupLevels&) noexcept = default;
};

// 등급까지 정해진 텍스처 하나의 상한이다.
struct TextureMipLimit {
    // 가질 수 있는 mip 수다. 0이면 상한이 없다.
    uint32 maxMips = 0;
    // 위에서 빼는 mip 수다. 상한보다 먼저 뺀다.
    uint32 mipBias = 0;

    // mip이 mipCount개인 텍스처가 가질 수 있는 mip 수다. minimum보다 작아지지 않는다. minimum은
    // mipCount 이하여야 한다.
    constexpr uint32 Apply(uint32 mipCount, uint32 minimum) const noexcept {
        uint32 mips = mipCount > mipBias ? mipCount - mipBias : 0;
        if (maxMips != 0 && mips > maxMips) {
            mips = maxMips;
        }

        return mips > minimum ? mips : minimum;
    }

    friend constexpr bool operator==(const TextureMipLimit&,
                                     const TextureMipLimit&) noexcept = default;
};

// levels가 위에 적은 범위 안인지다.
ROCKS_TEXTURESTREAMING_API bool
AreTextureGroupLevelsValid(const TextureGroupLevels& levels) noexcept;

// 등급에 맞는 상한을 고른다. 품질 등급과 메모리 등급이 모두 정하면 작은 쪽을 쓴다. levels는 범위
// 안이어야 한다.
//
//   const TextureMipLimit limit = SelectTextureMipLimit(limits, {.memoryTier = 2});
//   const uint32 mips = limit.Apply(mipCount, residentTailMips);
ROCKS_TEXTURESTREAMING_API TextureMipLimit
SelectTextureMipLimit(const TextureGroupLimits& limits, const TextureGroupLevels& levels) noexcept;

} // namespace rocks::streaming
