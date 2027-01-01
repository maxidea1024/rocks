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

// 3D도 정수 점은 0이고 축마다 주기가 256이다. 기대값은 UE의 식을 따로 옮겨 double로 셈한 것이다.
TEST(MathPerlinNoise_ReferenceValues3D) {
    struct Sample {
        Vec3d place;
        float value = 0.0f;
    };
    const Sample samples[] = {
        {Vec3d(0.5, 0.5, 0.5), -0.36375000f},      {Vec3d(1.25, 2.5, -3.75), 0.35725374f},
        {Vec3d(-0.3, 17.1, 200.6), 0.29986331f},   {Vec3d(255.5, 255.25, 255.75), 0.17491158f},
        {Vec3d(100.9, -45.2, 7.35), -0.23456800f},
    };
    for (const Sample& sample : samples) {
        CHECK(NearValue(math::PerlinNoise3D(sample.place), sample.value));
        const Vec3d far = sample.place + Vec3d(256.0, -256.0, 512.0);
        CHECK(NearValue(math::PerlinNoise3D(far), sample.value));
        const Vec3d corner(static_cast<double>(static_cast<int>(sample.place.x)),
                           static_cast<double>(static_cast<int>(sample.place.y)),
                           static_cast<double>(static_cast<int>(sample.place.z)));
        CHECK(math::PerlinNoise3D(corner) == 0.0f);
    }
}

// 3D의 값은 이어지고 한쪽으로 치우치지 않는다.
TEST(MathPerlinNoise_Range3D) {
    double sum = 0.0;
    float largest = 0.0f;
    float before = math::PerlinNoise3D(Vec3d());
    for (int step = 1; step <= 20000; ++step) {
        const double at = static_cast<double>(step) * 0.0173;
        const float value = math::PerlinNoise3D(Vec3d(at, at * 0.71, -at * 1.37));
        CHECK(value >= -1.0f && value <= 1.0f);
        CHECK(value - before < 0.1f && before - value < 0.1f);
        before = value;
        sum += value;
        largest = value > largest ? value : largest;
    }

    CHECK(largest > 0.5f && sum / 20000.0 < 0.05 && sum / 20000.0 > -0.05);
}

} // namespace math_perlin_noise_tests_file
} // namespace rocks::test
