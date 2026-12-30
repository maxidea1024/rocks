// Halton 수열 시험: 알려진 앞 값, 0번과 잘못된 밑, 구간을 고르게 채우는지.
#include <Base/NumericLimits.h>
#include <Core/Math/Halton.h>
#include <Core/Math/MathUtility.h>
#include <TestSupport/Test.h>

namespace rocks::test::math_halton_tests_file {

TEST(Core_HaltonKnownValues) {
    constexpr double Tolerance = 1.0e-15;
    const double base2[] = {0.0, 0.5, 0.25, 0.75, 0.125, 0.625, 0.375, 0.875};
    const double base3[] = {0.0,       1.0 / 3.0, 2.0 / 3.0, 1.0 / 9.0,
                            4.0 / 9.0, 7.0 / 9.0, 2.0 / 9.0, 5.0 / 9.0};
    for (uint32 index = 0; index < 8; ++index) {
        CHECK(math::Halton(index, 2) == base2[index]);
        CHECK(math::Abs(math::Halton(index, 3) - base3[index]) < Tolerance);
    }

    CHECK(math::Halton(5, 0) == 0.0);
    CHECK(math::Halton(5, 1) == 0.0);
    static_assert(math::Halton(1, 2) == 0.5);
}

// 1부터 base^k − 1까지는 길이 base^−k인 칸마다(0번 칸은 빼고) 하나씩 든다.
TEST(Core_HaltonFillsEvenly) {
    constexpr uint32 Cells = 243;
    bool used[Cells] = {};
    for (uint32 index = 1; index < Cells; ++index) {
        const double value = math::Halton(index, 3);
        REQUIRE(value > 0.0 && value < 1.0);
        // 값은 칸의 시작이므로 반올림에 흔들리지 않게 반 칸을 더한다.
        const uint32 cell = static_cast<uint32>(value * Cells + 0.5);
        REQUIRE(cell < Cells);
        CHECK(!used[cell]);
        used[cell] = true;
    }

    CHECK(!used[0]);
    CHECK(math::Halton(NumericLimits<uint32>::Max(), 2) < 1.0);
}

} // namespace rocks::test::math_halton_tests_file
