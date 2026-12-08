// math::PerlinNoise1D 시험이다(Docs/Design/EngineRuntime 37.8.7절 — UE FMath::PerlinNoise1D와 같은
// 식). 기대값은 UE 순열·기울기 표로 손 계산한 값이다.
#include <TestSupport/Test.h>
#include <Core/Math/PerlinNoise.h>

namespace rocks::test {
namespace math_perlin_noise_tests_file {

namespace {

constexpr float Tolerance = 1e-6f;

bool NearValue(float value, float expected) noexcept {
    const float delta = value - expected;
    return delta <= Tolerance && delta >= -Tolerance;
}

} // namespace

// 정수 점은 0이다(주기 256 — 음수 칸도 감는다).
TEST(MathPerlinNoise_ZeroAtIntegers) {
    CHECK(math::PerlinNoise1D(0.0f) == 0.0f);
    CHECK(math::PerlinNoise1D(3.0f) == 0.0f);
    CHECK(math::PerlinNoise1D(-2.0f) == 0.0f);
    CHECK(math::PerlinNoise1D(300.0f) == 0.0f);
}

// 칸 0(순열 63·9 → 기울기 1·0.25), 칸 1(9·212 → 0.25·−0.5), 칸 −1 = 255(235·63 → 0.5·1).
TEST(MathPerlinNoise_ReferenceValues) {
    CHECK(NearValue(math::PerlinNoise1D(0.5f), 0.375f));
    CHECK(NearValue(math::PerlinNoise1D(1.25f), 0.18969727f));
    CHECK(NearValue(math::PerlinNoise1D(-0.5f), -0.25f));
    // 주기 256이다.
    CHECK(NearValue(math::PerlinNoise1D(256.5f), 0.375f));
}

// 결과는 (−1, 1) 안이다.
TEST(MathPerlinNoise_Range) {
    for (int step = -2048; step <= 2048; ++step) {
        const float value = math::PerlinNoise1D(static_cast<float>(step) * 0.173f);
        CHECK(value > -1.0f && value < 1.0f);
    }
}

} // namespace math_perlin_noise_tests_file
} // namespace rocks::test
