#include "MountainNoise.h"

#include <Core/Math/MathUtility.h>

namespace sandbox::mountain {

using namespace rocks;

namespace {

constexpr float DiagonalGradient = 0.70710678f;
constexpr float CellGradients[8][2] = {{1.0f, 0.0f},
                                       {-1.0f, 0.0f},
                                       {0.0f, 1.0f},
                                       {0.0f, -1.0f},
                                       {DiagonalGradient, DiagonalGradient},
                                       {-DiagonalGradient, DiagonalGradient},
                                       {DiagonalGradient, -DiagonalGradient},
                                       {-DiagonalGradient, -DiagonalGradient}};
constexpr uint32 CellGradientMask = 7;

// 기울기 잡음의 가장 큰 값(1/√2)을 1로 편다.
constexpr float GradientNoiseScale = 1.41f;

// 층마다 촘촘해지는 배율이다. 2가 아니어서 층의 격자 점이 겹치지 않는다.
constexpr float FractalFrequency = 2.03f;
constexpr float RidgeFrequency = 2.07f;
constexpr float OctaveGain = 0.5f;

// 층마다 seed를 띄우는 간격이다.
constexpr uint32 FractalSeedStep = 17;
constexpr uint32 RidgeSeedStep = 31;

float CellValue(int32 x, int32 y, float dx, float dy, uint32 seed) noexcept {
    const float* gradient = CellGradients[HashCell(x, y, seed) & CellGradientMask];
    return gradient[0] * dx + gradient[1] * dy;
}

float Fade(float t) noexcept {
    return t * t * t * (t * (t * 6.0f - 15.0f) + 10.0f);
}

} // namespace

uint32 HashCell(int32 x, int32 y, uint32 seed) noexcept {
    uint32 hash = seed * 0x9E3779B1u ^ static_cast<uint32>(x) * 0x85EBCA77u ^
                  static_cast<uint32>(y) * 0xC2B2AE3Du;
    hash ^= hash >> 15;
    hash *= 0x2C1B3C6Du;
    hash ^= hash >> 12;
    hash *= 0x297A2D39u;
    hash ^= hash >> 15;
    return hash;
}

float GradientNoise(float x, float y, uint32 seed) noexcept {
    const float floorX = math::Floor(x);
    const float floorY = math::Floor(y);
    const auto cellX = static_cast<int32>(floorX);
    const auto cellY = static_cast<int32>(floorY);
    const float dx = x - floorX;
    const float dy = y - floorY;
    const float u = Fade(dx);
    const float top = math::Lerp(CellValue(cellX, cellY, dx, dy, seed),
                                 CellValue(cellX + 1, cellY, dx - 1.0f, dy, seed), u);
    const float bottom = math::Lerp(CellValue(cellX, cellY + 1, dx, dy - 1.0f, seed),
                                    CellValue(cellX + 1, cellY + 1, dx - 1.0f, dy - 1.0f, seed), u);
    return GradientNoiseScale * math::Lerp(top, bottom, Fade(dy));
}

float FractalNoise(float x, float y, int32 octaves, uint32 seed) noexcept {
    float total = 0.0f;
    float gain = OctaveGain;
    for (int32 octave = 0; octave < octaves; ++octave) {
        total += gain * GradientNoise(x, y, seed + static_cast<uint32>(octave) * FractalSeedStep);
        x *= FractalFrequency;
        y *= FractalFrequency;
        gain *= OctaveGain;
    }

    return total;
}

float RidgeNoise(float x, float y, int32 octaves, uint32 seed) noexcept {
    float total = 0.0f;
    float gain = OctaveGain;
    float previous = 1.0f;
    for (int32 octave = 0; octave < octaves; ++octave) {
        const float ridge =
            1.0f -
            math::Abs(GradientNoise(x, y, seed + static_cast<uint32>(octave) * RidgeSeedStep));
        const float sharp = ridge * ridge;
        total += gain * sharp * previous;
        previous = sharp;
        x *= RidgeFrequency;
        y *= RidgeFrequency;
        gain *= OctaveGain;
    }

    return total;
}

float SmoothStep(float low, float high, float value) noexcept {
    const float t = math::Clamp((value - low) / (high - low), 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

} // namespace sandbox::mountain
