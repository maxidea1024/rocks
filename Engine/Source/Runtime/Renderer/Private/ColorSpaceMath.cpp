#include <Renderer/ColorSpaceMath.h>

#include <Core/Math/MathUtility.h>

namespace rocks::render {

namespace {

constexpr ColorChromaticities Gamuts[] = {
    {{0.64, 0.33}, {0.30, 0.60}, {0.15, 0.06}, {WhiteD65[0], WhiteD65[1]}},
    {{0.680, 0.320}, {0.265, 0.690}, {0.150, 0.060}, {WhiteD65[0], WhiteD65[1]}},
    {{0.708, 0.292}, {0.170, 0.797}, {0.131, 0.046}, {WhiteD65[0], WhiteD65[1]}},
    {{0.7347, 0.2653}, {0.0, 1.0}, {0.0001, -0.0770}, {WhiteAces[0], WhiteAces[1]}},
    {{0.713, 0.293}, {0.165, 0.830}, {0.128, 0.044}, {WhiteAces[0], WhiteAces[1]}}};

// Bradford 원추 응답이다.
constexpr ColorMatrix Bradford = {
    {{0.8951, 0.2664, -0.1614}, {-0.7502, 1.7135, 0.0367}, {0.0389, -0.0685, 1.0296}}};

// 이보다 작은 행렬식은 역이 없는 것으로 본다.
constexpr double MinDeterminant = 1.0e-30;
// y가 0인 색도가 나누기를 터뜨리지 않는다(UE xyY_2_XYZ).
constexpr double MinChromaticityY = 1.0e-10;

void ChromaticityToXyz(const double (&xy)[2], double (&xyz)[3]) noexcept {
    const double inverse = 1.0 / math::Max(xy[1], MinChromaticityY);
    xyz[0] = xy[0] * inverse;
    xyz[1] = 1.0;
    xyz[2] = (1.0 - xy[0] - xy[1]) * inverse;
}

} // namespace

ColorMatrix MultiplyColor(const ColorMatrix& a, const ColorMatrix& b) noexcept {
    ColorMatrix out;
    for (uint32 row = 0; row < 3; ++row) {
        for (uint32 column = 0; column < 3; ++column) {
            out.m[row][column] = a.m[row][0] * b.m[0][column] + a.m[row][1] * b.m[1][column] +
                                 a.m[row][2] * b.m[2][column];
        }
    }

    return out;
}

ColorMatrix InverseColor(const ColorMatrix& matrix) noexcept {
    const auto& m = matrix.m;
    const double c00 = m[1][1] * m[2][2] - m[1][2] * m[2][1];
    const double c01 = m[1][2] * m[2][0] - m[1][0] * m[2][2];
    const double c02 = m[1][0] * m[2][1] - m[1][1] * m[2][0];
    const double determinant = m[0][0] * c00 + m[0][1] * c01 + m[0][2] * c02;
    if (!(math::Abs(determinant) > MinDeterminant)) {
        return ColorMatrix{};
    }

    const double inverse = 1.0 / determinant;
    ColorMatrix out;
    out.m[0][0] = c00 * inverse;
    out.m[0][1] = (m[0][2] * m[2][1] - m[0][1] * m[2][2]) * inverse;
    out.m[0][2] = (m[0][1] * m[1][2] - m[0][2] * m[1][1]) * inverse;
    out.m[1][0] = c01 * inverse;
    out.m[1][1] = (m[0][0] * m[2][2] - m[0][2] * m[2][0]) * inverse;
    out.m[1][2] = (m[0][2] * m[1][0] - m[0][0] * m[1][2]) * inverse;
    out.m[2][0] = c02 * inverse;
    out.m[2][1] = (m[0][1] * m[2][0] - m[0][0] * m[2][1]) * inverse;
    out.m[2][2] = (m[0][0] * m[1][1] - m[0][1] * m[1][0]) * inverse;
    return out;
}

void TransformColor(const ColorMatrix& matrix, const double (&in)[3], double (&out)[3]) noexcept {
    double result[3];
    for (uint32 row = 0; row < 3; ++row) {
        result[row] =
            matrix.m[row][0] * in[0] + matrix.m[row][1] * in[1] + matrix.m[row][2] * in[2];
    }

    for (uint32 row = 0; row < 3; ++row) {
        out[row] = result[row];
    }
}

const ColorChromaticities& GamutChromaticities(ColorGamut gamut) noexcept {
    return Gamuts[static_cast<uint32>(gamut)];
}

ColorMatrix RgbToXyz(const ColorChromaticities& chromaticities) noexcept {
    double red[3];
    double green[3];
    double blue[3];
    double white[3];
    ChromaticityToXyz(chromaticities.white, white);
    // 원색은 y가 음수일 수 있어(AP0 파랑) xyz의 비율로 넣고 배율을 푼다.
    const auto column = [](const double (&xy)[2], double (&xyz)[3]) noexcept {
        xyz[0] = xy[0];
        xyz[1] = xy[1];
        xyz[2] = 1.0 - xy[0] - xy[1];
    };
    column(chromaticities.red, red);
    column(chromaticities.green, green);
    column(chromaticities.blue, blue);
    ColorMatrix primaries;
    for (uint32 row = 0; row < 3; ++row) {
        primaries.m[row][0] = red[row];
        primaries.m[row][1] = green[row];
        primaries.m[row][2] = blue[row];
    }

    double scale[3];
    TransformColor(InverseColor(primaries), white, scale);
    for (uint32 row = 0; row < 3; ++row) {
        for (uint32 index = 0; index < 3; ++index) {
            primaries.m[row][index] *= scale[index];
        }
    }

    return primaries;
}

ColorMatrix WhiteAdaptation(const double (&from)[2], const double (&to)[2]) noexcept {
    double fromXyz[3];
    double toXyz[3];
    ChromaticityToXyz(from, fromXyz);
    ChromaticityToXyz(to, toXyz);
    double fromCone[3];
    double toCone[3];
    TransformColor(Bradford, fromXyz, fromCone);
    TransformColor(Bradford, toXyz, toCone);
    ColorMatrix scaled = Bradford;
    for (uint32 row = 0; row < 3; ++row) {
        const double ratio = toCone[row] / fromCone[row];
        for (double& value : scaled.m[row]) {
            value *= ratio;
        }
    }

    return MultiplyColor(InverseColor(Bradford), scaled);
}

ColorMatrix ColorSpaceConversion(ColorGamut from, ColorGamut to) noexcept {
    const ColorChromaticities& source = GamutChromaticities(from);
    const ColorChromaticities& target = GamutChromaticities(to);
    ColorMatrix xyz = RgbToXyz(source);
    if (source.white[0] != target.white[0] || source.white[1] != target.white[1]) {
        xyz = MultiplyColor(WhiteAdaptation(source.white, target.white), xyz);
    }

    return MultiplyColor(InverseColor(RgbToXyz(target)), xyz);
}

} // namespace rocks::render
