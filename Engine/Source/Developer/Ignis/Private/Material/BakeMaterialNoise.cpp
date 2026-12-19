#include "BakeMaterialNoise.h"

#include "BakeMaterialDoubleMath.h"

// Noise ALU 함수와 진입 함수다(Docs/Design/Ignis 14.9.2절 "라이브러리"). 함수마다 원문
// MaterialNoise.rsh 줄을 적는다. HLSL 리터럴 상수 식(1.0 / 6.0 등)은 컴파일러가 접어 float 한 번
// 반올림이고, 변수가 든 식은 왼쪽부터 float로 계산한다.
namespace rocks::bake_material_noise {

namespace {

using bake_material::EvalAbs;
using bake_material::EvalLerp;
using bake_material::EvalMax;
using bake_material::EvalMin;
using bake_material::EvalSaturate;

// :15–24 상수다.
constexpr float BbsPrime = 4093.0f;
constexpr uint32 GradientMaskX = 0x8000u;
constexpr uint32 GradientMaskY = 0x4000u;
constexpr uint32 GradientMaskZ = 0x2000u;
constexpr float GradientScaleX = 1.0f / 0x4000;
constexpr float GradientScaleY = 1.0f / 0x2000;
constexpr float GradientScaleZ = 1.0f / 0x1000;
constexpr float PrimeX = 19.0f;
constexpr float PrimeY = 47.0f;
constexpr float PrimeZ = 101.0f;
constexpr float VoronoiOffset = 467.0f;
constexpr float SimplexScale = static_cast<float>(1024.0 / 375.0);

// :146–156 Voronoi 흔들림 크기다.
constexpr float VoronoiJitterLow = 0.2588f;
constexpr float VoronoiJitterMedium = 0.3090f;
constexpr float VoronoiStartDistance = 100.0f;
// Rand3DPcg16 결과의 최대값(0xffff)이다.
constexpr float Pcg16Max = 65535.0f;

// :27–38 UE Rand3DPCG16.
struct NoiseUInt3 {
    uint32 x = 0;
    uint32 y = 0;
    uint32 z = 0;
};

NoiseUInt3 Rand3DPcg16(int32 px, int32 py, int32 pz) noexcept {
    constexpr uint32 Multiplier = 1664525u;
    constexpr uint32 Increment = 1013904223u;
    constexpr uint32 Shift = 16;
    uint32 x = static_cast<uint32>(px) * Multiplier + Increment;
    uint32 y = static_cast<uint32>(py) * Multiplier + Increment;
    uint32 z = static_cast<uint32>(pz) * Multiplier + Increment;
    x += y * z;
    y += z * x;
    z += x * y;
    x += y * z;
    y += z * x;
    z += x * y;
    return {x >> Shift, y >> Shift, z >> Shift};
}

NoiseUInt3 Rand3DPcg16(NoiseFloat3 p) noexcept {
    return Rand3DPcg16(ToInt(p.x), ToInt(p.y), ToInt(p.z));
}

NoiseFloat3 ToFloat(NoiseUInt3 v) noexcept {
    return {static_cast<float>(v.x), static_cast<float>(v.y), static_cast<float>(v.z)};
}

// float3(rand.xxx & mask) * scale − 1(:65·:276–278).
NoiseFloat3 GradientDirection(uint32 rand) noexcept {
    const NoiseFloat3 masked = {static_cast<float>(rand & GradientMaskX),
                                static_cast<float>(rand & GradientMaskY),
                                static_cast<float>(rand & GradientMaskZ)};
    return masked * NoiseFloat3{GradientScaleX, GradientScaleY, GradientScaleZ} - 1.0f;
}

// :41–47 UE RandBBSfloat.
float RandBbs(float seed) noexcept {
    float s = bake_material::EvalFrac(seed / BbsPrime);
    s = bake_material::EvalFrac(s * s * BbsPrime);
    s = bake_material::EvalFrac(s * s * BbsPrime);
    return s;
}

// :50–53 UE NoiseTileWrap.
NoiseFloat3 TileWrap(NoiseFloat3 v, bool tiling, float repeatSize) noexcept {
    return tiling ? Frac(v / repeatSize) * repeatSize : v;
}

// :56–59 UE PerlinRamp(w 성분은 결과에 쓰지 않는다).
float PerlinRamp(float t) noexcept {
    return t * t * t * (t * (t * 6.0f - 15.0f) + 10.0f);
}

NoiseFloat3 PerlinRamp(NoiseFloat3 t) noexcept {
    return {PerlinRamp(t.x), PerlinRamp(t.y), PerlinRamp(t.z)};
}

// :62–67 UE MGradient의 기여(w)다.
float GradientContribution(int32 seed, NoiseFloat3 offset) noexcept {
    const uint32 rand = Rand3DPcg16(seed, 0, 0).x;
    return Dot(GradientDirection(rand), offset);
}

// :70–100 UE NoiseSeeds. 순서는 000·100·010·110·001·101·011·111이다.
constexpr uint32 CornerCount = 8;

NoiseFloat3 CornerOffset(uint32 corner) noexcept {
    return {static_cast<float>(corner & 1u), static_cast<float>((corner >> 1) & 1u),
            static_cast<float>((corner >> 2) & 1u)};
}

NoiseFloat3 Seeds(NoiseFloat3 v, bool tiling, float repeatSize,
                  float (&seeds)[CornerCount]) noexcept {
    const NoiseFloat3 fv = Frac(v);
    const NoiseFloat3 iv = Floor(v);
    const NoiseFloat3 primes = {PrimeX, PrimeY, PrimeZ};
    if (tiling) {
        for (uint32 corner = 0; corner < CornerCount; ++corner) {
            seeds[corner] = Dot(primes, TileWrap(iv + CornerOffset(corner), true, repeatSize));
        }
    } else {
        seeds[0] = Dot(iv, primes);
        seeds[1] = seeds[0] + PrimeX;
        seeds[2] = seeds[0] + PrimeY;
        seeds[3] = seeds[1] + PrimeY;
        seeds[4] = seeds[0] + PrimeZ;
        seeds[5] = seeds[1] + PrimeZ;
        seeds[6] = seeds[2] + PrimeZ;
        seeds[7] = seeds[3] + PrimeZ;
    }

    return fv;
}

// 여덟 꼭짓점 값의 삼중 lerp다(:117–119 — x, y, z 순서).
float Trilinear(const float (&values)[CornerCount], NoiseFloat3 weights) noexcept {
    const float i = EvalLerp(EvalLerp(values[0], values[1], weights.x),
                             EvalLerp(values[2], values[3], weights.x), weights.y);
    const float j = EvalLerp(EvalLerp(values[4], values[5], weights.x),
                             EvalLerp(values[6], values[7], weights.x), weights.y);
    return EvalLerp(i, j, weights.z);
}

// :103–120 UE GradientNoise3D_ALU.
float Gradient3D(NoiseFloat3 v, bool tiling, float repeatSize) noexcept {
    float seeds[CornerCount];
    const NoiseFloat3 fv = Seeds(v, tiling, repeatSize, seeds);
    float values[CornerCount];
    for (uint32 corner = 0; corner < CornerCount; ++corner) {
        values[corner] = GradientContribution(ToInt(seeds[corner]), fv - CornerOffset(corner));
    }

    return Trilinear(values, PerlinRamp(fv));
}

// :123–140 UE ValueNoise3D_ALU.
float Value3D(NoiseFloat3 v, bool tiling, float repeatSize) noexcept {
    float seeds[CornerCount];
    const NoiseFloat3 fv = Seeds(v, tiling, repeatSize, seeds);
    float values[CornerCount];
    for (uint32 corner = 0; corner < CornerCount; ++corner) {
        values[corner] = RandBbs(seeds[corner]) * 2.0f - 1.0f;
    }

    return Trilinear(values, PerlinRamp(fv));
}

// :143–157 UE VoronoiCornerSample.
NoiseFloat3 VoronoiCorner(NoiseFloat3 position, int32 quality) noexcept {
    const NoiseFloat3 noise = ToFloat(Rand3DPcg16(position)) / Pcg16Max - 0.5f;
    if (quality <= 2) {
        return Normalize(noise) * VoronoiJitterLow;
    }

    if (quality == 3) {
        return Normalize(noise) * VoronoiJitterMedium;
    }

    return noise;
}

// :160–169 UE VoronoiCompare.
NoiseFloat4 VoronoiCompare(NoiseFloat4 minimum, NoiseFloat3 candidate, NoiseFloat3 offset,
                           bool distanceOnly) noexcept {
    if (distanceOnly) {
        return {0.0f, 0.0f, 0.0f, EvalMin(minimum.w, Dot(offset, offset))};
    }

    const float distance = Dot(offset, offset);
    return distance > minimum.w ? minimum
                                : NoiseFloat4{candidate.x, candidate.y, candidate.z, distance};
}

// 칸 하나의 후보를 견준다(:186–187 등 — p = offset + 흔들림, 후보 cell + p, 거리 frac − p).
NoiseFloat4 VoronoiVisit(NoiseFloat4 minimum, NoiseFloat3 cell, NoiseFloat3 fraction,
                         NoiseFloat3 offset, float seedOffset, int32 quality, bool tiling,
                         float repeatSize, bool distanceOnly) noexcept {
    NoiseFloat3 seed = TileWrap(cell + offset, tiling, repeatSize);
    if (seedOffset != 0.0f) {
        seed = seed + seedOffset;
    }

    const NoiseFloat3 p = offset + VoronoiCorner(seed, quality);
    return VoronoiCompare(minimum, cell + p, fraction - p, distanceOnly);
}

// :172–232 UE VoronoiNoise3D_ALU.
NoiseFloat4 Voronoi3D(NoiseFloat3 v, int32 quality, bool tiling, float repeatSize,
                      bool distanceOnly) noexcept {
    const NoiseFloat3 fv = Frac(v);
    const NoiseFloat3 fv2 = Frac(v + 0.5f);
    const NoiseFloat3 iv = Floor(v);
    const NoiseFloat3 iv2 = Floor(v + 0.5f);
    NoiseFloat4 minimum = {0.0f, 0.0f, 0.0f, VoronoiStartDistance};
    constexpr int32 WideLow = -1;
    constexpr int32 WideHigh = 1;
    if (quality == 3) {
        for (int32 x = WideLow; x <= WideHigh; ++x) {
            for (int32 y = WideLow; y <= WideHigh; ++y) {
                for (int32 z = WideLow; z <= WideHigh; ++z) {
                    const NoiseFloat3 offset = {static_cast<float>(x), static_cast<float>(y),
                                                static_cast<float>(z)};
                    minimum = VoronoiVisit(minimum, iv2, fv2, offset, 0.0f, quality, tiling,
                                           repeatSize, distanceOnly);
                }
            }
        }
    } else {
        for (int32 x = 0; x <= 1; ++x) {
            for (int32 y = 0; y <= 1; ++y) {
                for (int32 z = 0; z <= 1; ++z) {
                    const NoiseFloat3 offset = {static_cast<float>(x), static_cast<float>(y),
                                                static_cast<float>(z)};
                    minimum = VoronoiVisit(minimum, iv, fv, offset, 0.0f, quality, tiling,
                                           repeatSize, distanceOnly);
                    if (quality == 2) {
                        minimum = VoronoiVisit(minimum, iv2, fv2, offset, VoronoiOffset, quality,
                                               tiling, repeatSize, distanceOnly);
                    }
                }
            }
        }
    }

    if (quality >= 4) {
        // x는 −1과 2(:214 — offset.x += 3), 세 회전(xyz·yzx·zxy)이다.
        constexpr int32 FarLow = -1;
        constexpr int32 FarStep = 3;
        constexpr int32 FarHigh = 2;
        for (int32 x = FarLow; x <= FarHigh; x += FarStep) {
            for (int32 y = 0; y <= 1; ++y) {
                for (int32 z = 0; z <= 1; ++z) {
                    const NoiseFloat3 offset = {static_cast<float>(x), static_cast<float>(y),
                                                static_cast<float>(z)};
                    const NoiseFloat3 rotations[] = {
                        offset, {offset.y, offset.z, offset.x}, {offset.z, offset.x, offset.y}};
                    for (const NoiseFloat3& rotated : rotations) {
                        minimum = VoronoiVisit(minimum, iv, fv, rotated, 0.0f, quality, tiling,
                                               repeatSize, distanceOnly);
                    }
                }
            }
        }
    }

    return {minimum.x, minimum.y, minimum.z, platform::PlatformMath::Sqrt(minimum.w)};
}

constexpr uint32 SimplexCornerCount = 4;

// simplex 사면체 꼭짓점 넷이다(:235–243 UE SimplexCorners).
struct SimplexCorners {
    NoiseFloat3 corners[SimplexCornerCount];
};

constexpr float SimplexSkewDivisor = 3.0f;
constexpr float SimplexUnskewDivisor = 6.0f;
constexpr float SimplexSixth = static_cast<float>(1.0 / 6.0);
constexpr float SimplexThird = static_cast<float>(1.0 / 3.0);
constexpr float SimplexHalf = 0.5f;

// HLSL step(edge, x) = x < edge ? 0 : 1.
float Step(float edge, float x) noexcept {
    return x < edge ? 0.0f : 1.0f;
}

SimplexCorners MakeSimplexCorners(NoiseFloat3 v) noexcept {
    const NoiseFloat3 tet =
        Floor(v + v.x / SimplexSkewDivisor + v.y / SimplexSkewDivisor + v.z / SimplexSkewDivisor);
    const NoiseFloat3 base = tet - tet.x / SimplexUnskewDivisor - tet.y / SimplexUnskewDivisor -
                             tet.z / SimplexUnskewDivisor;
    const NoiseFloat3 f = v - base;
    const NoiseFloat3 g = {Step(f.y, f.x), Step(f.z, f.y), Step(f.x, f.z)};
    const NoiseFloat3 h = NoiseFloat3{1.0f, 1.0f, 1.0f} - NoiseFloat3{g.z, g.x, g.y};
    const NoiseFloat3 a1 =
        NoiseFloat3{EvalMin(g.x, h.x), EvalMin(g.y, h.y), EvalMin(g.z, h.z)} - SimplexSixth;
    const NoiseFloat3 a2 =
        NoiseFloat3{EvalMax(g.x, h.x), EvalMax(g.y, h.y), EvalMax(g.z, h.z)} - SimplexThird;
    return {{base, base + a1, base + a2, base + SimplexHalf}};
}

// :246–251 UE SimplexSmooth. 상수 곱(−3·3 × 크기)은 컴파일러가 접은 float 값이다.
NoiseFloat4 SimplexSmooth(const NoiseFloat3 (&f)[SimplexCornerCount]) noexcept {
    constexpr float Constant1 = SimplexScale;
    constexpr float ConstantMinus3 = -3.0f * SimplexScale;
    constexpr float Constant3 = 3.0f * SimplexScale;
    float result[SimplexCornerCount];
    for (uint32 corner = 0; corner < SimplexCornerCount; ++corner) {
        const float s = EvalSaturate(2.0f * Dot(f[corner], f[corner]));
        result[corner] = Constant1 + s * (ConstantMinus3 + s * (Constant3 - s * SimplexScale));
    }

    return {result[0], result[1], result[2], result[3]};
}

// :254–263 UE SimplexDSmooth. 행 r은 s × (f[0][r], f[1][r], f[2][r], f[3][r])다. s × 12 × 크기는
// 왼쪽부터 곱한다(변수가 앞이라 접지 않는다).
void SimplexDSmooth(const NoiseFloat3 (&f)[SimplexCornerCount], NoiseFloat4 (&rows)[3]) noexcept {
    constexpr float ConstantMinus12 = -12.0f * SimplexScale;
    constexpr float Constant24 = 24.0f * SimplexScale;
    constexpr float Twelve = 12.0f;
    float s[SimplexCornerCount];
    for (uint32 corner = 0; corner < SimplexCornerCount; ++corner) {
        const float raw = EvalSaturate(2.0f * Dot(f[corner], f[corner]));
        s[corner] = ConstantMinus12 + raw * (Constant24 - raw * Twelve * SimplexScale);
    }

    rows[0] = {s[0] * f[0].x, s[1] * f[1].x, s[2] * f[2].x, s[3] * f[3].x};
    rows[1] = {s[0] * f[0].y, s[1] * f[1].y, s[2] * f[2].y, s[3] * f[3].y};
    rows[2] = {s[0] * f[0].z, s[1] * f[1].z, s[2] * f[2].z, s[3] * f[3].z};
}

// mul(float4 행 벡터, float4x3) — 결과 원소마다 첫 곱 뒤 곱·더하기를 차례로(lowerHLMulIntrinsic).
NoiseFloat3 MultiplyRow(NoiseFloat4 v, const NoiseFloat3 (&m)[SimplexCornerCount]) noexcept {
    const float weights[] = {v.x, v.y, v.z, v.w};
    float x = weights[0] * m[0].x;
    float y = weights[0] * m[0].y;
    float z = weights[0] * m[0].z;
    for (uint32 row = 1; row < SimplexCornerCount; ++row) {
        x = weights[row] * m[row].x + x;
        y = weights[row] * m[row].y + y;
        z = weights[row] * m[row].z + z;
    }

    return {x, y, z};
}

// mul(float3x4, float4 열 벡터) — 행마다 첫 곱 뒤 곱·더하기를 차례로.
NoiseFloat3 MultiplyColumn(const NoiseFloat4 (&m)[3], NoiseFloat4 v) noexcept {
    const auto row = [&v](NoiseFloat4 r) noexcept {
        float sum = r.x * v.x;
        sum = r.y * v.y + sum;
        sum = r.z * v.z + sum;
        return r.w * v.w + sum;
    };

    return {row(m[0]), row(m[1]), row(m[2])};
}

// :266–291 UE JacobianSimplex_ALU. 행 i의 w가 벡터 noise 성분 i, xyz가 그 미분이다.
void JacobianSimplex(NoiseFloat3 v, bool tiling, float repeatSize,
                     NoiseFloat4 (&jacobian)[3]) noexcept {
    const SimplexCorners t = MakeSimplexCorners(v);
    NoiseFloat3 fv[SimplexCornerCount];
    NoiseFloat3 gradients[3][SimplexCornerCount];
    float contributions[3][SimplexCornerCount];
    for (uint32 corner = 0; corner < SimplexCornerCount; ++corner) {
        fv[corner] = v - t.corners[corner];
        const NoiseUInt3 rand =
            Rand3DPcg16(Floor(TileWrap(6.0f * t.corners[corner] + 0.5f, tiling, repeatSize)));
        gradients[0][corner] = GradientDirection(rand.x);
        gradients[1][corner] = GradientDirection(rand.y);
        gradients[2][corner] = GradientDirection(rand.z);
        for (uint32 axis = 0; axis < 3; ++axis) {
            contributions[axis][corner] = Dot(gradients[axis][corner], fv[corner]);
        }
    }

    const NoiseFloat4 sv = SimplexSmooth(fv);
    NoiseFloat4 ds[3];
    SimplexDSmooth(fv, ds);
    for (uint32 axis = 0; axis < 3; ++axis) {
        const NoiseFloat4 grad = {contributions[axis][0], contributions[axis][1],
                                  contributions[axis][2], contributions[axis][3]};
        const NoiseFloat3 derivative = MultiplyRow(sv, gradients[axis]) + MultiplyColumn(ds, grad);
        jacobian[axis] = {derivative.x, derivative.y, derivative.z, Dot(sv, grad)};
    }
}

// :446–467 함수 선택(UE Noise3D_Multiplexer). LUT 함수는 RenderBase 표를 표본한다(14.9.2절).
float Noise3D(int32 function, NoiseFloat3 position, int32 quality, bool tiling,
              float repeatSize) noexcept {
    switch (function) {
    case 0:
        return NoiseSimplexTex(position);
    case 1:
        return NoiseGradientTex(position, repeatSize);
    case 2:
        return NoisePerlinTex3D(position);
    case 3:
        return Gradient3D(position, tiling, repeatSize);
    case 4:
        return Value3D(position, tiling, repeatSize);
    case 5:
        return Voronoi3D(position, quality, tiling, repeatSize, true).w * 2.0f - 1.0f;
    default:
        return 0.0f;
    }
}

} // namespace

float BakeMaterialNoise(NoiseFloat3 position, float filterWidth,
                        const BakeMaterialNoiseSettings& settings) noexcept {
    position = position * settings.scale;
    filterWidth *= settings.scale;
    float repeatSize = settings.repeatSize;
    float result = 0.0f;
    float outScale = 1.0f;
    const float inverseLevelScale = 1.0f / settings.levelScale;
    for (uint32 level = 0; level < settings.levels; ++level) {
        outScale *= EvalSaturate(1.0f - filterWidth);
        const float noise =
            Noise3D(settings.function, position, settings.quality, settings.tiling, repeatSize);
        if (settings.turbulence) {
            result += EvalAbs(noise) * outScale;
        } else {
            result += noise * outScale;
        }

        position = position * settings.levelScale;
        repeatSize *= settings.levelScale;
        outScale *= inverseLevelScale;
        filterWidth *= settings.levelScale;
    }

    if (!settings.turbulence) {
        result = result * 0.5f + 0.5f;
    }

    return EvalLerp(settings.outputMin, settings.outputMax, result);
}

float BakeMaterialNoiseDouble(const material::MaterialDoubleParts (&position)[3], float filterWidth,
                              const BakeMaterialNoiseSettings& settings) noexcept {
    // :509–511 — LWCNormalizeTile 뒤 tile 안 오프셋.
    float local[3];
    for (uint32 component = 0; component < 3; ++component) {
        const material::MaterialDoubleParts& part = position[component];
        const float tile = bake_material::EvalFloor(
            part.tile + (part.offset * bake_material::EvalDoubleTileSizeRcp + 0.5f));
        local[component] = (part.tile - tile) * bake_material::EvalDoubleTileSize + part.offset;
    }

    return BakeMaterialNoise({local[0], local[1], local[2]}, filterWidth, settings);
}

NoiseFloat4 BakeMaterialVectorNoise(NoiseFloat3 position, int32 quality, int32 function,
                                    bool tiling, float tileSize) noexcept {
    NoiseFloat4 result = {0.0f, 0.0f, 0.0f, 1.0f};
    switch (function) {
    case 0: {
        const NoiseFloat3 cell =
            ToFloat(Rand3DPcg16(Floor(TileWrap(position, tiling, tileSize)))) / Pcg16Max;
        result.x = cell.x;
        result.y = cell.y;
        result.z = cell.z;
        break;
    }
    case 1:
    case 2:
    case 3: {
        NoiseFloat4 jacobian[3];
        JacobianSimplex(position, tiling, tileSize, jacobian);
        if (function == 1) {
            result.x = jacobian[0].w;
            result.y = jacobian[1].w;
            result.z = jacobian[2].w;
        } else if (function == 2) {
            result = jacobian[0];
        } else {
            // curl: (J[2][1] − J[1][2], J[0][2] − J[2][0], J[1][0] − J[0][1]).
            result.x = jacobian[2].y - jacobian[1].z;
            result.y = jacobian[0].z - jacobian[2].x;
            result.z = jacobian[1].x - jacobian[0].y;
        }

        break;
    }
    default:
        result = Voronoi3D(position, quality, tiling, tileSize, false);
        break;
    }

    return result;
}

} // namespace rocks::bake_material_noise
