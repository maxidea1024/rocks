#pragma once

#include <Base/Types.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Vector2.h>
#include <Shared/RaySceneLayout.h>

namespace rocks::render {

// 마스크 구획의 불투명도 테이블과 반투명 구획의 투과 테이블에서 자리를 찾는 규칙이다
// (Docs/Design/RayScene 8.2.1절과 10.13.4절). 셰이더의 RayTracing/RayOpacityTable.rsh,
// RayTracing/RayTransmissionTable.rsh와 같다. 투과 테이블의 level은 한 변을 나눈 지수 + 1이다.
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

// 투과 테이블은 구획 하나에 1 MB까지 쓴다.
inline constexpr uint64 RayTransmissionSectionCells = 1ull << 17;

constexpr uint32 RayTransmissionSubdivision(uint32 level) noexcept {
    return level - 1u;
}

constexpr uint32 RayTransmissionLevelFor(uint32 triangleCount) noexcept {
    for (uint32 level = RayTransmissionMaxLevel; level > RayTransmissionMinLevel; --level) {
        const uint32 cells = RayOpacityMicroTriangles(RayTransmissionSubdivision(level));
        if (uint64{triangleCount} * cells <= RayTransmissionSectionCells) {
            return level;
        }
    }

    return RayTransmissionMinLevel;
}

// 두 가지 테이블을 함께 다루는 값이다. transmission이면 투과 테이블이다.
struct RayOpacityLayout {
    bool transmission = false;

    constexpr uint32 MinLevel() const noexcept {
        return transmission ? RayTransmissionMinLevel : RayOpacityMinLevel;
    }

    constexpr uint32 LevelFor(uint32 triangleCount) const noexcept {
        return transmission ? RayTransmissionLevelFor(triangleCount)
                            : RayOpacityLevelFor(triangleCount);
    }

    // 삼각형의 한 변을 2의 이 거듭제곱으로 나눈다.
    constexpr uint32 Subdivision(uint32 level) const noexcept {
        return transmission ? RayTransmissionSubdivision(level) : level;
    }

    constexpr uint32 CellsPerTriangle(uint32 level) const noexcept {
        return RayOpacityMicroTriangles(Subdivision(level));
    }

    constexpr uint32 WordsPerTriangle(uint32 level) const noexcept {
        return transmission ? CellsPerTriangle(level) * RayTransmissionWords
                            : RayOpacityWordsPerTriangle(level);
    }
};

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
    // 빗변 위의 자리는 바깥 칸으로 떨어질 수 있다. 그 칸의 번호는 뒤집힌 작은 삼각형의 것이라
    // 안쪽으로 당긴다.
    const uint32 y = math::Min(static_cast<uint32>(v), last - x);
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
