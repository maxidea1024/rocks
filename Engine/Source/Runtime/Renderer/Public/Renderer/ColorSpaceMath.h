#pragma once

#include <Base/Types.h>

// CPU가 쓰는 색 공간 행렬이다(Docs/Design/Renderer 51.8.3절 PP5a — 셰이더의 같은 값은
// /Engine/Private/Color/ColorSpaces.rsh). 행렬은 열 벡터 규칙이고 값은 double이다.
//
// 사용 예(선형 sRGB를 AP1로 옮기는 행렬):
//   const render::ColorMatrix toAP1 =
//       render::ColorSpaceConversion(render::ColorGamut::Srgb, render::ColorGamut::AcesAP1);
//   double ap1[3];
//   render::TransformColor(toAP1, linear, ap1);
namespace rocks::render {

struct ColorMatrix {
    double m[3][3] = {{1.0, 0.0, 0.0}, {0.0, 1.0, 0.0}, {0.0, 0.0, 1.0}};
};

// 원색 셋과 흰색의 CIE 1931 xy다.
struct ColorChromaticities {
    double red[2];
    double green[2];
    double blue[2];
    double white[2];

    bool operator==(const ColorChromaticities&) const noexcept = default;
};

// 출력 색역이다(값은 UE EDisplayColorGamut).
enum class ColorGamut : uint8 {
    Srgb = 0,
    DisplayP3 = 1,
    Rec2020 = 2,
    AcesAP0 = 3,
    AcesAP1 = 4
};

inline constexpr double WhiteD65[2] = {0.3127, 0.3290};
inline constexpr double WhiteAces[2] = {0.32168, 0.33767};

// a × b다(b를 먼저 건다).
ROCKS_RENDERER_API ColorMatrix MultiplyColor(const ColorMatrix& a, const ColorMatrix& b) noexcept;
// 역행렬이다. 역이 없으면 항등이다.
ROCKS_RENDERER_API ColorMatrix InverseColor(const ColorMatrix& matrix) noexcept;
ROCKS_RENDERER_API void TransformColor(const ColorMatrix& matrix, const double (&in)[3],
                                       double (&out)[3]) noexcept;

ROCKS_RENDERER_API const ColorChromaticities& GamutChromaticities(ColorGamut gamut) noexcept;
// 선형 RGB → XYZ(흰색의 Y가 1)다.
ROCKS_RENDERER_API ColorMatrix RgbToXyz(const ColorChromaticities& chromaticities) noexcept;
// 백색 from을 백색 to로 옮기는 XYZ 행렬이다(Bradford).
ROCKS_RENDERER_API ColorMatrix WhiteAdaptation(const double (&from)[2],
                                               const double (&to)[2]) noexcept;
// 선형 RGB 색역 사이의 행렬이다. 백색이 다르면 Bradford로 맞춘다.
ROCKS_RENDERER_API ColorMatrix ColorSpaceConversion(ColorGamut from, ColorGamut to) noexcept;

} // namespace rocks::render
