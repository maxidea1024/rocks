#pragma once

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Vector3.h>
#include <GraphicsTypes/PixelFormat.h>
#include <GraphicsTypes/Sampler.h>

// rect light 반사의 GGX LTC 표와 CPU 식이다(Docs/Design/Renderer 32.14절 RS9e2a — UE 5.8
// RectLight.ush GetRectLTC_GGX·RectApproxLTC·PolygonIrradiance·IntegrateEdge, SystemTextures.cpp
// GGXLTCMat·GGXLTCAmp). 표는 Programs/LtcFit이 맞춘 Rocks 자체 값(LtcGgxTable.h)이고, GPU는
// RGBA16Float(역행렬)·RG16Float(진폭) 64×64 텍스처를 bilinear clamp로 읽는다. CPU 식은 단위 시험과
// Sandbox self-test 참조가 같이 쓴다.
//
// 사용 예(CPU — 사각형 하나의 반사 몫):
//   const render::LtcGgxSample sample = render::SampleLtcGgx(roughness, noV);
//   render::RectLtcPolygon rect{origin, {axisX, axisY, axisZ}, {halfWidth, halfHeight}};
//   const Vec3d specular = render::EvaluateRectLtc(sample, f0, N, V, rect) * radiance;
namespace rocks::render {

// 표 한 변 칸 수(UE GGX_LTC_Size)와 형식(UE PF_FloatRGBA·PF_G16R16F)이다.
inline constexpr uint32 LtcTableSize = 64;
inline constexpr graphics::PixelFormat LtcMatrixFormat = graphics::PixelFormat::RGBA16Float;
inline constexpr graphics::PixelFormat LtcAmplitudeFormat = graphics::PixelFormat::RG16Float;
// 칸마다 float 수다(역행렬 x, y, z, w / 진폭 반사율·Fresnel 몫).
inline constexpr uint32 LtcMatrixChannels = 4;
inline constexpr uint32 LtcAmplitudeChannels = 2;
// UE RECT_LIGHT_SAFE_THRESHOLD — 모서리 적분의 1 − cos² 하한이다.
inline constexpr double RectLightSafeThreshold = 1.0e-4;

// 맞춘 표 원값(float — 칸 번호 = roughness 번호 + cos 번호 × 64)이다.
ROCKS_RENDERER_API Span<const float> LtcGgxInverseMatrixTable() noexcept;
ROCKS_RENDERER_API Span<const float> LtcGgxAmplitudeTable() noexcept;

// LTC 표의 sampler다(UE View.SharedBilinearClampedSampler — bilinear, clamp).
ROCKS_RENDERER_API graphics::SamplerDesc LtcTableSampler() noexcept;

// GPU 텍스처 byte(반정밀, 행 = cos 번호)를 만든다. out 크기는 64 × 64 × 형식 텍셀 byte(8·4)여야
// 하고, 다르면 false다.
ROCKS_RENDERER_API bool BuildLtcMatrixTexels(Span<uint8> out) noexcept;
ROCKS_RENDERER_API bool BuildLtcAmplitudeTexels(Span<uint8> out) noexcept;

// 표본 하나다: 역행렬 (x, y, z, w — 접선 틀 행 (x, 0, z), (0, 1, 0), (y, 0, w))와 진폭.
struct LtcGgxSample {
    double matrix[LtcMatrixChannels] = {};
    double amplitude[LtcAmplitudeChannels] = {};
};

// GPU와 같은 표본이다: UV = (roughness, √(1 − noV)) × 63/64 + 0.5/64, 반정밀 텍셀의
// bilinear(clamp).
ROCKS_RENDERER_API LtcGgxSample SampleLtcGgx(double roughness, double noV) noexcept;

// 표를 읽는 N·V다(UE RectGGXApproxLTC — saturate(|N·V| + 1e-5)).
ROCKS_RENDERER_API double RectLtcNoV(const Vec3d& N, const Vec3d& V) noexcept;

// 음영점 기준 사각형이다(UE FRect): origin은 음영점 → 사각형 중심, axis는 (가로, 세로, 면 법선 —
// 음영점에서 멀어지는 쪽), extent는 반 크기다.
struct RectLtcPolygon {
    Vec3d origin;
    Vec3d axis[3];
    double extent[2] = {};
};

// UE RectApproxLTC(source texture 없음)다: 사각형을 LTC 공간으로 옮긴 vector irradiance의
// 길이·방향과 지평 근사(SphereHorizonCosWrap) × (F90 × 진폭.y + (진폭.x − 진폭.y) × F0), F90 =
// saturate(50 × F0). 반 크기가 0이면 0이다. 결과에 광원 휘도를 곱하면 반사 몫이다.
ROCKS_RENDERER_API Vec3d EvaluateRectLtc(const LtcGgxSample& sample, const Vec3d& f0,
                                         const Vec3d& N, const Vec3d& V,
                                         const RectLtcPolygon& rect) noexcept;

} // namespace rocks::render
