#include <Core/Math/MathUtility.h>
#include <Renderer/RoughRefraction.h>
#include <TestSupport/Test.h>

// 거친 굴절의 CPU 참조 식 시험이다(Docs/Design/Renderer 53.10절 FU10).
using namespace rocks;

namespace rough_refraction_tests_file {

namespace {

bool Near(double actual, double expected, double tolerance = 1.0e-9) noexcept {
    return math::Abs(actual - expected) <= tolerance;
}

} // namespace

// 거칠기 0.5: a = 0.5^1.1 = 0.4665165, 분산 a / (1 − a) = 0.8744722이다.
TEST(RoughRefraction_VarianceRoundTrip) {
    CHECK(render::LobeRoughnessToVariance(0.0) == 0.0);
    CHECK(Near(render::LobeRoughnessToVariance(0.5), 0.8744722, 1.0e-6));
    for (uint32 step = 0; step <= 9; ++step) {
        const double roughness = 0.1 * static_cast<double>(step);
        const double variance = render::LobeRoughnessToVariance(roughness);
        CHECK(Near(render::LobeVarianceToRoughness(variance), roughness));
    }

    // 거칠기 1은 0.999에서 잘려 유한하다.
    CHECK(Near(render::LobeVarianceToRoughness(render::LobeRoughnessToVariance(1.0)), 0.999));
    // 겹친 두 표면은 한 표면보다 거칠다.
    const double once = render::LobeRoughnessToVariance(0.3);
    CHECK(render::LobeVarianceToRoughness(2.0 * once) > 0.3);
}

// 거칠기 1의 다항식 값은 −0.000332564 − 0.0168059 + 0.115569 − 0.0526336 = 0.045796936이다.
TEST(RoughRefraction_DeviationAndPixelRadius) {
    CHECK(render::RoughRefractionDeviation(0.0) == 0.0);
    // 아주 매끈하면 다항식이 음수라 0이다.
    CHECK(render::RoughRefractionDeviation(0.05) == 0.0);
    CHECK(Near(render::RoughRefractionDeviation(1.0), 0.2140022, 1.0e-6));
    CHECK(render::RoughRefractionDeviation(0.7) > render::RoughRefractionDeviation(0.4));

    // 2 m 앞, tan(반화각) (1, 0.5), 200 × 100 화면이면 축마다 200 / 200 × 1 = 200 × 0.5 / 100 = 1
    // cm다.
    const IntVec2 size(200, 100);
    CHECK(Near(render::RoughRefractionPixelRadius(2.0, Vec2d(1.0, 0.5), size, false), 1.0));
    // 직교 view는 거리를 쓰지 않는다. 두 축 가운데 작은 쪽이다.
    CHECK(Near(render::RoughRefractionPixelRadius(2.0, Vec2d(400.0, 100.0), size, true), 1.0));
    CHECK(Near(render::RoughRefractionPixelRadius(9.0, Vec2d(400.0, 100.0), size, true), 1.0));
}

TEST(RoughRefraction_MipSelection) {
    CHECK(render::RoughRefractionMip(0.0, 8.0) == 0.0);
    CHECK(render::RoughRefractionMip(2.0, 8.0) == 0.0);
    CHECK(Near(render::RoughRefractionMip(16.0, 8.0), 3.0));
    CHECK(render::RoughRefractionMip(4096.0, 5.5) == 5.5);

    // 1280 px의 5% = 64 px = 2 × 2^5다.
    CHECK(Near(render::RoughRefractionMaxMip(5.0, 1280), 5.0));
    CHECK(render::RoughRefractionMaxMip(0.0, 1280) == 0.0);
    CHECK(render::RoughRefractionMaxMip(5.0, 16) == 0.0);
    // 100%를 넘는 값은 100%다.
    CHECK(render::RoughRefractionMaxMip(400.0, 1024) == render::RoughRefractionMaxMip(100.0, 1024));

    // 밉 0–5와, 거리를 읽는 밉 4까지의 다섯이다.
    CHECK(render::RoughRefractionMipCount(5.0, IntVec2(1280, 720)) == 6);
    CHECK(render::RoughRefractionMipCount(5.2, IntVec2(1280, 720)) == 7);
    CHECK(render::RoughRefractionMipCount(0.0, IntVec2(1280, 720)) == 5);
    // 짧은 변 5 px는 밉 셋, 한두 px는 밉 하나다.
    CHECK(render::RoughRefractionMipCount(5.0, IntVec2(640, 5)) == 3);
    CHECK(render::RoughRefractionMipCount(5.0, IntVec2(640, 2)) == 1);
    CHECK(render::RoughRefractionMipCount(5.0, IntVec2(1, 1)) == 1);
}

// bilinear 표본 여섯이 11 texel Gaussian(표준편차 2 px)과 같다.
TEST(RoughRefraction_BlurTapsMatchTheGaussian) {
    const render::RoughRefractionBlurTaps blur = render::MakeRoughRefractionBlurTaps();
    double weights[13] = {};
    double sum = 0.0;
    double mean = 0.0;
    double previous = -100.0;
    for (const Vec2d& tap : blur.taps) {
        CHECK(tap.x > previous);
        CHECK(tap.y > 0.0);
        previous = tap.x;
        // 표본 하나를 두 texel의 가중으로 푼다. 배열의 6번이 가운데 texel이다.
        const int32 lower = static_cast<int32>(tap.x + 100.0) - 100;
        const double fraction = tap.x - static_cast<double>(lower);
        weights[lower + 6] += tap.y * (1.0 - fraction);
        weights[lower + 7] += tap.y * fraction;
        sum += tap.y;
        mean += tap.x * tap.y;
    }

    CHECK(Near(sum, 1.0));
    CHECK(Near(mean, 0.0));
    CHECK(Near(weights[0], 0.0));
    CHECK(Near(weights[12], 0.0));
    for (uint32 offset = 1; offset <= 5; ++offset) {
        CHECK(Near(weights[6 - offset], weights[6 + offset]));
    }

    // 이웃 texel의 비는 exp(−1/8)이다.
    CHECK(Near(weights[7] / weights[6], 0.8824969025845955));
}

} // namespace rough_refraction_tests_file
