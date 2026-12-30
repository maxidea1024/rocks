#include "PlumePortRandom.h"

#include <Core/Assert.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/WeightedAliasTable.h>
#include <PlumeVm/PlumeVmExternal.h>

namespace rocks {

namespace {

constexpr uint32 RandMultiplier = 1664525u;
constexpr uint32 RandIncrement = 1013904223u;
constexpr uint32 RandSeed3Shift = 16;
constexpr uint32 RandFractionShift = 8;
constexpr uint32 RandFractionMask = 0x00FFFFFFu;
constexpr float RandFractionUnit = 1.0f / 16777216.0f; // 2^-24
// UE INDEX_NONE — 비결정 난수 표지다.
constexpr int32 RandNondeterministicSeed3 = -1;

float Fraction(uint32 value) noexcept {
    // UE는 int32 산술 >>지만 0xFFFFFF로 가리므로 논리 >>와 같은 값이다.
    return static_cast<float>((value >> RandFractionShift) & RandFractionMask) * RandFractionUnit;
}

} // namespace

Vec3 PlumePortDeterministicRand3(const PlumePortRandInfo& info, int32 counter) noexcept {
    uint32 x = static_cast<uint32>(info.seed1) * RandMultiplier + RandIncrement;
    uint32 y = static_cast<uint32>(info.seed2) * RandMultiplier + RandIncrement;
    uint32 z =
        (static_cast<uint32>(counter) | (static_cast<uint32>(info.seed3) << RandSeed3Shift)) *
            RandMultiplier +
        RandIncrement;
    for (int32 round = 0; round < 2; ++round) {
        x += y * z;
        y += z * x;
        z += x * y;
    }

    return Vec3(Fraction(x), Fraction(y), Fraction(z));
}

int32 PlumePortRandRange(float rand, int32 min, int32 max) noexcept {
    const int64 span = static_cast<int64>(max) - static_cast<int64>(min) + 1;
    // |rand × span| < 2³³라 int64 변환은 정의된다(0 쪽으로 자름 — UE int()).
    int64 offset = static_cast<int64>(rand * static_cast<float>(span));
    if (span > 0 && offset >= span) {
        offset = span - 1;
    } else if (span < 0 && offset <= span) {
        offset = span + 1;
    }

    return static_cast<int32>(static_cast<int64>(min) + offset);
}

Vec3 PlumePortBarycentric(Vec2 r) noexcept {
    const float s = math::Sqrt(r.x);
    return Vec3(1.0f - s, s * (1.0f - r.y), r.y * s);
}

PlumePortRandom::PlumePortRandom(const PlumeVmExternalContext& context, int32 row,
                                 const PlumePortRandInfo& info) noexcept
    : context_(context), row_(row), info_(info) {
}

PlumePortRandInfo PlumePortRandom::ReadInfo(const PlumeVmExternalContext& context,
                                            uint32 firstInput, int32 row) noexcept {
    PlumePortRandInfo info;
    info.seed1 = context.InputInt(firstInput, row);
    info.seed2 = context.InputInt(firstInput + 1, row);
    info.seed3 = context.InputInt(firstInput + 2, row);
    return info;
}

bool PlumePortRandom::IsDeterministic() const noexcept {
    return info_.seed3 != RandNondeterministicSeed3;
}

Vec3 PlumePortRandom::Rand3() noexcept {
    if (IsDeterministic()) {
        return PlumePortDeterministicRand3(info_, context_.NextRandomCounter(row_));
    }

    const float x = NextFraction();
    const float y = NextFraction();
    return Vec3(x, y, NextFraction());
}

Vec2 PlumePortRandom::Rand2() noexcept {
    if (IsDeterministic()) {
        const Vec3 value = Rand3();
        return Vec2(value.x, value.y);
    }

    const float x = NextFraction();
    return Vec2(x, NextFraction());
}

float PlumePortRandom::Rand() noexcept {
    return IsDeterministic() ? Rand3().x : NextFraction();
}

int32 PlumePortRandom::RandRange(int32 min, int32 max) noexcept {
    return PlumePortRandRange(Rand(), min, max);
}

float PlumePortRandom::RandRange(float min, float max) noexcept {
    return min + Rand() * (max - min);
}

Vec3 PlumePortRandom::RandomBarycentricCoord() noexcept {
    return PlumePortBarycentric(Rand2());
}

int32 PlumePortRandom::PickAlias(Span<const float> probabilities,
                                 Span<const int32> aliases) noexcept {
    ROCKS_ASSERT(probabilities.Size() == aliases.Size());
    const float r1 = Rand();
    const float r0 = Rand();
    return math::PickWeightedAlias(probabilities, aliases, r0, r1);
}

float PlumePortRandom::NextFraction() noexcept {
    const float value = context_.Random01(row_, stream_);
    ++stream_;
    return value;
}

} // namespace rocks
