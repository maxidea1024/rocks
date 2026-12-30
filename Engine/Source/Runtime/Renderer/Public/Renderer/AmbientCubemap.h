#pragma once

#include <Base/Types.h>
#include <Core/Math/Vector3.h>

// ambient cubemap의 CPU 식이다(Docs/Design/Renderer 52.9절 TLV4b — UE PostProcessAmbient.cpp
// SetupAmbientCubemapParameters, CubemapCommon.ush ComputeCubemapMipFromRoughness·
// ComputeAmbientCubemapAvgColor). 합성 PS(Deferred/AmbientCubemapComposite.rsf)·반투명 조명 볼륨
// 주입 CS(Lighting/TranslucencyLightingVolumeAmbientCubemap.rsf)와 같은 식이고 시험의 CPU 참조가
// 쓴다.
//
// 사용 예(폭 64 cube, roughness 0.5):
//   const double mips = render::AmbientCubemapMipCount(64);          // 7
//   const double diffuse = render::AmbientCubemapDiffuseMip(mips);   // 3
//   const double specular = render::AmbientCubemapSpecularMip(0.5, mips); // 7 − 1 − 4.15 = 1.85
namespace rocks::render {

// 확산 mip이 mip 수에서 빼는 단계(UE GDiffuseConvolveMipLevel)다.
inline constexpr double AmbientCubemapDiffuseConvolveMipLevel = 4.0;
// specular mip 식(UE 1×1 mip에서 센 단계 = 3 − 1.15 log₂ roughness)의 상수다.
inline constexpr double AmbientCubemapRoughestLevel = 3.0;
inline constexpr double AmbientCubemapRoughnessMipScale = 1.15;
// log₂(0)을 피하는 roughness 하한(셰이더와 같다 — UE는 하한이 없지만 이 값의 mip은 2¹⁷ 폭 아래 모든
// cube에서 음수라 mip 0으로 잘려 같다)이다.
inline constexpr double AmbientCubemapMinRoughness = 0.0001;
// 반투명 조명 볼륨 평균 색의 표본 mip(UE ComputeAmbientCubemapAvgColor — 장치가 마지막 mip으로
// 자른다)이다.
inline constexpr double AmbientCubemapAverageMip = 20.0;

// mip 수 = log₂(폭) + 1(UE — 폭만 본다, float)이다. 폭 0은 0이다.
ROCKS_RENDERER_API double AmbientCubemapMipCount(uint32 width) noexcept;

// 확산 mip = mip 수 − 4다(음수면 표본이 mip 0으로 잘린다).
ROCKS_RENDERER_API double AmbientCubemapDiffuseMip(double mipCount) noexcept;

// specular mip = mip 수 − 1 − (3 − 1.15 log₂ max(roughness, 하한))이다.
ROCKS_RENDERER_API double AmbientCubemapSpecularMip(double roughness, double mipCount) noexcept;

// 반투명 조명 볼륨에 더하는 평균 색이다: 마지막 mip 여섯 face(+x, −x, +y, −y, +z, −z — face 중심
// 표본 값)의 평균이다(이름 있는 차이 — UE는 방향 (0, 0, 0) 표본). tint는 곱하지 않는다.
ROCKS_RENDERER_API Vec3d AmbientCubemapAverageColor(const Vec3d (&faces)[6]) noexcept;

} // namespace rocks::render
