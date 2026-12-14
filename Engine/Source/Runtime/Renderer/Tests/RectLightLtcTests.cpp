#include <Core/Math/Float16.h>
#include <Core/Math/MathUtility.h>
#include <Platform/Memory.h>
#include <Platform/PlatformMath.h>
#include <Renderer/RectLightLtc.h>
#include <TestSupport/Test.h>

#include <stdio.h>

// RS9e2a GGX LTC 표 시험이다(Docs/Design/Renderer 32.14절). 표 크기·반정밀 텍셀·표본 규칙과, 사각형
// 반사(F = 1)의 LTC 근사를 같은 BRDF(D_GGX × Vis_SmithJointApprox × N·L)의 사각형 직접 수치 적분과
// 견준다.
using namespace rocks;

namespace rect_light_ltc_tests_file {

namespace {

// 직접 적분 격자(사각형 한 변)다.
constexpr uint32 ReferenceGrid = 400;
// LTC 근사 오차 상한이다: |LTC − 직접 적분| ≤ 상대 × 직접 적분 + 최대 비율 × 같은 (roughness,
// 시선)의 사각형 중 가장 밝은 직접 적분(꼬리의 작은 값은 상대 오차가 커도 화면에 작다 —
// 측정값, 32.14절 RS9e2a 기록).
constexpr double LtcRelativeErrorLimit = 0.10;
constexpr double LtcPeakErrorLimit = 0.02;

double GgxBrdfCos(const Vec3d& N, const Vec3d& V, const Vec3d& L, double roughness) noexcept {
    const double NoL = Dot(N, L);
    const double NoV = Dot(N, V);
    if (NoL <= 0.0 || NoV <= 0.0) {
        return 0.0;
    }

    const Vec3d H = (V + L) * (1.0 / platform::PlatformMath::Sqrt(Dot(V + L, V + L)));
    const double NoH = Dot(N, H);
    const double a2 = roughness * roughness * roughness * roughness;
    const double a = roughness * roughness;
    const double d = (NoH * a2 - NoH) * NoH + 1.0;
    const double distribution = a2 / (math::Pi<double> * d * d);
    const double visibility = 0.5 / (NoL * (NoV * (1.0 - a) + a) + NoV * (NoL * (1.0 - a) + a));
    return distribution * visibility * NoL;
}

// 사각형 위 F = 1 반사 적분(휘도 1)이다: ∫ f cos dω = ∫ f cos |cos θ_light| / r² dA.
double ReferenceRectSpecular(const Vec3d& N, const Vec3d& V, const render::RectLtcPolygon& rect,
                             double roughness) noexcept {
    const double cell = 4.0 * rect.extent[0] * rect.extent[1] /
                        (static_cast<double>(ReferenceGrid) * ReferenceGrid);
    double sum = 0.0;
    for (uint32 j = 0; j < ReferenceGrid; ++j) {
        for (uint32 i = 0; i < ReferenceGrid; ++i) {
            const double s = ((i + 0.5) / ReferenceGrid * 2.0 - 1.0) * rect.extent[0];
            const double t = ((j + 0.5) / ReferenceGrid * 2.0 - 1.0) * rect.extent[1];
            const Vec3d point = rect.origin + rect.axis[0] * s + rect.axis[1] * t;
            const double distanceSqr = Dot(point, point);
            const Vec3d L = point * (1.0 / platform::PlatformMath::Sqrt(distanceSqr));
            const double emitterCos = math::Abs(Dot(L, rect.axis[2]));
            sum += GgxBrdfCos(N, V, L, roughness) * emitterCos / distanceSqr * cell;
        }
    }

    return sum;
}

// 중심이 center이고 음영점을 마주보는(면 법선이 음영점에서 멀어지는 쪽) 사각형이다.
render::RectLtcPolygon FacingRect(const Vec3d& center, double halfWidth,
                                  double halfHeight) noexcept {
    render::RectLtcPolygon rect;
    rect.origin = center;
    rect.axis[2] = center * (1.0 / platform::PlatformMath::Sqrt(Dot(center, center)));
    const Vec3d up = math::Abs(rect.axis[2].y) < 0.9 ? Vec3d(0.0, 1.0, 0.0) : Vec3d(1.0, 0.0, 0.0);
    const Vec3d tangent = up - rect.axis[2] * Dot(up, rect.axis[2]);
    rect.axis[1] = tangent * (1.0 / platform::PlatformMath::Sqrt(Dot(tangent, tangent)));
    rect.axis[0] = Cross(rect.axis[1], rect.axis[2]);
    rect.extent[0] = halfWidth;
    rect.extent[1] = halfHeight;
    return rect;
}

} // namespace

TEST(RectLightLtc_TableTexelsAndSampling) {
    CHECK(render::LtcGgxInverseMatrixTable().Size() ==
          usize{render::LtcTableSize} * render::LtcTableSize * render::LtcMatrixChannels);
    CHECK(render::LtcGgxAmplitudeTable().Size() ==
          usize{render::LtcTableSize} * render::LtcTableSize * render::LtcAmplitudeChannels);
    // GPU 표 한 장(위 절반 역행렬, 아래 절반 진폭 x·y와 0·0)이다.
    constexpr usize cells = usize{render::LtcTableSize} * render::LtcTableSize;
    CHECK(render::LtcTableTextureHeight == 2 * render::LtcTableSize);
    static uint8 table[cells * 2 * render::LtcMatrixChannels * 2];
    CHECK(render::BuildLtcTableTexels(Span<uint8>(table, sizeof(table))));
    CHECK(!render::BuildLtcTableTexels(Span<uint8>(table, sizeof(table) - 2)));
    CHECK(!render::BuildLtcTableTexels(Span<uint8>(table, sizeof(table) / 2)));
    // 텍셀은 표 값의 반정밀이다(칸 순서 그대로).
    const usize probe = 37 + 21 * render::LtcTableSize;
    uint16 bits = 0;
    platform::MemoryCopy(&bits, table + (probe * render::LtcMatrixChannels + 3) * 2, 2);
    CHECK(bits == Float16::FromFloat(
                      render::LtcGgxInverseMatrixTable()[probe * render::LtcMatrixChannels + 3])
                      .bits);
    const usize amplitudeTexel = (cells + probe) * render::LtcMatrixChannels;
    for (uint32 channel = 0; channel < render::LtcMatrixChannels; ++channel) {
        platform::MemoryCopy(&bits, table + (amplitudeTexel + channel) * 2, 2);
        const uint16 expected =
            channel < render::LtcAmplitudeChannels
                ? Float16::FromFloat(
                      render::LtcGgxAmplitudeTable()[probe * render::LtcAmplitudeChannels +
                                                     channel])
                      .bits
                : uint16{0};
        CHECK(bits == expected);
    }
    // 칸 중심(roughness = i/63, √(1 − N·V) = j/63)의 표본은 그 칸의 반정밀 값이다.
    const double roughness = 37.0 / 63.0;
    const double s = 21.0 / 63.0;
    const render::LtcGgxSample sample = render::SampleLtcGgx(roughness, 1.0 - s * s);
    for (uint32 channel = 0; channel < render::LtcMatrixChannels; ++channel) {
        const float stored =
            Float16::FromFloat(
                render::LtcGgxInverseMatrixTable()[probe * render::LtcMatrixChannels + channel])
                .ToFloat();
        CHECK(math::Abs(sample.matrix[channel] - stored) <= 1e-6 * (1.0 + math::Abs(stored)));
    }

    // 매끈한 정면 칸은 반사율 1에 가깝고 Fresnel 몫은 0에 가깝다(UE 표와 같은 성질).
    const render::LtcGgxSample smooth = render::SampleLtcGgx(0.0, 1.0);
    CHECK(math::Abs(smooth.amplitude[0] - 1.0) < 1e-3);
    CHECK(smooth.amplitude[1] < 1e-3);
    CHECK(render::RectLtcNoV(Vec3d(0.0, 0.0, 1.0), Vec3d(0.0, 0.0, -1.0)) == 1.0);
}

TEST(RectLightLtc_MatchesDirectIntegration) {
    const Vec3d N(0.0, 0.0, 1.0);
    const double roughnessValues[] = {0.3, 0.5, 0.75, 1.0};
    // 정면 시선은 1°다(V = N이면 접선 틀 T1이 0 벡터 — UE RectApproxLTC와 같다).
    const double viewDegrees[] = {1.0, 30.0, 60.0};
    const Vec3d centers[] = {Vec3d(0.0, 0.0, 4.0), Vec3d(-2.0, 0.5, 3.0), Vec3d(1.5, -1.0, 3.5),
                             Vec3d(-3.0, 0.0, 2.0)};
    constexpr usize CenterCount = sizeof(centers) / sizeof(centers[0]);
    double worst = 0.0;
    uint32 cases = 0;
    for (const double roughness : roughnessValues) {
        for (const double degrees : viewDegrees) {
            const double radians = degrees * math::Pi<double> / 180.0;
            const Vec3d V(platform::PlatformMath::Sin(radians), 0.0,
                          platform::PlatformMath::Cos(radians));
            double references[CenterCount] = {};
            double peak = 0.0;
            for (usize index = 0; index < CenterCount; ++index) {
                references[index] =
                    ReferenceRectSpecular(N, V, FacingRect(centers[index], 1.0, 0.6), roughness);
                peak = math::Max(peak, references[index]);
            }

            const render::LtcGgxSample sample =
                render::SampleLtcGgx(roughness, render::RectLtcNoV(N, V));
            for (usize index = 0; index < CenterCount; ++index) {
                const render::RectLtcPolygon rect = FacingRect(centers[index], 1.0, 0.6);
                const double ltc =
                    render::EvaluateRectLtc(sample, Vec3d(1.0, 1.0, 1.0), N, V, rect).x;
                const double bound =
                    LtcRelativeErrorLimit * references[index] + LtcPeakErrorLimit * peak;
                const double ratio = math::Abs(ltc - references[index]) / bound;
                worst = math::Max(worst, ratio);
                ++cases;
                if (ratio > 1.0) {
                    printf("  LTC roughness %.2f view %.0f center (%.1f, %.1f, %.1f): LTC %.6g, "
                           "direct %.6g, peak %.6g\n",
                           roughness, degrees, centers[index].x, centers[index].y, centers[index].z,
                           ltc, references[index], peak);
                }
            }
        }
    }

    printf("  RectLightLtc: %u cases, worst error / bound %.4f\n", cases, worst);
    CHECK(worst <= 1.0);
}

TEST(RectLightLtc_ZeroExtentAndFresnel) {
    const Vec3d N(0.0, 0.0, 1.0);
    const Vec3d V(0.1, 0.0, 0.995);
    render::RectLtcPolygon rect = FacingRect(Vec3d(0.0, 0.0, 3.0), 1.0, 1.0);
    const render::LtcGgxSample sample = render::SampleLtcGgx(0.5, 1.0);
    // F0 = 1이면 진폭 x(반사율)만, F0 = 0이면 0이다(F90 = saturate(50 F0)).
    const Vec3d full = render::EvaluateRectLtc(sample, Vec3d(1.0, 1.0, 1.0), N, V, rect);
    const Vec3d none = render::EvaluateRectLtc(sample, Vec3d(0.0, 0.0, 0.0), N, V, rect);
    CHECK(full.x > 0.0);
    CHECK(none.x == 0.0);
    // F0 = 0.04: F90 = 1 → y + (x − y) × 0.04.
    const Vec3d dielectric = render::EvaluateRectLtc(sample, Vec3d(0.04, 0.04, 0.04), N, V, rect);
    const double expected =
        full.x / sample.amplitude[0] *
        (sample.amplitude[1] + (sample.amplitude[0] - sample.amplitude[1]) * 0.04);
    CHECK(math::Abs(dielectric.x - expected) <= 1e-12 + 1e-9 * expected);
    rect.extent[1] = 0.0;
    CHECK(render::EvaluateRectLtc(sample, Vec3d(1.0, 1.0, 1.0), N, V, rect).x == 0.0);
}

} // namespace rect_light_ltc_tests_file
