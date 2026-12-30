#pragma once

#include <Base/Types.h>

namespace rocks::ignis {

// 배율의 상한이다. 이보다 크게 해도 좋아지는 정도가 작다(UE TextureMapping.cpp의 13).
inline constexpr uint32 BakeMaxShadowUpsample = 13;

// texel 하나를 배율²로 나눈 칸마다의 bit다.
struct BakeCellBits {
    bool Test(uint32 cell) const noexcept {
        return (words[cell / WordBits] >> (cell % WordBits) & 1u) != 0;
    }

    void Set(uint32 cell) noexcept {
        words[cell / WordBits] |= uint64{1} << (cell % WordBits);
    }

    static constexpr uint32 WordBits = 64;

    uint64 words[(BakeMaxShadowUpsample * BakeMaxShadowUpsample + WordBits - 1) / WordBits] = {};
};

} // namespace rocks::ignis
