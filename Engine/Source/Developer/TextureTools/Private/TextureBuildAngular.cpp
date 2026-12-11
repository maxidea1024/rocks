#include "TextureBuildSteps.h"
#include "TextureUeMath.h"

#include <math.h>

// 텍스처 빌드의 Angular mip 필터(TextureCube)다(Docs/Design/AssetSystem 12.18 TP6 — UE 5.8
// TextureCompressorModule.cpp 2193–2654와 UnrealMath.cpp SphereConeIntersection 2153–2181을 같은
// 식·정밀도·연산 순서로 옮겼다).
namespace rocks::texture_build_detail {

namespace build_angular {

namespace {

// 큐브 면 수와 면 안 방향 계산 상수다(UE ComputeSSCubeDirectionAtTexelCenter·FTexelProcessor).
constexpr uint32 CubeFaces = 6;
// UE TVector::Normalize 기본 허용치 UE_SMALL_NUMBER(float — double로 넓혀 비교).
constexpr float NormalizeTolerance = 1.e-8f;
// UE FTexelProcessor: DirDot 상한, √(2² + 2²).
constexpr float MaxDirDot = 0.9999f;
constexpr float Sqrt8 = 2.8284271f;
// UE GenerateAngularFilteredMips: GDiffuseConvolveMipLevel(GlobalRenderResources.cpp 509), 원뿔
// 각 하한, 품질 편향, 넓이 1인 구 반지름(0.5·√(1/π)).
constexpr uint32 DiffuseConvolveMipLevel = 4;
constexpr float MinConeAngle = 0.002f;
constexpr float QualityBias = 3.0f;
constexpr float SphereRadius = 0.28209478f;
// UE PI(float)와 PI / 2.0f.
constexpr float Pi = 3.1415926535897932f;
constexpr float HalfPi = Pi / 2.0f;
// 사슬 mip 수 상한(32비트 한 변 — 1 << 31)이다.
constexpr uint32 MaxAngularMips = 32;
// Angular texel 하나는 원본 여러 texel을 읽는다 — 행 batch 계획에 쓰는 texel당 비용 배수다(결과와
// 무관).
constexpr uint64 AngularTexelCost = 64;
// 위도·경도 변환의 texel당 비용 배수(결정적 atan2·acos와 bilinear 네 texel — 결과와 무관)와 UE
// ComputeLongLatCubemapExtents의 최소 면 크기다.
constexpr uint64 LongLatTexelCost = 16;
constexpr uint32 LongLatMinExtent = 32;

// UE FVector(double)다.
struct Direction {
    double x;
    double y;
    double z;
};

// UE FVector | FVector(X·X + Y·Y + Z·Z 순서).
double Dot(const Direction& a, const Direction& b) noexcept {
    return a.x * b.x + a.y * b.y + a.z * b.z;
}

// UE TVector::Normalize(UE_SMALL_NUMBER) — 제곱합 > 허용치면 × 1/√(SSE InvSqrt(double) = 정확한
// 1/sqrt).
void Normalize(Direction& d) noexcept {
    const double squareSum = d.x * d.x + d.y * d.y + d.z * d.z;
    if (squareSum > static_cast<double>(NormalizeTolerance)) {
        const double scale = 1.0 / sqrt(squareSum);
        d.x *= scale;
        d.y *= scale;
        d.z *= scale;
    }
}

// UE ComputeSSCubeDirectionAtTexelCenter: float로 ((x + 0.5) · inv · 2 − 1)을 만든 뒤 정규화.
Direction SideDirection(uint32 x, uint32 y, float invExtent) noexcept {
    Direction d{static_cast<double>((static_cast<float>(x) + 0.5f) * invExtent * 2.0f - 1.0f),
                static_cast<double>((static_cast<float>(y) + 0.5f) * invExtent * 2.0f - 1.0f), 1.0};
    Normalize(d);
    return d;
}

// UE TransformSideToWorldSpace(면 성분 교환 뒤 Y·Z 교환).
Direction SideToWorld(uint32 face, const Direction& d) noexcept {
    const double x = d.x;
    const double y = d.y;
    const double z = d.z;
    Direction r{};
    switch (face) {
    case 0:
        r = {+z, -y, -x};
        break;
    case 1:
        r = {-z, -y, +x};
        break;
    case 2:
        r = {+x, +z, +y};
        break;
    case 3:
        r = {+x, -z, -y};
        break;
    case 4:
        r = {+x, -y, +z};
        break;
    default:
        r = {-x, -y, -z};
        break;
    }

    return {r.x, r.z, r.y};
}

// UE TransformWorldToSideSpace(Y·Z 교환을 되돌린 뒤 면 성분 교환).
Direction WorldToSide(uint32 face, const Direction& d) noexcept {
    const double x = d.x;
    const double y = d.z;
    const double z = d.y;
    switch (face) {
    case 0:
        return {-z, -y, +x};
    case 1:
        return {+z, -y, -x};
    case 2:
        return {+x, +z, +y};
    case 3:
        return {+x, -z, -y};
    case 4:
        return {+x, -y, +z};
    default:
        return {-x, -y, -z};
    }
}

// UE FMath::SphereConeIntersection(원뿔 끝은 원점 — double 벡터, float 제곱).
bool SphereConeIntersection(const Direction& center, float radius, const Direction& axis,
                            float coneSin, float coneCos) noexcept {
    const double scale = static_cast<double>(-radius / coneSin);
    const Direction u{axis.x * scale, axis.y * scale, axis.z * scale};
    const Direction d{center.x - u.x, center.y - u.y, center.z - u.z};
    double dsqr = Dot(d, d);
    double e = Dot(axis, d);
    if (e > 0 && e * e >= dsqr * static_cast<double>(coneCos * coneCos)) {
        dsqr = Dot(center, center);
        const Direction negated{-axis.x, -axis.y, -axis.z};
        e = Dot(negated, center);
        if (e > 0 && e * e >= dsqr * static_cast<double>(coneSin * coneSin)) {
            return dsqr <= static_cast<double>(radius * radius);
        }

        return true;
    }

    return false;
}

// mip 하나에서 원뿔 각으로 정해지는 값이다(UE FTexelProcessor 생성자 — 면·texel과 무관해 한 번만
// 계산한다).
struct Cone {
    float sine;
    float cosine;
    float dirDot;
    float invOneMinusDot;
};

Cone ConeFor(float angle) noexcept {
    Cone cone{};
    cone.sine = UeSinFloat(angle);
    cone.cosine = UeCosFloat(angle);
    cone.dirDot = UeMinFloat(UeCosFloat(angle), MaxDirDot);
    cone.invOneMinusDot = 1.0f / (1.0f - cone.dirDot);
    return cone;
}

// UE FTexelProcessor(원본 면 하나 — 넓이 보정은 UE가 계산만 하고 쓰지 않아 뺐다).
struct TexelProcessor {
    Direction axis;
    const Cone* cone;
    const float* side;
    uint32 extent;
    float positionScale;
    float radiusScale;
    float invExtent;
    float accumulated[Channels];
};

// UE TestIfRelevant: (x, y)에서 한 변 local인 사각형을 감싼 구가 원뿔과 만나는지다.
bool Relevant(const TexelProcessor& p, uint32 x, uint32 y, uint32 local) noexcept {
    const float half = static_cast<float>(local) * 0.5f;
    const float u = (static_cast<float>(x) + half) * p.positionScale - 1.0f;
    const float v = (static_cast<float>(y) + half) * p.positionScale - 1.0f;
    const float radius = p.radiusScale * static_cast<float>(local);
    const Direction center{static_cast<double>(u), static_cast<double>(v), 1.0};
    return SphereConeIntersection(center, radius, p.axis, p.cone->sine, p.cone->cosine);
}

// UE Process: 원뿔 안 texel을 smoothstep 가중으로 더한다(A는 가중 합).
void Process(TexelProcessor& p, uint32 x, uint32 y) noexcept {
    const float* in = p.side + (usize{x} + usize{y} * p.extent) * Channels;
    const Direction direction = SideDirection(x, y, p.invExtent);
    const float dot = static_cast<float>(Dot(p.axis, direction));
    if (dot > p.cone->dirDot) {
        float weight = 1.0f - (1.0f - dot) * p.cone->invOneMinusDot;
        weight = weight * weight * (3.0f - 2.0f * weight);
        p.accumulated[Red] += weight * in[Red];
        p.accumulated[Green] += weight * in[Green];
        p.accumulated[Blue] += weight * in[Blue];
        p.accumulated[Alpha] += weight;
    }
}

// UE TCubemapSideRasterizer: 사분 재귀(관련 없으면 가지치기). 한 변이 홀수면 UE처럼 남는 줄을 보지
// 않는다(2의 거듭제곱이 아닌 원본 mip). 깊이는 log2(한 변) 이하다.
void Rasterize(TexelProcessor& p, uint32 x, uint32 y, uint32 extent) noexcept {
    if (extent > 1) {
        if (!Relevant(p, x, y, extent)) {
            return;
        }

        extent /= 2;
        Rasterize(p, x, y, extent);
        Rasterize(p, x + extent, y, extent);
        Rasterize(p, x, y + extent, extent);
        Rasterize(p, x + extent, y + extent, extent);
    } else {
        Process(p, x, y);
    }
}

// UE IntegrateAngularArea: 면 0–5 결과를 면 순서로 더하고 A로 나눈다(역수 곱), A = 0.
void Integrate(const Level& source, const Direction& filterWorld, const Cone& cone,
               float* out) noexcept {
    float sum[Channels] = {0.0f, 0.0f, 0.0f, 0.0f};
    const uint32 extent = source.width;
    for (uint32 face = 0; face < CubeFaces; ++face) {
        TexelProcessor p{};
        p.axis = WorldToSide(face, filterWorld);
        p.cone = &cone;
        p.side = source.At(face, 0, 0, 0);
        p.extent = extent;
        p.positionScale = 2.0f / static_cast<float>(extent);
        p.invExtent = 1.0f / static_cast<float>(extent);
        p.radiusScale = Sqrt8 / static_cast<float>(extent);
        Rasterize(p, 0, 0, extent);
        for (uint32 channel = 0; channel < Channels; ++channel) {
            sum[channel] += p.accumulated[channel];
        }
    }

    if (sum[Alpha] != 0.0f) {
        const float inverse = 1.0f / sum[Alpha];
        sum[Red] *= inverse;
        sum[Green] *= inverse;
        sum[Blue] *= inverse;
    }

    out[Red] = sum[Red];
    out[Green] = sum[Green];
    out[Blue] = sum[Blue];
    out[Alpha] = 0.0f;
}

// 대상 mip 하나의 (면, 행) 작업이다.
struct AngularJob {
    const Level* source;
    Level* dest;
    const Cone* cone;
    float invExtent;
};

void AngularRows(void* context, uint64 begin, uint64 end) noexcept {
    const AngularJob& job = *static_cast<const AngularJob*>(context);
    const uint32 extent = job.dest->width;
    for (uint64 row = begin; row < end; ++row) {
        const uint32 face = static_cast<uint32>(row / extent);
        const uint32 y = static_cast<uint32>(row % extent);
        for (uint32 x = 0; x < extent; ++x) {
            const Direction world = SideToWorld(face, SideDirection(x, y, job.invExtent));
            Integrate(*job.source, world, *job.cone, job.dest->At(face, 0, y, x));
        }
    }
}

// value 이하의 가장 큰 2의 거듭제곱이다(UE 1U << FloorLog2(value) — value 0이면 1).
uint64 FloorPowerOfTwo(uint64 value) noexcept {
    uint64 power = 1;
    while (power <= value / 2) {
        power <<= 1;
    }

    return power;
}

// UE FImageViewLongLat::LookupFiltered(x ∈ [0, 가로], y ∈ [0, 세로] — UE는 열린 구간을
// checkSlow로만 본다): 정수 칸은 잘라 내림, X 다음 칸은 감싸고 Y 다음 칸은 자른다. 정수 칸이
// 가로·세로와 같아지는 경계(방향이 정확히 경도 끝·−Z 극)는 배열 밖을 읽지 않게 X는 0으로 감싸고 Y는
// 마지막 행으로 자른다. 보간은 UE Bilerp 순서(S0 = V00 + fx·(V10 − V00), S1 = V01 + fx·(V11 − V01),
// S0 + fy·(S1 − S0))다.
void LongLatLookup(const Level& source, float x, float y, float* out) noexcept {
    const uint32 width = source.width;
    const uint32 height = source.height;
    uint32 x0 = static_cast<uint32>(static_cast<int32>(x));
    uint32 y0 = static_cast<uint32>(static_cast<int32>(y));
    const float fracX = x - static_cast<float>(static_cast<int32>(x));
    const float fracY = y - static_cast<float>(static_cast<int32>(y));
    x0 = x0 >= width ? 0 : x0;
    y0 = y0 >= height ? height - 1 : y0;
    const uint32 x1 = x0 + 1 >= width ? 0 : x0 + 1;
    const uint32 y1 = y0 + 1 >= height ? height - 1 : y0 + 1;
    const float* v00 = source.At(0, 0, y0, x0);
    const float* v10 = source.At(0, 0, y0, x1);
    const float* v01 = source.At(0, 0, y1, x0);
    const float* v11 = source.At(0, 0, y1, x1);
    for (uint32 channel = 0; channel < Channels; ++channel) {
        const float s0 = v00[channel] + fracX * (v10[channel] - v00[channel]);
        const float s1 = v01[channel] + fracX * (v11[channel] - v01[channel]);
        out[channel] = s0 + fracY * (s1 - s0);
    }
}

// 위도·경도 변환의 (면, 행) 작업이다.
struct LongLatJob {
    const Level* source;
    Level* dest;
    float invExtent;
};

void LongLatRows(void* context, uint64 begin, uint64 end) noexcept {
    const LongLatJob& job = *static_cast<const LongLatJob*>(context);
    const uint32 extent = job.dest->width;
    // UE LookupLongLatDouble: double로 계산하고(π는 UE PI float 상수를 넓힌 값, 크기는 float로 바꾼
    // 뒤 넓힌 값) float로 저장한다.
    const double pi = static_cast<double>(Pi);
    const double width = static_cast<double>(static_cast<float>(job.source->width));
    const double height = static_cast<double>(static_cast<float>(job.source->height));
    for (uint64 row = begin; row < end; ++row) {
        const uint32 face = static_cast<uint32>(row / extent);
        const uint32 y = static_cast<uint32>(row % extent);
        for (uint32 x = 0; x < extent; ++x) {
            const Direction world = SideToWorld(face, SideDirection(x, y, job.invExtent));
            // 정규화 반올림이 |y|를 1 너머로 밀면 acos가 NaN이다(UE도 같은 NaN — 면 크기가 2의
            // 거듭제곱이라 texel 중심이 축 위에 오지 않아 실제로는 생기지 않는다). 칸 계산이 정의된
            // 값이도록 [−1, 1]로 자른다.
            const double up = world.y > 1.0 ? 1.0 : world.y < -1.0 ? -1.0 : world.y;
            const float lookupX = static_cast<float>(
                (1.0 + deterministic::Atan2(world.x, -world.z) / pi) / 2.0 * width);
            const float lookupY = static_cast<float>(deterministic::Acos(up) / pi * height);
            LongLatLookup(*job.source, lookupX, lookupY, job.dest->At(face, 0, y, x));
        }
    }
}

// UE GenerateAngularFilteredMips 평균 사슬: ((a + b) + c + d) × 0.25(FLinearColor 연산 순서).
Result<void> AverageHalf(Allocator& allocator, const Level& base, Level& out) noexcept {
    const uint32 extent = base.width >> 1 > 1 ? base.width >> 1 : 1;
    Level mip(allocator);
    if (auto allocated = mip.Allocate(extent, extent, 1, base.layers); !allocated) {
        return allocated;
    }

    for (uint32 face = 0; face < CubeFaces; ++face) {
        for (uint32 y = 0; y < extent; ++y) {
            for (uint32 x = 0; x < extent; ++x) {
                const float* a = base.At(face, 0, y * 2, x * 2);
                const float* b = base.At(face, 0, y * 2, x * 2 + 1);
                const float* c = base.At(face, 0, y * 2 + 1, x * 2);
                const float* d = base.At(face, 0, y * 2 + 1, x * 2 + 1);
                float* target = mip.At(face, 0, y, x);
                for (uint32 channel = 0; channel < Channels; ++channel) {
                    target[channel] = (a[channel] + b[channel] + c[channel] + d[channel]) * 0.25f;
                }
            }
        }
    }

    out = rocks::Move(mip);
    return Result<void>::Success();
}

} // namespace

float AngularConeAngle(uint32 mip, uint32 numMips) noexcept {
    // 분모 int − uint32는 부호 없는 감김이다(UE 그대로). 0이면(numMips = 4) UE의 NaN·Inf 경로가
    // Clamp에서 π/2가 되므로 그 값을 바로 쓴다. 범위 밖 numMips도 π/2다(시프트 정의 범위).
    if (numMips == DiffuseConvolveMipLevel || numMips == 0 || numMips > MaxAngularMips) {
        return HalfPi;
    }

    const uint32 baseExtent = 1u << (numMips - 1);
    const float normalized =
        static_cast<float>(mip) / static_cast<float>(numMips - DiffuseConvolveMipLevel);
    const float adjusted = normalized * static_cast<float>(numMips);
    const float width = static_cast<float>(baseExtent) * UePow(2.0f, -adjusted);
    const float texelSize = 1.0f / width;
    return UeClampFloat(HalfPi * texelSize, MinConeAngle, HalfPi);
}

uint32 AngularInputMip(float coneAngle, uint32 numMips) noexcept {
    const float segmentHeight = SphereRadius * (1.0f - UeCosFloat(coneAngle));
    const float area = 2.0f * Pi * SphereRadius * segmentHeight;
    const float floatInputMip =
        0.5f * UeLog2Float(area) + static_cast<float>(numMips) - QualityBias;
    const int32 truncated = static_cast<int32>(floatInputMip);
    const int32 last = static_cast<int32>(numMips) - 1;
    return static_cast<uint32>(truncated < 0 ? 0 : truncated > last ? last : truncated);
}

Result<void> GenerateAngularMips(Allocator& allocator, Array<Level>& chain, uint32 numMips,
                                 const TextureBuildExecution& execution) noexcept {
    if (chain.IsEmpty() || numMips == 0 || chain.Size() > numMips) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // mip k는 한 변 max(1, mip 0 >> k)인 면 6장이고, numMips는 mip 0 사슬 길이(floor(log2) + 1)
    // 이하다(평균 사슬이 1×1을 다시 줄이지 않게).
    const uint32 top = chain[0].width;
    uint32 chainLength = 1;
    for (uint32 extent = top; extent > 1; extent >>= 1) {
        ++chainLength;
    }

    if (top == 0 || numMips > chainLength) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    for (usize mip = 0; mip < chain.Size(); ++mip) {
        const Level& level = chain[mip];
        const uint32 extent = top >> mip > 1 ? top >> mip : 1;
        if (level.width != extent || level.height != extent || level.depth != 1 ||
            level.layers != CubeFaces) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    }

    // 원본 사슬: 받은 mip 뒤 모자란 mip을 2×2 평균으로 늘린다.
    Array<Level> sources = rocks::Move(chain);
    chain = Array<Level>(allocator);
    if (auto reserved = sources.TryReserve(numMips); !reserved) {
        return reserved;
    }

    for (uint32 mip = static_cast<uint32>(sources.Size()); mip < numMips; ++mip) {
        Level half(allocator);
        if (auto averaged = AverageHalf(allocator, sources[mip - 1], half); !averaged) {
            return averaged;
        }

        (void)sources.TryPushBack(rocks::Move(half));
    }

    if (auto reserved = chain.TryReserve(numMips); !reserved) {
        return reserved;
    }

    // 출력 크기는 1 << (numMips − 1)부터 반씩이다(UE — 2의 거듭제곱으로 내림).
    uint32 extent = 1u << (numMips - 1);
    for (uint32 mip = 0; mip < numMips; ++mip) {
        const float angle = AngularConeAngle(mip, numMips);
        const Cone cone = ConeFor(angle);
        const uint32 input = AngularInputMip(angle, numMips);
        Level dest(allocator);
        if (auto allocated = dest.Allocate(extent, extent, 1, CubeFaces); !allocated) {
            return allocated;
        }

        AngularJob job{&sources[input], &dest, &cone, 1.0f / static_cast<float>(extent)};
        const build_mips::RowPlan plan =
            build_mips::PlanRows(uint64{CubeFaces} * extent, uint64{extent} * AngularTexelCost);
        if (auto ran = build_mips::RunRows(execution, plan, &job, &AngularRows); !ran) {
            return ran;
        }

        (void)chain.TryPushBack(rocks::Move(dest));
        extent = extent >> 1 > 1 ? extent >> 1 : 1;
    }

    return Result<void>::Success();
}

uint32 LongLatCubeExtent(uint32 sizeX, uint64 maximum) noexcept {
    const uint64 limit = maximum == 0 ? NumericLimits<uint32>::Max() : maximum;
    const uint64 extent = FloorPowerOfTwo(sizeX / 2);
    if (extent <= LongLatMinExtent || limit <= LongLatMinExtent) {
        return LongLatMinExtent;
    }

    return static_cast<uint32>(extent > limit ? FloorPowerOfTwo(limit) : extent);
}

Result<void> LongLatToCube(Allocator& allocator, const Level& source, uint32 extent, Level& out,
                           const TextureBuildExecution& execution) noexcept {
    if (source.width == 0 || source.height == 0 || source.depth != 1 || source.layers != 1 ||
        extent == 0) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    Level dest(allocator);
    if (auto allocated = dest.Allocate(extent, extent, 1, CubeFaces); !allocated) {
        return allocated;
    }

    LongLatJob job{&source, &dest, 1.0f / static_cast<float>(extent)};
    const build_mips::RowPlan plan =
        build_mips::PlanRows(uint64{CubeFaces} * extent, uint64{extent} * LongLatTexelCost);
    if (auto ran = build_mips::RunRows(execution, plan, &job, &LongLatRows); !ran) {
        return ran;
    }

    out = rocks::Move(dest);
    return Result<void>::Success();
}

} // namespace build_angular

} // namespace rocks::texture_build_detail
