#pragma once

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Vector2.h>
#include <Core/Math/Vector3.h>
#include <Core/Math/Vector4.h>
#include <GraphicsTypes/PixelFormat.h>

// sky light의 CPU 몫이다(Docs/Design/Renderer 30.2절 RS7a — UE 5.8 SystemTextures.cpp
// PreintegratedGF, ReflectionEnvironmentShared.ush mip ↔ roughness·GetSkySHDiffuse,
// ReflectionEnvironmentShaders.usf GetCubemapVector·SH 계수 재배치, SHCommon.ush SHBasisFunction3).
// 셰이더 식은 /Engine/Private/Lighting/SkyLight*.rsf다. 단위 시험과 Sandbox self-test가 같은 식을
// 쓴다.
//
// 사용 예(렌더러 시작 — LUT 올리기):
//   const graphics::PixelFormat format = render::PreintegratedGfFormat(
//       device.GetPixelFormatCaps(graphics::PixelFormat::RG16Unorm));
//   uint8 texels[render::PreintegratedGfWidth * render::PreintegratedGfHeight * 4];
//   render::BuildPreintegratedGf(format, Span<uint8>(texels, render::PreintegratedGfWidth *
//       render::PreintegratedGfHeight * graphics::GetPixelFormatInfo(format).blockBytes));
namespace rocks::render {

// PreintegratedGF LUT 크기(UE 128×32 — x NoV, y roughness)와 적분 표본 수(UE 128)다.
inline constexpr uint32 PreintegratedGfWidth = 128;
inline constexpr uint32 PreintegratedGfHeight = 32;
inline constexpr uint32 PreintegratedGfSamples = 128;
// mip ↔ roughness 휴리스틱(UE REFLECTION_CAPTURE_ROUGHEST_MIP 1·ROUGHNESS_MIP_SCALE 1.2)이다.
inline constexpr double ReflectionCaptureRoughestMip = 1.0;
inline constexpr double ReflectionCaptureRoughnessMipScale = 1.2;
// 3대역 SH 계수 수와 sky irradiance 버퍼 원소 수(UE SkyIrradianceEnvironmentMap 7 float4 + 평균
// 밝기 1)다.
inline constexpr uint32 SkyShCoefficientCount = 9;
inline constexpr uint32 SkyIrradianceElementCount = 8;
// cube face 수다(UE CubeFace_MAX — +X·−X·+Y·−Y·+Z·−Z).
inline constexpr uint32 CubeFaceCount = 6;

// PreintegratedGF 텍스처 형식이다(UE SystemTextures.cpp:539–543). rg16UnormCaps(장치의 RG16Unorm
// 능력)에 Sampled·Filterable이 있으면 RG16Unorm, 아니면 RG8Unorm이다(낮은 roughness에서 띠가 질
// 수 있다 — UE 주석).
ROCKS_RENDERER_API graphics::PixelFormat
PreintegratedGfFormat(graphics::PixelFormatCaps rg16UnormCaps) noexcept;

// PreintegratedGF LUT를 format(RG16Unorm·RG8Unorm) 텍셀 배치의 byte로 만든다(UE SystemTextures.cpp
// — 행 y = roughness (y + 0.5) ÷ 32, 열 x = NoV (x + 0.5) ÷ 128, 텍셀마다 (A, B)를
// Clamp(v, 0, 1) × (2^n − 1) + 0.5 내림으로 양자화). out은 128 × 32 × 형식 텍셀 byte(4·2)다.
// 다른 형식이거나 크기가 다르면 false다.
ROCKS_RENDERER_API bool BuildPreintegratedGf(graphics::PixelFormat format,
                                             Span<uint8> out) noexcept;

// 한 텍셀의 (A, B) 적분값이다(UE 식, [0, 1]로 자르기 전 float). 단위 시험용이다.
ROCKS_RENDERER_API Vec2 PreintegratedGfSample(float noV, float roughness) noexcept;

// roughness의 capture mip(UE ComputeReflectionCaptureMipFromRoughness — maxMip은 UE
// CubemapMaxMip)과 그 역(ComputeReflectionCaptureRoughnessFromMip)이다.
ROCKS_RENDERER_API double ReflectionCaptureMipFromRoughness(double roughness,
                                                            double maxMip) noexcept;
ROCKS_RENDERER_API double ReflectionCaptureRoughnessFromMip(double mip, double maxMip) noexcept;

// cube face의 [−1, 1] 좌표 방향(정규화 전 — UE GetCubemapVector)이다. face는 0–5다.
ROCKS_RENDERER_API Vec3d CubemapVector(Vec2d scaledUv, uint32 face) noexcept;

// 3대역 SH 기저(UE SHBasisFunction3 — 9개, 순서 V0.xyzw·V1.xyzw·V2)다. direction은 단위 벡터다.
ROCKS_RENDERER_API void SkyShBasis(const Vec3d& direction,
                                   double (&out)[SkyShCoefficientCount]) noexcept;

// RGB 3대역 SH(채널마다 9개 — 투영 합)를 sky irradiance 버퍼(UE
// ComputeSkyEnvMapDiffuseIrradianceCS의 계수 재배치, [6].w = 1, [7].x = 평균 밝기)로 바꾼다.
ROCKS_RENDERER_API void PackSkyIrradiance(const double (&red)[SkyShCoefficientCount],
                                          const double (&green)[SkyShCoefficientCount],
                                          const double (&blue)[SkyShCoefficientCount],
                                          Vec4d (&out)[SkyIrradianceElementCount]) noexcept;

// sky irradiance 버퍼의 diffuse 값이다(UE GetSkySHDiffuse — max(0, ·)). normal은 단위 벡터다.
ROCKS_RENDERER_API Vec3d SkyShDiffuse(const Vec4d (&packed)[SkyIrradianceElementCount],
                                      const Vec3d& normal) noexcept;

} // namespace rocks::render
