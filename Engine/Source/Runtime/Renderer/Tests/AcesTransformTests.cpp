#include <Core/Math/MathUtility.h>
#include <Renderer/AcesTransform.h>
#include <TestSupport/Test.h>

// ACES 출력 변환의 상수와 표 시험이다(Docs/Design/Renderer 51.8.4절 PP5a — UE ACESUtils.cpp·
// RenderCore.cpp). 픽셀 값은 Sandbox PostColor self-test가 CPU 참조와 견준다.
using namespace rocks;

namespace aces_transform_tests_file {

namespace {

bool Near(double actual, double expected, double tolerance = 1.0e-5) noexcept {
    return math::Abs(actual - expected) <= tolerance * math::Max(1.0, math::Abs(expected));
}

render::AcesDisplay HdrDisplay() noexcept {
    render::AcesDisplay display;
    display.peakNits = 1000.0;
    display.limiting = render::GamutChromaticities(render::ColorGamut::DisplayP3);
    display.output = render::ColorGamut::Rec2020;
    return display;
}

struct Texel {
    const float* values;

    double operator[](uint32 index) const noexcept {
        return static_cast<double>(values[index]);
    }
};

Texel At(const render::AcesTransformTables& tables, uint32 row, uint32 column) noexcept {
    return Texel{tables.Texels().Data() +
                 static_cast<usize>(row * render::AcesTransformTables::Width + column) * 4};
}

} // namespace

// 톤 곡선은 18 % 회색을 SDR에서 10 nit, 1000 nit 화면에서 14.5 nit로 보내고 늘 커진다.
TEST(Renderer_AcesToneCurve) {
    constexpr struct {
        double peak;
        double grey;
    } cases[] = {{100.0, 0.099999}, {1000.0, 0.145116}, {4000.0, 0.168242}};
    for (const auto& entry : cases) {
        const double peak = entry.peak;
        const render::AcesToneCurve curve = render::MakeAcesToneCurve(peak);
        CHECK(Near(render::EvaluateAcesToneCurve(curve, 0.18), entry.grey));
        CHECK(render::EvaluateAcesToneCurve(curve, 0.0) == 0.0);
        double previous = 0.0;
        for (double luminance = 0.001; luminance < 1000.0; luminance *= 2.0) {
            const double value = render::EvaluateAcesToneCurve(curve, luminance);
            CHECK(value > previous);
            previous = value;
        }

        CHECK(previous <= peak / render::AcesReferenceNits * 1.05);
    }

    CHECK(Near(render::MakeAcesToneCurve(100.0).middle, 0.1, 1.0e-3));
}

// SDR와 HDR 화면의 상수다.
TEST(Renderer_AcesConstants) {
    const render::Aces2Constants sdr = render::MakeAces2Constants(render::AcesDisplay{});
    CHECK(Near(sdr.limitJ, 100.0));
    CHECK(Near(sdr.middleJ, 34.0965, 1.0e-4));
    CHECK(Near(sdr.lightnessExponent, 1.137056));
    CHECK(Near(sdr.luminanceAdaptation, 0.793701));
    CHECK(Near(sdr.ap1Limit, 1024.0));
    CHECK(Near(sdr.peak, 1.0));
    const render::Aces2Constants hdr = render::MakeAces2Constants(HdrDisplay());
    CHECK(Near(hdr.limitJ, 283.25, 1.0e-3));
    CHECK(Near(hdr.middleJ, 40.82, 1.0e-3));
    CHECK(Near(hdr.peak, 10.0));
    CHECK(hdr.compression != sdr.compression);
}

// 표는 색상이 늘 커지고 양 끝이 한 바퀴 돌아간 값이다. 아래 두 줄은 늘 SDR 표다.
TEST(Renderer_AcesTables) {
    constexpr uint32 Hues = render::AcesTransformTables::HueCount;
    static render::AcesTransformTables tables;
    CHECK(tables.Update(render::AcesDisplay{}));
    CHECK(!tables.Update(render::AcesDisplay{}));
    CHECK(Near(At(tables, 0, 0)[2], At(tables, 0, Hues)[2] - 360.0));
    CHECK(Near(At(tables, 0, Hues + 1)[2], At(tables, 0, 1)[2] + 360.0));
    CHECK(At(tables, 0, 0)[0] == At(tables, 0, Hues)[0]);
    CHECK(At(tables, 0, 0)[1] == At(tables, 0, Hues)[1]);
    for (uint32 column = 1; column <= Hues; ++column) {
        const Texel cusp = At(tables, 0, column);
        CHECK(cusp[2] > At(tables, 0, column - 1)[2]);
        CHECK(cusp[0] > 0.0);
        CHECK(cusp[0] < 100.0);
        CHECK(cusp[1] > 0.0);
        CHECK(cusp[3] > 0.8);
        CHECK(cusp[3] < 1.0);
        const double reach = At(tables, 1, column - 1)[0];
        CHECK(reach > 70.0);
        CHECK(reach < 200.0);
    }

    static render::AcesTransformTables hdr;
    CHECK(hdr.Update(HdrDisplay()));
    CHECK(hdr.Update(render::AcesDisplay{}));
    CHECK(hdr.Update(HdrDisplay()));
    CHECK(At(hdr, 0, 1)[0] > At(tables, 0, 1)[0]);
    bool same = true;
    for (uint32 column = 0; column < render::AcesTransformTables::Width; ++column) {
        for (uint32 row = 0; row < 2; ++row) {
            for (uint32 channel = 0; channel < 4; ++channel) {
                same = same &&
                       At(hdr, row + 2, column)[channel] == At(tables, row, column)[channel] &&
                       At(tables, row + 2, column)[channel] == At(tables, row, column)[channel];
            }
        }
    }

    CHECK(same);
}

// ACES 1.3 곡선은 UE가 기본값(0.0001·15·1000 nit)에 적어 둔 값과 같다.
TEST(Renderer_Aces1ToneCurve) {
    const render::Aces1ToneCurve curve = render::MakeAces1ToneCurve(
        render::DefaultAces1MinNits, render::DefaultAces1MiddleNits, render::DefaultAces1MaxNits);
    CHECK(Near(curve.minX * 1.0e6, 2.50898723));
    CHECK(Near(curve.middleX, 0.0822144936));
    CHECK(Near(curve.maxX, 692.651845));
    constexpr double Low[5] = {-4.0, -4.0, -3.15737658, -0.485249996, 1.84773247};
    constexpr double High[5] = {-0.33286347, 1.69534594, 2.75812412, 3.0, 3.0};
    for (uint32 index = 0; index < 5; ++index) {
        CHECK(Near(curve.low[index], Low[index]));
        CHECK(Near(curve.high[index], High[index]));
    }
}

} // namespace aces_transform_tests_file
