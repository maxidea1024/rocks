#include <Core/Memory/SystemAllocator.h>
#include <TestSupport/Test.h>
#include <UiCore/Rendering/ColorVision.h>
#include <UiCore/Rendering/NullUiRenderer.h>
#include <math.h>

// 색각 설정과 행렬 시험이다(Docs/Design/Renderer 51.8.8절).

namespace rocks::ui {

namespace color_vision_tests_file {

namespace {

constexpr float MatrixTolerance = 1.0e-5f;
// 표의 값이 소수 여섯 자리라 행의 합이 1에서 이만큼 벗어난다.
constexpr float RowSumTolerance = 1.0e-4f;
constexpr ColorVisionType ChangedTypes[] = {ColorVisionType::Deuteranope,
                                            ColorVisionType::Protanope, ColorVisionType::Tritanope};

struct Rgb {
    float c[3];
};

Rgb Apply(const ColorVisionMatrix& matrix, const Rgb& color) noexcept {
    Rgb result{};
    for (int row = 0; row < 3; ++row) {
        for (int column = 0; column < 3; ++column) {
            result.c[row] += matrix.m[row][column] * color.c[column];
        }
    }

    return result;
}

bool Near(const Rgb& a, const Rgb& b, float tolerance) noexcept {
    for (int channel = 0; channel < 3; ++channel) {
        if (fabsf(a.c[channel] - b.c[channel]) > tolerance) {
            return false;
        }
    }

    return true;
}

} // namespace

// 보통 색각이나 심각도 칸 0은 단위 행렬이고 화면을 바꾸지 않는다.
TEST(UiCore_ColorVisionIdentity) {
    const Rgb color{{0.2f, 0.6f, 0.9f}};
    const ColorVisionSettings unchanged[] = {{},
                                             {ColorVisionType::Normal, 1.0f, true, true},
                                             {ColorVisionType::Protanope, 0.0f, false, false},
                                             {ColorVisionType::Tritanope, 0.09f, true, false}};
    for (const ColorVisionSettings& settings : unchanged) {
        CHECK(!ColorVisionChangesImage(settings));
        CHECK(Near(Apply(MakeColorVisionMatrix(settings), color), color, 0.0f));
    }

    CHECK(ColorVisionChangesImage({ColorVisionType::Tritanope, 0.1f, true, false}));
}

// 심각도는 0.1 단위로 내림한다. 끝 값은 Machado 표의 마지막 행렬이다.
TEST(UiCore_ColorVisionSeveritySteps) {
    const ColorVisionMatrix full =
        MakeColorVisionMatrix({ColorVisionType::Deuteranope, 1.0f, false, false});
    CHECK(full.m[0][0] == 0.367322f && full.m[0][1] == 0.860646f && full.m[0][2] == -0.227968f);
    CHECK(full.m[2][2] == 0.968881f);
    const ColorVisionMatrix red =
        MakeColorVisionMatrix({ColorVisionType::Protanope, 0.5f, false, false});
    const ColorVisionMatrix redUp =
        MakeColorVisionMatrix({ColorVisionType::Protanope, 0.59f, false, false});
    CHECK(red.m[0][0] == 0.458064f && redUp.m[0][0] == red.m[0][0]);
    const ColorVisionMatrix blue =
        MakeColorVisionMatrix({ColorVisionType::Tritanope, 1.0f, false, false});
    CHECK(blue.m[0][0] == 1.255528f && blue.m[2][1] == 0.691367f);
}

// 회색은 흉내에서도 보정에서도 그대로다(보지 못하는 차이가 없다).
TEST(UiCore_ColorVisionKeepsGray) {
    const Rgb gray{{0.5f, 0.5f, 0.5f}};
    for (const ColorVisionType type : ChangedTypes) {
        for (int step = 1; step <= 10; ++step) {
            const float severity = static_cast<float>(step) * 0.1f + 0.01f;
            for (int mode = 0; mode < 3; ++mode) {
                auto settings = NormalizeColorVision({type, severity, mode != 0, mode == 2});
                REQUIRE(settings);
                CHECK(Near(Apply(MakeColorVisionMatrix(settings.Value()), gray), gray,
                           RowSumTolerance));
            }
        }
    }
}

// 행렬 하나가 단계별 계산(흉내 → 차이 → 옮기기 → 다시 흉내)과 같다. 옮기는 행렬은 종류마다 다르다.
TEST(UiCore_ColorVisionMatchesTheSteps) {
    const ColorVisionMatrix shifts[] = {
        {{{0.5f, 0.0f, 0.5f}, {1.0f, 0.0f, 1.0f}, {0.5f, 0.0f, 0.5f}}},
        {{{0.5f, 1.0f, 1.0f}, {0.5f, 0.5f, 0.5f}, {0.5f, 0.5f, 0.5f}}},
        {{{0.5f, 0.5f, 0.5f}, {0.5f, 0.5f, 0.5f}, {1.0f, 1.0f, 0.5f}}}};
    const Rgb colors[] = {{{1.0f, 0.0f, 0.0f}}, {{0.0f, 1.0f, 0.0f}}, {{0.1f, 0.4f, 0.8f}}};
    for (int index = 0; index < 3; ++index) {
        const ColorVisionType type = ChangedTypes[index];
        const ColorVisionMatrix simulate = MakeColorVisionMatrix({type, 0.7f, false, false});
        // showCorrection은 correct일 때만 쓴다.
        const ColorVisionMatrix ignored = MakeColorVisionMatrix({type, 0.7f, false, true});
        const ColorVisionMatrix correct = MakeColorVisionMatrix({type, 0.7f, true, false});
        const ColorVisionMatrix shown = MakeColorVisionMatrix({type, 0.7f, true, true});
        for (const Rgb& color : colors) {
            const Rgb seen = Apply(simulate, color);
            Rgb lost{};
            for (int channel = 0; channel < 3; ++channel) {
                lost.c[channel] = color.c[channel] - seen.c[channel];
            }

            Rgb expected = Apply(shifts[index], lost);
            for (int channel = 0; channel < 3; ++channel) {
                expected.c[channel] += color.c[channel];
            }

            CHECK(Near(Apply(ignored, color), seen, 0.0f));
            CHECK(Near(Apply(correct, color), expected, MatrixTolerance));
            CHECK(Near(Apply(shown, color), Apply(simulate, expected), MatrixTolerance));
        }
    }
}

// 심각도는 0–1로 자르고, 모르는 종류와 NaN은 거부한다.
TEST(UiCore_ColorVisionNormalizes) {
    auto high = NormalizeColorVision({ColorVisionType::Protanope, 4.0f, true, false});
    auto low = NormalizeColorVision({ColorVisionType::Protanope, -1.0f, true, false});
    REQUIRE(high && low);
    CHECK(high.Value().severity == 1.0f && high.Value().correct);
    CHECK(low.Value().severity == 0.0f);
    CHECK(NormalizeColorVision({ColorVisionType::Count, 1.0f, false, false}).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(NormalizeColorVision({ColorVisionType::Protanope, nanf(""), false, false}).Error() ==
          ErrorCode::InvalidArgument);
}

// 렌더러는 고친 설정을 기억하고 바뀔 때만 출력 revision을 올린다. 실패하면 앞 설정이 남는다.
TEST(UiCore_RendererCountsColorVisionChanges) {
    SystemAllocator allocator;
    NullUiRenderer renderer(allocator);
    CHECK(renderer.OutputRevision() == 0);
    REQUIRE(renderer.SetColorVision({}));
    CHECK(renderer.OutputRevision() == 0);
    REQUIRE(renderer.SetColorVision({ColorVisionType::Tritanope, 2.0f, true, false}));
    CHECK(renderer.OutputRevision() == 1);
    CHECK(renderer.ColorVision().severity == 1.0f);
    REQUIRE(renderer.SetColorVision({ColorVisionType::Tritanope, 1.0f, true, false}));
    CHECK(renderer.OutputRevision() == 1);
    CHECK(!renderer.SetColorVision({ColorVisionType::Tritanope, nanf(""), true, false}));
    CHECK(renderer.OutputRevision() == 1);
    CHECK(renderer.ColorVision().type == ColorVisionType::Tritanope);
    REQUIRE(renderer.SetColorVision({}));
    CHECK(renderer.OutputRevision() == 2);
}

} // namespace color_vision_tests_file

} // namespace rocks::ui
