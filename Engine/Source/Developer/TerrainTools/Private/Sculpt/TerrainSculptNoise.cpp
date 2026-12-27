// Noise의 식(Docs/Design/Terrain 8.9.2절 — UE LandscapeEdModePaintTools.cpp:29–47·1560–1680,
// LandscapeEdModeTools.h의 FNoiseParameter).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "TerrainSculptMath.h"

#include <Core/Assert.h>
#include <Core/Math/MathUtility.h>
#include <TerrainTools/Sculpt/TerrainSculpt.h>

namespace rocks {

using namespace terrain_sculpt_math;

namespace {

// UE FNoiseParameter::Permutations다. Core의 PerlinNoise1D와 순열이 다르다.
constexpr uint8 NoisePermutations[256] = {
    151, 160, 137, 91,  90,  15,  131, 13,  201, 95,  96,  53,  194, 233, 7,   225, 140, 36,  103,
    30,  69,  142, 8,   99,  37,  240, 21,  10,  23,  190, 6,   148, 247, 120, 234, 75,  0,   26,
    197, 62,  94,  252, 219, 203, 117, 35,  11,  32,  57,  177, 33,  88,  237, 149, 56,  87,  174,
    20,  125, 136, 171, 168, 68,  175, 74,  165, 71,  134, 139, 48,  27,  166, 77,  146, 158, 231,
    83,  111, 229, 122, 60,  211, 133, 230, 220, 105, 92,  41,  55,  46,  245, 40,  244, 102, 143,
    54,  65,  25,  63,  161, 1,   216, 80,  73,  209, 76,  132, 187, 208, 89,  18,  169, 200, 196,
    135, 130, 116, 188, 159, 86,  164, 100, 109, 198, 173, 186, 3,   64,  52,  217, 226, 250, 124,
    123, 5,   202, 38,  147, 118, 126, 255, 82,  85,  212, 207, 206, 59,  227, 47,  16,  58,  17,
    182, 189, 28,  42,  223, 183, 170, 213, 119, 248, 152, 2,   44,  154, 163, 70,  221, 153, 101,
    155, 167, 43,  172, 9,   129, 22,  39,  253, 19,  98,  108, 110, 79,  113, 224, 232, 178, 185,
    112, 104, 218, 246, 97,  228, 251, 34,  242, 193, 238, 210, 144, 12,  191, 179, 162, 241, 81,
    51,  145, 235, 249, 14,  239, 107, 49,  192, 214, 31,  181, 199, 106, 157, 184, 84,  204, 176,
    115, 121, 50,  45,  127, 4,   150, 254, 138, 236, 205, 93,  222, 114, 67,  29,  24,  72,  243,
    141, 128, 195, 78,  66,  215, 61,  156, 180};

constexpr int32 NoisePeriodMask = 255;
constexpr uint32 NoiseOctaves = 4;
// 무늬가 이보다 작으면 잡음이 없다(UE DELTA).
constexpr float NoiseMinScale = 0.00001f;

int32 NoisePermutation(int32 index) noexcept {
    return NoisePermutations[index & NoisePeriodMask];
}

float NoiseFade(float value) noexcept {
    return value * value * value * (value * (value * 6.0f - 15.0f) + 10.0f);
}

// 순열 값의 낮은 4 bit가 기울기를 고른다(UE FNoiseParameter::Grad).
float NoiseGradient(int32 permuted, float x, float y) noexcept {
    const int32 choice = permuted & 15;
    const bool usesBoth = choice == 12 || choice == 13;
    const float first = choice < 8 || usesBoth ? x : y;
    const float second = choice < 4 || usesBoth ? y : 0.0f;
    return ((choice & 1) == 0 ? first : -first) + ((choice & 2) == 0 ? second : -second);
}

// x와 y는 0 이상이다.
float NoisePerlin(float x, float y) noexcept {
    const int32 cellX = static_cast<int32>(x);
    const int32 cellY = static_cast<int32>(y);
    const float localX = x - static_cast<float>(cellX);
    const float localY = y - static_cast<float>(cellY);
    const int32 wrappedY = cellY & NoisePeriodMask;
    const int32 left = NoisePermutation(cellX) + wrappedY;
    const int32 right = NoisePermutation((cellX & NoisePeriodMask) + 1) + wrappedY;
    const auto corner = [](int32 index, float offsetX, float offsetY) noexcept {
        return NoiseGradient(NoisePermutation(NoisePermutation(index)), offsetX, offsetY);
    };
    const float fadeX = NoiseFade(localX);
    const float above =
        SculptLerp(corner(left, localX, localY), corner(right, localX - 1.0f, localY), fadeX);
    const float below = SculptLerp(corner(left + 1, localX, localY - 1.0f),
                                   corner(right + 1, localX - 1.0f, localY - 1.0f), fadeX);
    return SculptLerp(above, below, NoiseFade(localY));
}

} // namespace

float TerrainSculpt::SampleNoise(int32 x, int32 y, float noiseScale) noexcept {
    if (!(noiseScale > NoiseMinScale)) {
        return 0.0f;
    }

    const float sampleX = math::Abs(static_cast<float>(x));
    const float sampleY = math::Abs(static_cast<float>(y));
    float noise = 0.0f;
    for (uint32 octave = 0; octave < NoiseOctaves; ++octave) {
        const float shift = static_cast<float>(1u << octave);
        const float scale = shift / noiseScale;
        noise += NoisePerlin(sampleX * scale, sampleY * scale) / shift;
    }

    return noise;
}

float TerrainSculpt::NoiseAmount(float strength, float brushRadius, double scaleZ) noexcept {
    const float size = brushRadius < FullNoiseRadius ? brushRadius / FullNoiseRadius : 1.0f;
    return strength * StrengthScale(brushRadius, scaleZ) * size;
}

void TerrainSculpt::AddNoise(const TerrainBrushValues& brush, float amount, TerrainNoiseMode mode,
                             float noiseScale, TerrainHeightGrid& grid) noexcept {
    ROCKS_ASSERT(brush.IsEmpty() || grid.Covers(brush.bounds, 0));
    SculptForEach(brush, grid, [&](int32 x, int32 y, float value, uint16& height) noexcept {
        const float amplitude = value * amount;
        float change = SampleNoise(x, y, noiseScale) * amplitude;
        // 진폭만큼 옮겨 한쪽으로만 움직이게 한다.
        if (mode == TerrainNoiseMode::Add) {
            change += amplitude;
        } else if (mode == TerrainNoiseMode::Subtract) {
            change -= amplitude;
        }

        height = static_cast<uint16>(SculptClampHeight(static_cast<float>(height) + change));
    });
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
