#pragma once

#include <Base/Types.h>

// 격자 칸마다의 난수다(Docs/Design/TextureGraph.ko.md 5.2절). 문서를 다시 열어도 같은 그림이 나오게
// 값을 바꾸지 않는다.
namespace rocks::texturegraph {

// 정수 셋을 고르게 섞은 값이다(xxHash의 마무리 섞기).
inline uint32 HashTextureCell(uint32 x, uint32 y, uint32 seed) noexcept {
    uint32 hash = x * 0x9E3779B1u + y * 0x85EBCA77u + seed * 0xC2B2AE3Du;
    hash ^= hash >> 15;
    hash *= 0x85EBCA77u;
    hash ^= hash >> 13;
    hash *= 0xC2B2AE3Du;
    hash ^= hash >> 16;
    return hash;
}

// 섞은 값을 [0, 1)로 바꾼다.
inline float HashToUnit(uint32 hash) noexcept {
    // float가 정확히 담는 24비트만 쓴다.
    constexpr uint32 DroppedBits = 8;
    constexpr float Scale = 1.0f / 16777216.0f;
    return static_cast<float>(hash >> DroppedBits) * Scale;
}

} // namespace rocks::texturegraph
