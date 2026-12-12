#include <Renderer/RectLightLtc.h>

#include <Core/Math/Float16.h>
#include <Core/Math/MathUtility.h>
#include <Platform/Memory.h>

namespace rocks::render {
namespace {

#include "LtcGgxTable.h"

static_assert(sizeof(LtcGgxInverseMatrixData) / sizeof(float) ==
              usize{LtcTableSize} * LtcTableSize * LtcMatrixChannels);
static_assert(sizeof(LtcGgxAmplitudeData) / sizeof(float) ==
              usize{LtcTableSize} * LtcTableSize * LtcAmplitudeChannels);

// UE IntegrateEdge 근사 계수(RectLight.ush:192–214 — θ / (2π sin θ) 유리 근사)다.
constexpr double LtcEdgeNumerator0 = 0.8543985;
constexpr double LtcEdgeNumerator1 = 0.4965155;
constexpr double LtcEdgeNumerator2 = 0.0145206;
constexpr double LtcEdgeDenominator0 = 3.4175940;
constexpr double LtcEdgeDenominator1 = 4.1616724;
// UE F90 = saturate(50 × F0)(GetRectLTC_GGX)다.
constexpr double LtcF90Scale = 50.0;
// UE RectGGXApproxLTC의 N·V 편향(saturate(|N·V| + 1e-5))이다.
constexpr double LtcNoVBias = 1e-5;

// 반정밀로 저장한 텍셀 값이다(GPU가 읽는 값).
double StoredHalf(float value) noexcept {
    return static_cast<double>(Float16::FromFloat(value).ToFloat());
}

double LtcEdgeWeight(const Vec3d& L0, const Vec3d& L1) noexcept {
    const double c01 = Dot(L0, L1);
    const double absolute = math::Abs(c01);
    double w01 =
        (LtcEdgeNumerator0 + (LtcEdgeNumerator1 + LtcEdgeNumerator2 * absolute) * absolute) /
        (LtcEdgeDenominator0 + (LtcEdgeDenominator1 + absolute) * absolute);
    if (!(c01 > 0.0)) {
        w01 =
            0.5 / platform::PlatformMath::Sqrt(math::Max(1.0 - c01 * c01, RectLightSafeThreshold)) -
            w01;
    }

    return w01;
}

// UE SphereHorizonCosWrap(Hermite 근사)다.
double LtcSphereHorizonCosWrap(double NoL, double sinAlphaSqr) noexcept {
    const double sinAlpha = platform::PlatformMath::Sqrt(sinAlphaSqr);
    if (NoL < sinAlpha) {
        NoL = math::Max(NoL, -sinAlpha);
        NoL = (sinAlpha + NoL) * (sinAlpha + NoL) / (4.0 * sinAlpha);
    }

    return NoL;
}

Vec3d LtcNormalize(const Vec3d& value) noexcept {
    return value * (1.0 / platform::PlatformMath::Sqrt(Dot(value, value)));
}

} // namespace

Span<const float> LtcGgxInverseMatrixTable() noexcept {
    return Span<const float>(LtcGgxInverseMatrixData,
                             sizeof(LtcGgxInverseMatrixData) / sizeof(float));
}

Span<const float> LtcGgxAmplitudeTable() noexcept {
    return Span<const float>(LtcGgxAmplitudeData, sizeof(LtcGgxAmplitudeData) / sizeof(float));
}

graphics::SamplerDesc LtcTableSampler() noexcept {
    graphics::SamplerDesc sampler;
    sampler.filter = graphics::Filter::Bilinear;
    sampler.addressU = graphics::AddressMode::Clamp;
    sampler.addressV = graphics::AddressMode::Clamp;
    sampler.addressW = graphics::AddressMode::Clamp;
    return sampler;
}

bool BuildLtcTableTexels(Span<uint8> out) noexcept {
    const usize cells = usize{LtcTableSize} * LtcTableSize;
    if (out.Size() != cells * 2 * LtcMatrixChannels * sizeof(uint16)) {
        return false;
    }

    uint16 texel[LtcMatrixChannels] = {};
    for (usize cell = 0; cell < cells; ++cell) {
        for (uint32 channel = 0; channel < LtcMatrixChannels; ++channel) {
            texel[channel] =
                Float16::FromFloat(LtcGgxInverseMatrixData[cell * LtcMatrixChannels + channel])
                    .bits;
        }

        platform::MemoryCopy(out.Data() + cell * sizeof(texel), texel, sizeof(texel));
        for (uint32 channel = 0; channel < LtcMatrixChannels; ++channel) {
            texel[channel] =
                channel < LtcAmplitudeChannels
                    ? Float16::FromFloat(LtcGgxAmplitudeData[cell * LtcAmplitudeChannels + channel])
                          .bits
                    : uint16{0};
        }

        platform::MemoryCopy(out.Data() + (cells + cell) * sizeof(texel), texel, sizeof(texel));
    }

    return true;
}

LtcGgxSample SampleLtcGgx(double roughness, double noV) noexcept {
    // 텍셀 좌표 = UV × 64 − 0.5 = 값 × 63(칸 중심이 값 i/63)이다.
    const double size = static_cast<double>(LtcTableSize);
    const double u = math::Clamp(roughness, 0.0, 1.0) * (size - 1.0) / size + 0.5 / size;
    const double v =
        platform::PlatformMath::Sqrt(math::Max(0.0, 1.0 - noV)) * (size - 1.0) / size + 0.5 / size;
    const double x = math::Clamp(u * size - 0.5, 0.0, size - 1.0);
    const double y = math::Clamp(v * size - 0.5, 0.0, size - 1.0);
    const uint32 x0 = static_cast<uint32>(x);
    const uint32 y0 = static_cast<uint32>(y);
    const uint32 x1 = math::Min(x0 + 1, LtcTableSize - 1);
    const uint32 y1 = math::Min(y0 + 1, LtcTableSize - 1);
    const double fx = x - x0;
    const double fy = y - y0;
    const uint32 cells[4] = {x0 + y0 * LtcTableSize, x1 + y0 * LtcTableSize, x0 + y1 * LtcTableSize,
                             x1 + y1 * LtcTableSize};
    const double weights[4] = {(1.0 - fx) * (1.0 - fy), fx * (1.0 - fy), (1.0 - fx) * fy, fx * fy};
    LtcGgxSample sample;
    for (uint32 corner = 0; corner < 4; ++corner) {
        for (uint32 channel = 0; channel < LtcMatrixChannels; ++channel) {
            sample.matrix[channel] +=
                weights[corner] *
                StoredHalf(LtcGgxInverseMatrixData[cells[corner] * LtcMatrixChannels + channel]);
        }

        for (uint32 channel = 0; channel < LtcAmplitudeChannels; ++channel) {
            sample.amplitude[channel] +=
                weights[corner] *
                StoredHalf(LtcGgxAmplitudeData[cells[corner] * LtcAmplitudeChannels + channel]);
        }
    }

    return sample;
}

Vec3d EvaluateRectLtc(const LtcGgxSample& sample, const Vec3d& f0, const Vec3d& N, const Vec3d& V,
                      const RectLtcPolygon& rect, Vec3d* outMeanDirection) noexcept {
    if (rect.extent[0] == 0.0 || rect.extent[1] == 0.0) {
        return Vec3d();
    }

    // 접선 틀(T1 = V의 N 수직 성분 — UE RectApproxLTC)이다.
    const Vec3d T1 = LtcNormalize(V - N * Dot(N, V));
    const Vec3d T2 = Cross(N, T1);
    // 역행렬 행 (x, 0, z), (0, 1, 0), (y, 0, w) × 접선 틀(행 T1, T2, N)이다.
    const double x = sample.matrix[0];
    const double y = sample.matrix[1];
    const double z = sample.matrix[2];
    const double w = sample.matrix[3];
    const Vec3d rows[3] = {T1 * x + N * z, T2, T1 * y + N * w};
    const Vec3d& axisX = rect.axis[0];
    const Vec3d& axisY = rect.axis[1];
    const Vec3d corners[4] = {rect.origin - axisX * rect.extent[0] - axisY * rect.extent[1],
                              rect.origin + axisX * rect.extent[0] - axisY * rect.extent[1],
                              rect.origin + axisX * rect.extent[0] + axisY * rect.extent[1],
                              rect.origin - axisX * rect.extent[0] + axisY * rect.extent[1]};
    Vec3d L[4];
    for (uint32 index = 0; index < 4; ++index) {
        const Vec3d transformed(Dot(rows[0], corners[index]), Dot(rows[1], corners[index]),
                                Dot(rows[2], corners[index]));
        L[index] = LtcNormalize(transformed);
    }

    // UE PolygonIrradiance(모서리 적분 가중 외적 합 — 순서 0 → 1 → 2 → 3)다.
    const double w01 = LtcEdgeWeight(L[0], L[1]);
    const double w12 = LtcEdgeWeight(L[1], L[2]);
    const double w23 = LtcEdgeWeight(L[2], L[3]);
    const double w30 = LtcEdgeWeight(L[3], L[0]);
    const Vec3d irradiance =
        Cross(L[1], L[0] * -w01 + L[2] * w12) + Cross(L[3], L[0] * w30 + L[2] * -w23);
    const double lengthSqr = Dot(irradiance, irradiance);
    const double length = platform::PlatformMath::Sqrt(lengthSqr);
    double value = 0.0;
    if (length > 0.0) {
        const double NoL = LtcSphereHorizonCosWrap(irradiance.z / length, length);
        value = math::Max(length * NoL, 0.0);
        if (outMeanDirection != nullptr) {
            // InvLTC 행 (w, 0, −z), (0, 1, 0), (−y, 0, x) ÷ det, 그 뒤 접선 틀의 전치(UE
            // RectApproxLTC)다.
            const Vec3d mean = irradiance * (1.0 / length);
            const double determinant = x * w - y * z;
            const double ix = x / determinant;
            const double iy = y / determinant;
            const double iz = z / determinant;
            const double iw = w / determinant;
            const Vec3d inverse(iw * mean.x - iz * mean.z, mean.y, -iy * mean.x + ix * mean.z);
            *outMeanDirection = T1 * inverse.x + T2 * inverse.y + N * inverse.z;
        }
    }

    double scale[3] = {};
    for (uint32 channel = 0; channel < 3; ++channel) {
        const double f90 = math::Clamp(LtcF90Scale * f0[channel], 0.0, 1.0);
        scale[channel] =
            f90 * sample.amplitude[1] + (sample.amplitude[0] - sample.amplitude[1]) * f0[channel];
    }

    return Vec3d(scale[0], scale[1], scale[2]) * value;
}

double RectLtcNoV(const Vec3d& N, const Vec3d& V) noexcept {
    return math::Clamp(math::Abs(Dot(N, V)) + LtcNoVBias, 0.0, 1.0);
}

} // namespace rocks::render
