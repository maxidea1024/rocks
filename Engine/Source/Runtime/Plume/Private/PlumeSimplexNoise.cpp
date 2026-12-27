#include "PlumeSimplexNoise.h"

#include <Base/NumericLimits.h>
#include <Core/Math/MathUtility.h>

// UE NiagaraSimplexNoise.cpp의 CPU 판이다(9.12.2절). 각 식은 UE 원문의 피연산자 차례를 따른다.
namespace rocks::detail {

namespace {

constexpr uint32 PcgMultiplier = 1664525u;
constexpr uint32 PcgIncrement = 1013904223u;
constexpr uint32 PcgOutputShift = 16;
constexpr float SeedOffsetScale = 1.0f / 100.0f;
constexpr uint32 GradientBitX = 0x8000u;
constexpr uint32 GradientBitY = 0x4000u;
constexpr uint32 GradientBitZ = 0x2000u;
constexpr float GradientScaleX = 1.0f / 0x4000;
constexpr float GradientScaleY = 1.0f / 0x2000;
constexpr float GradientScaleZ = 1.0f / 0x1000;
constexpr float SkewFactor = 1.0f / 3.0f;
constexpr float UnskewFactor = 1.0f / 6.0f;
constexpr float CornerOffset1 = 1.0f / 6.0f;
constexpr float CornerOffset2 = 1.0f / 3.0f;
constexpr float CornerOffset3 = 0.5f;
constexpr float CornerHashScale = 6.0f;
constexpr float CornerHashBias = 0.5f;
constexpr float SmoothScale = 1024.0f / 375.0f;
constexpr int32 CornerCount = 4;
constexpr int32 Axes = static_cast<int32>(PlumeSimplexAxes);
constexpr float Int32RangeEnd = 2147483648.0f;
constexpr int32 Int32Min = NumericLimits<int32>::Min();

// UE Rand3DPCG16: 성분마다 uint32 PCG 한 걸음, 섞기 두 번, 위 16 bit다.
void Rand3DPcg16(const int32 (&p)[Axes], uint32 (&out)[Axes]) noexcept {
    uint32 x = static_cast<uint32>(p[0]) * PcgMultiplier + PcgIncrement;
    uint32 y = static_cast<uint32>(p[1]) * PcgMultiplier + PcgIncrement;
    uint32 z = static_cast<uint32>(p[2]) * PcgMultiplier + PcgIncrement;
    x += y * z;
    y += z * x;
    z += x * y;
    x += y * z;
    y += z * x;
    z += x * y;
    out[0] = x >> PcgOutputShift;
    out[1] = y >> PcgOutputShift;
    out[2] = z >> PcgOutputShift;
}

// UE FGenericPlatformMath::TruncToInt32(float) = (int32)F다. int32 범위 밖·NaN은 UE x64 빌드
// 결과(cvttss2si의 0x80000000)로 정한다(9.12.2절 — 플랫폼마다 다르지 않게).
int32 UeTruncToInt(float value) noexcept {
    if (!(value >= -Int32RangeEnd && value < Int32RangeEnd)) {
        return Int32Min;
    }

    return static_cast<int32>(value);
}

// UE FGenericPlatformMath::FloorToInt32(float): I = TruncToInt32(F); I -= ((float)I > F)다. 빼기는
// x64처럼 감긴다(F < −2^31이면 0x80000000 − 1 = 0x7FFFFFFF).
int32 UeFloorToInt(float value) noexcept {
    const int32 truncated = UeTruncToInt(value);
    const uint32 borrow = static_cast<float>(truncated) > value ? 1u : 0u;
    return static_cast<int32>(static_cast<uint32>(truncated) - borrow);
}

// UE FMath::Clamp(X, Min, Max) = Max(Min(X, Max), Min)다(UnrealMathUtility.h — Min(A, B) =
// A < B ? A : B, Max(A, B) = B < A ? A : B, GenericPlatformMath.h). NaN이면 Max이고, −0은 +0이 된다
// (Rocks Clamp는 NaN을 그대로 돌려주므로 쓰지 않는다 — PUD284).
float UeClamp(float value, float minimum, float maximum) noexcept {
    const float upper = value < maximum ? value : maximum;
    return minimum < upper ? upper : minimum;
}

// UE SimplexGvec: 세 bit를 −1·+1 기울기 성분으로 바꾼다.
void SimplexGvec(uint32 rand, float (&out)[Axes]) noexcept {
    out[0] = static_cast<float>(rand & GradientBitX) * GradientScaleX - 1.0f;
    out[1] = static_cast<float>(rand & GradientBitY) * GradientScaleY - 1.0f;
    out[2] = static_cast<float>(rand & GradientBitZ) * GradientScaleZ - 1.0f;
}

// UE FVector3f::Dot(x·x + y·y + z·z, 왼쪽부터)다.
float Dot(const float (&a)[Axes], const float (&b)[Axes]) noexcept {
    return a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
}

} // namespace

void PlumeSimplexNoiseOffset(uint32 seed, float (&offset)[PlumeSimplexAxes]) noexcept {
    const int32 lane = static_cast<int32>(seed);
    const int32 p[Axes] = {lane, lane, lane};
    uint32 rand[Axes] = {};
    Rand3DPcg16(p, rand);
    for (int32 axis = 0; axis < Axes; ++axis) {
        // UE FVector3f(Rand.X, …): int32 성분을 float로 바꾼다(16 bit 값이라 정확하다).
        offset[axis] = static_cast<float>(static_cast<int32>(rand[axis])) * SeedOffsetScale;
    }
}

void PlumeJacobianSimplex(
    const float (&v)[PlumeSimplexAxes],
    float (&jacobian)[PlumeSimplexAxes][PlumeSimplexJacobianColumns]) noexcept {
    const float skew = (v[0] + v[1] + v[2]) * SkewFactor;
    const float tet[Axes] = {math::Floor(v[0] + skew), math::Floor(v[1] + skew),
                             math::Floor(v[2] + skew)};
    const float unskew = (tet[0] + tet[1] + tet[2]) * UnskewFactor;
    const float base[Axes] = {tet[0] - unskew, tet[1] - unskew, tet[2] - unskew};
    const float f[Axes] = {v[0] - base[0], v[1] - base[1], v[2] - base[2]};
    const float g[Axes] = {f[0] >= f[1] ? 1.0f : 0.0f, f[1] >= f[2] ? 1.0f : 0.0f,
                           f[2] >= f[0] ? 1.0f : 0.0f};
    const float h[Axes] = {1.0f - g[2], 1.0f - g[0], 1.0f - g[1]};

    float corners[CornerCount][Axes] = {};
    for (int32 axis = 0; axis < Axes; ++axis) {
        // UE ComponentMin·ComponentMax(성분마다 Min·Max — 둘 다 0·1이라 NaN이 없다).
        const float low = math::Min(g[axis], h[axis]) - CornerOffset1;
        const float high = math::Max(g[axis], h[axis]) - CornerOffset2;
        corners[0][axis] = base[axis];
        corners[1][axis] = base[axis] + low;
        corners[2][axis] = base[axis] + high;
        corners[3][axis] = base[axis] + CornerOffset3;
    }

    for (int32 row = 0; row < Axes; ++row) {
        for (float& cell : jacobian[row]) {
            cell = 0.0f;
        }
    }

    for (const float (&corner)[Axes] : corners) {
        const float rel[Axes] = {v[0] - corner[0], v[1] - corner[1], v[2] - corner[2]};
        const int32 cell[Axes] = {UeFloorToInt(CornerHashScale * corner[0] + CornerHashBias),
                                  UeFloorToInt(CornerHashScale * corner[1] + CornerHashBias),
                                  UeFloorToInt(CornerHashScale * corner[2] + CornerHashBias)};
        uint32 rand[Axes] = {};
        Rand3DPcg16(cell, rand);

        float gradients[Axes][Axes] = {};
        float grad[Axes] = {};
        for (int32 row = 0; row < Axes; ++row) {
            SimplexGvec(rand[row], gradients[row]);
            grad[row] = Dot(gradients[row], rel);
        }

        const float squared = Dot(rel, rel);
        const float s = UeClamp(squared + squared, 0.0f, 1.0f);
        const float value = SmoothScale * (1.0f + s * (-3.0f + s * (3.0f - s)));
        const float derivative = SmoothScale * (-12.0f + s * (24.0f - s * 12.0f));
        for (int32 row = 0; row < Axes; ++row) {
            const float scaled = derivative * grad[row];
            for (int32 axis = 0; axis < Axes; ++axis) {
                jacobian[row][axis] += value * gradients[row][axis] + scaled * rel[axis];
            }

            jacobian[row][Axes] += value * grad[row];
        }
    }
}

void PlumeCurlNoise(const float (&v)[PlumeSimplexAxes], float (&value)[PlumeSimplexAxes]) noexcept {
    float jacobian[3][4] = {};
    PlumeJacobianSimplex(v, jacobian);
    value[0] = jacobian[1][2] - jacobian[2][1];
    value[1] = jacobian[2][0] - jacobian[0][2];
    value[2] = jacobian[0][1] - jacobian[1][0];
}

} // namespace rocks::detail
