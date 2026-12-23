#include <Core/Math/MathUtility.h>
#include <Renderer/ColorSpaceMath.h>
#include <TestSupport/Test.h>

// CPU 색 공간 행렬 시험이다(Docs/Design/Renderer 51.8.3절 PP5a — 셰이더 ColorSpaces.rsh의 값과
// 같아야 한다).
using namespace rocks;

namespace color_space_math_tests_file {

namespace {

using render::ColorGamut;

bool Near(const render::ColorMatrix& matrix, const double (&expected)[9],
          double tolerance = 1.0e-9) noexcept {
    for (uint32 index = 0; index < 9; ++index) {
        if (!(math::Abs(matrix.m[index / 3][index % 3] - expected[index]) <= tolerance)) {
            return false;
        }
    }

    return true;
}

constexpr double Identity[9] = {1.0, 0.0, 0.0, 0.0, 1.0, 0.0, 0.0, 0.0, 1.0};

} // namespace

// RGB → XYZ는 셰이더 상수(소수 10자리)와 같다.
TEST(Renderer_ColorSpaceRgbToXyz) {
    constexpr struct {
        ColorGamut gamut;
        double matrix[9];
    } cases[] = {{ColorGamut::Srgb,
                  {0.4123907993, 0.3575843394, 0.1804807884, 0.2126390059, 0.7151686788,
                   0.0721923154, 0.0193308187, 0.1191947798, 0.9505321522}},
                 {ColorGamut::DisplayP3,
                  {0.4865709486, 0.2656676932, 0.1982172852, 0.2289745641, 0.6917385218,
                   0.0792869141, 0.0000000000, 0.0451133819, 1.0439443689}},
                 {ColorGamut::Rec2020,
                  {0.6369580483, 0.1446169036, 0.1688809752, 0.2627002120, 0.6779980715,
                   0.0593017165, 0.0000000000, 0.0280726930, 1.0609850577}},
                 {ColorGamut::AcesAP0,
                  {0.9525523959, 0.0000000000, 0.0000936786, 0.3439664498, 0.7281660966,
                   -0.0721325464, 0.0000000000, 0.0000000000, 1.0088251844}},
                 {ColorGamut::AcesAP1,
                  {0.6624541811, 0.1340042065, 0.1561876870, 0.2722287168, 0.6740817658,
                   0.0536895174, -0.0055746495, 0.0040607335, 1.0103391003}}};
    for (const auto& entry : cases) {
        CHECK(Near(render::RgbToXyz(render::GamutChromaticities(entry.gamut)), entry.matrix));
    }
}

// 색역 변환은 백색이 같으면 순응이 없고, 다르면 백색을 백색으로 옮긴다. 되돌리면 항등이다.
TEST(Renderer_ColorSpaceConversion) {
    CHECK(Near(render::ColorSpaceConversion(ColorGamut::Srgb, ColorGamut::Srgb), Identity));
    CHECK(Near(render::ColorSpaceConversion(ColorGamut::Srgb, ColorGamut::Rec2020),
               {0.6274038959, 0.3292830384, 0.0433130657, 0.0690972894, 0.9195403951, 0.0113623156,
                0.0163914389, 0.0880133079, 0.8955952532}));
    CHECK(Near(render::ColorSpaceConversion(ColorGamut::AcesAP0, ColorGamut::AcesAP1),
               {1.4514393161, -0.2365107469, -0.2149285693, -0.0765537734, 1.1762296998,
                -0.0996759264, 0.0083161484, -0.0060324498, 0.9977163014}));
    const render::ColorMatrix toAP1 =
        render::ColorSpaceConversion(ColorGamut::Srgb, ColorGamut::AcesAP1);
    const render::ColorMatrix back =
        render::ColorSpaceConversion(ColorGamut::AcesAP1, ColorGamut::Srgb);
    CHECK(Near(render::MultiplyColor(back, toAP1), Identity));
    double white[3];
    render::TransformColor(toAP1, {1.0, 1.0, 1.0}, white);
    CHECK(math::Abs(white[0] - 1.0) < 1.0e-9);
    CHECK(math::Abs(white[1] - 1.0) < 1.0e-9);
    CHECK(math::Abs(white[2] - 1.0) < 1.0e-9);
}

// 역이 없는 행렬의 역은 항등이다. 같은 백색 사이의 순응도 항등이다.
TEST(Renderer_ColorSpaceDegenerate) {
    render::ColorMatrix flat;
    flat.m[2][2] = 0.0;
    CHECK(Near(render::InverseColor(flat), Identity));
    CHECK(Near(render::WhiteAdaptation(render::WhiteD65, render::WhiteD65), Identity));
}

} // namespace color_space_math_tests_file
