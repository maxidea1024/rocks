#pragma once

#include "TextureNodeCall.h"
#include "TexturePixels.h"

#include <TextureGraphTools/TextureNodeOptions.h>

// 핀 값에서 정하는 계산의 설정이다(Docs/Design/TextureGraph.ko.md 5장). CPU 계산(Nodes/*.cpp)과
// 셰이더 계산(TextureProgramBuilder)이 같은 값을 쓴다.
namespace rocks::texturegraph {

// Exp의 결과가 float를 넘지 않는 가장 큰 지수다.
inline constexpr float MaxTextureExponent = 88.0f;
// 자연로그의 밑을 바꾸는 배율이다.
inline constexpr float NaturalToBase2 = 1.44269504f;
inline constexpr float NaturalToBase10 = 0.434294482f;
// 나눗셈에 쓰는 가장 좁은 밝기 범위다.
inline constexpr float MinToneRange = 1.0e-4f;
// Strength 1일 때 높이 1의 크기다(그림 폭에 대한 비율).
inline constexpr float NormalHeightScale = 0.05f;
// Slope Blur가 기울기를 재는 거리다(그림 폭에 대한 비율).
inline constexpr float SlopeBlurReach = 0.004f;
inline constexpr uint32 MaxSlopeBlurSamples = 32;
// Gaussian을 흉내 내는 상자 흐림의 횟수다. 세 번이면 눈으로 구별되지 않는다.
inline constexpr uint32 BoxBlurPasses = 3;

// 그림을 만드는 노드의 결과 수다. 다른 노드는 1이다.
constexpr usize TextureOutputCountOf(TextureNodeOp op) noexcept {
    constexpr usize CellsOutputCount = 3;
    return op == TextureNodeOp::Cells                                        ? CellsOutputCount
           : op == TextureNodeOp::Bricks || op == TextureNodeOp::TileSampler ? 2
                                                                             : 1;
}

struct NoiseSettings {
    TextureNoiseKind kind;
    uint32 cellsX;
    uint32 cellsY;
    uint32 octaves;
    uint32 lacunarity;
    float persistence;
    uint32 seed;
};

inline NoiseSettings NoiseSettingsOf(const TextureNodeCall& call) noexcept {
    constexpr uint32 MaxOctaves = 10;
    const uint32 scale = call.Count(1);
    // 정사각형이 아닌 그림에서도 칸이 정사각형에 가깝고 양쪽 끝이 이어진다.
    const float rows = static_cast<float>(scale) * static_cast<float>(call.height) /
                       static_cast<float>(call.width);
    return {.kind = call.Choice<TextureNoiseKind>(0),
            .cellsX = scale,
            .cellsY = static_cast<uint32>(math::Max(platform::PlatformMath::Round(rows), 1.0f)),
            .octaves = math::Min(call.Count(2), MaxOctaves),
            .lacunarity = call.Count(3),
            .persistence = call.Float(4),
            .seed = static_cast<uint32>(call.values[5].integer)};
}

struct ShapeSettings {
    // 변의 수가 정해진 종류는 Polygon으로 바꾼다.
    TextureShapeKind kind;
    uint32 sides;
    float softness;
    float thickness;
    Vec2 center;
    Vec2 half;
    float cosine;
    float sine;
};

inline ShapeSettings ShapeSettingsOf(const TextureNodeCall& call) noexcept {
    using platform::PlatformMath;
    // 0으로 나누지 않게 하는 가장 작은 반지름이다.
    constexpr float MinHalfSize = 1.0e-6f;
    constexpr uint32 TriangleSides = 3;
    constexpr uint32 PentagonSides = 5;
    constexpr uint32 HexagonSides = 6;
    const auto kind = call.Choice<TextureShapeKind>(0);
    const uint32 fixedSides = kind == TextureShapeKind::Triangle   ? TriangleSides
                              : kind == TextureShapeKind::Pentagon ? PentagonSides
                              : kind == TextureShapeKind::Hexagon  ? HexagonSides
                                                                   : 0;
    const float angle = math::DegreesToRadians(call.Float(3));
    const Vec2 size = call.Vector(2);
    return {.kind = fixedSides != 0 ? TextureShapeKind::Polygon : kind,
            .sides = fixedSides != 0 ? fixedSides : math::Max(call.Count(5), TriangleSides),
            // 가장자리는 적어도 한 화소에 걸쳐 바뀐다.
            .softness = math::Max(call.Float(4), 1.0f / static_cast<float>(call.width)),
            .thickness = Saturate(call.Float(6)),
            .center = call.Vector(1),
            .half =
                Vec2(math::Max(size.x * 0.5f, MinHalfSize), math::Max(size.y * 0.5f, MinHalfSize)),
            .cosine = PlatformMath::Cos(angle),
            .sine = PlatformMath::Sin(angle)};
}

struct TileSettings {
    uint32 columns;
    uint32 rows;
    float scale;
    float scaleRandom;
    float rotation;
    float rotationRandom;
    float offsetRandom;
    float valueRandom;
    float rowOffset;
    uint32 seed;
    // 화소가 속한 칸에서 타일을 찾는 거리(칸 수)다.
    int32 reach;
    // 칸 하나의 높이/폭이다. 회전이 타일의 모양을 비틀지 않게 한다.
    float cellAspect;
};

inline TileSettings TileSettingsOf(const TextureNodeCall& call) noexcept {
    constexpr float HalfDiagonal = 0.70710678f;
    TileSettings settings{.columns = call.Count(1),
                          .rows = call.Count(2),
                          .scale = math::Clamp(call.Float(3), 0.0f, 2.0f),
                          .scaleRandom = Saturate(call.Float(4)),
                          .rotation = math::DegreesToRadians(call.Float(5)),
                          .rotationRandom = Saturate(call.Float(6)),
                          .offsetRandom = Saturate(call.Float(7)),
                          .valueRandom = Saturate(call.Float(8)),
                          .rowOffset = call.Float(9),
                          .seed = static_cast<uint32>(call.values[10].integer),
                          .reach = 0,
                          .cellAspect = 1.0f};
    settings.cellAspect = static_cast<float>(call.height) * static_cast<float>(settings.columns) /
                          (static_cast<float>(call.width) * static_cast<float>(settings.rows));
    // 돌린 타일의 모서리가 닿는 칸까지 본다. 납작한 칸은 긴 변이 이웃 칸을 더 많이 덮는다.
    constexpr float MaxReach = 4.0f;
    const float stretch = math::Max(settings.cellAspect, 1.0f / settings.cellAspect);
    const float extent =
        settings.scale * HalfDiagonal *
            (settings.rotation == 0.0f && settings.rotationRandom == 0.0f ? 1.0f : stretch) +
        settings.offsetRandom * 0.5f - 0.5f;
    settings.reach =
        static_cast<int32>(platform::PlatformMath::Ceil(math::Clamp(extent, 0.0f, MaxReach)));
    return settings;
}

struct CellSettings {
    uint32 columns;
    uint32 rows;
    float jitter;
    uint32 seed;
};

inline CellSettings CellSettingsOf(const TextureNodeCall& call) noexcept {
    const uint32 scale = call.Count(0);
    const float rows = static_cast<float>(scale) * static_cast<float>(call.height) /
                       static_cast<float>(call.width);
    return {.columns = scale,
            .rows = static_cast<uint32>(math::Max(platform::PlatformMath::Round(rows), 1.0f)),
            .jitter = Saturate(call.Float(1)),
            .seed = static_cast<uint32>(call.values[2].integer)};
}

// 검정이 끝나는 밝기와 흰색까지의 폭이다.
struct HistogramScanRange {
    float start;
    float width;
};

// Position이 0이면 모두 검정, 1이면 모두 흰색이다. Contrast는 그 사이의 경계가 얼마나 날카로운지다.
inline HistogramScanRange HistogramScanRangeOf(const TextureNodeCall& call) noexcept {
    const float width = math::Max(1.0f - Saturate(call.Float(2)), MinToneRange);
    return {.start = (1.0f - Saturate(call.Float(1))) * (1.0f + width) - width, .width = width};
}

// 길이 count인 반복 줄에서 너비 2 * radius + 1인 상자다. 정수가 아닌 반지름은 양 끝 화소를 그만큼만
// 더한다.
struct BoxBlurKernel {
    usize count;
    usize whole;
    float fraction;
    double scale;

    BoxBlurKernel(usize length, float radius) noexcept : count(length) {
        const float longest = static_cast<float>(length - 1) * 0.5f;
        const float used = math::Min(radius, longest);
        whole = static_cast<usize>(used);
        fraction = used - static_cast<float>(whole);
        scale = 1.0 / (2.0 * static_cast<double>(used) + 1.0);
    }

    usize Ahead(usize at, usize distance) const noexcept {
        const usize index = at + distance;
        return index >= count ? index - count : index;
    }

    usize Behind(usize at, usize distance) const noexcept {
        return at >= distance ? at - distance : at + count - distance;
    }
};

// Radius는 표준편차의 두 배다. 상자를 세 번 거치면 분산이 (너비² - 1) / 4가 된다.
inline float BoxBlurRadiusOf(const TextureNodeCall& call) noexcept {
    const float deviation = math::Max(call.Float(1), 0.0f) * static_cast<float>(call.width) * 0.5f;
    return (platform::PlatformMath::Sqrt(4.0f * deviation * deviation + 1.0f) - 1.0f) * 0.5f;
}

// 여러 번 반복하면 화소 하나가 여러 원본 화소를 덮는다. 한 축에서 나눠 읽는 횟수다.
inline uint32 TransformSamplesOf(Vec2 tiling) noexcept {
    constexpr float MaxSamples = 4.0f;
    const float densest = math::Max(math::Abs(tiling.x), math::Abs(tiling.y));
    return densest > 1.0f
               ? static_cast<uint32>(platform::PlatformMath::Ceil(math::Min(densest, MaxSamples)))
               : 1;
}

// Distance가 검정이 되는 거리(화소)다.
inline float DistanceReachOf(const TextureNodeCall& call) noexcept {
    return math::Max(call.Float(2) * static_cast<float>(call.width), 1.0f);
}

} // namespace rocks::texturegraph
