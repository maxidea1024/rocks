#include <Core/Math/MathUtility.h>
#include <Renderer/LayeredRoughRefraction.h>
#include <Renderer/RoughRefraction.h>
#include <TestSupport/Test.h>

// 겉층의 거친 굴절의 CPU 참조 식 시험이다(Docs/Design/LayeredSurface 11.2절).
using namespace rocks;

namespace layered_rough_refraction_tests_file {

namespace {

bool Near(double actual, double expected, double tolerance = 1.0e-9) noexcept {
    return math::Abs(actual - expected) <= tolerance;
}

} // namespace

// 거칠기 0.5의 분산은 0.5 × (−0.000332564 + 0.5 × (−0.0168059 + 0.5 × (0.115569 − 0.0263168)))
// = 0.0067887555이고 표준 편차는 0.0823939다.
TEST(LayeredRoughRefraction_Pixels) {
    CHECK(Near(render::RoughRefractionDeviation(0.5), 0.0823939, 1.0e-6));
    // 두께 2 cm, 픽셀 폭 0.02 cm면 0.0823939 × 2 ÷ 0.02 = 8.23939 픽셀이다.
    CHECK(Near(render::LayeredRoughRefractionPixels(0.5, 2.0, 1.0, 0.01), 8.23939, 1.0e-4));
    // 배율은 분산에 곱하므로 4배면 폭이 2배다.
    CHECK(Near(render::LayeredRoughRefractionPixels(0.5, 2.0, 4.0, 0.01), 16.47878, 2.0e-4));
    CHECK(render::LayeredRoughRefractionPixels(0.5, 2.0, 0.0, 0.01) == 0.0);
    CHECK(render::LayeredRoughRefractionPixels(0.5, 0.0, 1.0, 0.01) == 0.0);
    CHECK(render::LayeredRoughRefractionPixels(0.0, 2.0, 1.0, 0.01) == 0.0);
    // 멀어질수록 좁다.
    CHECK(render::LayeredRoughRefractionPixels(0.5, 2.0, 1.0, 0.02) <
          render::LayeredRoughRefractionPixels(0.5, 2.0, 1.0, 0.01));
}

TEST(LayeredRoughRefraction_SettingsActive) {
    render::LayeredRoughRefractionSettings settings;
    CHECK(!settings.Active());
    settings.enabled = true;
    CHECK(settings.Active());
    settings.blurScale = 0.0f;
    CHECK(!settings.Active());
}

} // namespace layered_rough_refraction_tests_file
