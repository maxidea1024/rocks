#pragma once

#include <Base/Types.h>

// 색역과 원색이다. 행렬은 Renderer/ColorSpaceMath.h가 만든다.
namespace rocks::render {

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

inline constexpr ColorChromaticities DisplayP3Chromaticities = {
    {0.680, 0.320}, {0.265, 0.690}, {0.150, 0.060}, {WhiteD65[0], WhiteD65[1]}};

} // namespace rocks::render
