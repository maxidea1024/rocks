#pragma once

#include <Base/Types.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Vector2.h>
#include <Shared/RaySceneLayout.h>

namespace rocks::render {

// 마스크 구획의 불투명도 테이블에서 자리를 찾는 규칙이다(Docs/Design/RayScene 8.2.1절). 셰이더의
// RayTracing/RayOpacityTable.rsh와 같다.
//
// 사용 예:
//   const uint32 level = RayOpacityLevelFor(triangleCount);
//   const uint32 words = triangleCount * RayOpacityWordsPerTriangle(level);
//   const uint32 word = firstWord + triangle * RayOpacityWordsPerTriangle(level) +
//                       RayOpacityBitOf(barycentrics, level) / 32;

// 구획 하나의 작은 삼각형 수가 이것을 넘지 않는 가장 큰 level을 쓴다(128 KB).
inline constexpr uint64 RayOpacitySectionBits = 1ull << 20;

// 삼각형 하나의 작은 삼각형 수와 word 수다. level은 RayOpacityMinLevel 이상이다.
constexpr uint32 RayOpacityMicroTriangles(uint32 level) noexcept {
    return 1u << (2u * level);
}

constexpr uint32 RayOpacityWordsPerTriangle(uint32 level) noexcept {
    return 1u << (2u * level - 5u);
}

// 삼각형이 이만큼인 구획의 level이다.
constexpr uint32 RayOpacityLevelFor(uint32 triangleCount) noexcept {
    for (uint32 level = RayOpacityMaxLevel; level > RayOpacityMinLevel; --level) {
        if (uint64{triangleCount} * RayOpacityMicroTriangles(level) <= RayOpacitySectionBits) {
            return level;
        }
    }

    return RayOpacityMinLevel;
}

// 구획 기록의 넷째 값이다. firstWord는 RayOpacityWordStep의 배수다. 0은 테이블이 없는 구획이다.
constexpr uint32 EncodeRayOpacityPlace(uint32 firstWord, uint32 level) noexcept {
    return firstWord / RayOpacityWordStep | level << RayOpacityLevelShift;
}

// 무게(정점 1과 2의 것)의 자리를 담는 작은 삼각형의 번호다.
inline uint32 RayOpacityBitOf(const Vec2& barycentrics, uint32 level) noexcept {
    const uint32 last = (1u << level) - 1u;
    const float scale = static_cast<float>(1u << level);
    const float u = math::Clamp(barycentrics.x, 0.0f, 1.0f) * scale;
    const float v = math::Clamp(barycentrics.y, 0.0f, 1.0f) * scale;
    const uint32 x = math::Min(static_cast<uint32>(u), last);
    const uint32 y = math::Min(static_cast<uint32>(v), last);
    const bool flipped =
        (u - static_cast<float>(x)) + (v - static_cast<float>(y)) > 1.0f && x + y < last;
    return flipped ? (last - y) * (last + 1u) + (last - x) : y * (last + 1u) + x;
}

// 작은 삼각형의 가운데의 무게다.
inline Vec2 RayOpacityCenterOf(uint32 bit, uint32 level) noexcept {
    const uint32 size = 1u << level;
    const uint32 x = bit & (size - 1u);
    const uint32 y = bit >> level;
    const bool flipped = x + y >= size;
    const float column = static_cast<float>(flipped ? size - 1u - x : x);
    const float row = static_cast<float>(flipped ? size - 1u - y : y);
    const float middle = flipped ? 2.0f / 3.0f : 1.0f / 3.0f;
    return Vec2{(column + middle) / static_cast<float>(size),
                (row + middle) / static_cast<float>(size)};
}

} // namespace rocks::render
