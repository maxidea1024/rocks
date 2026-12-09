#include <Core/Math/MathUtility.h>
#include <TestSupport/Test.h>
#include <UiRender/GlassShading.h>

// Liquid glass CPU 기준 시험이다(Docs/Design/UiToolkit 43.2–43.5절 — LQ1). 기대값은 식을 배정밀도로
// 따로 계산한 값이다(float 오차 허용). 셰이더(UiGlass.rsf)는 같은 식이고 UiDemo self-test가 GPU
// 픽셀을 이 함수의 예측 자리와 비교한다.
namespace rocks::ui {

namespace {

constexpr float Tolerance = 1.0e-3f;
constexpr float Diagonal = 0.70710678f;

bool Near(float actual, float expected, float tolerance = Tolerance) noexcept {
    return math::Abs(actual - expected) <= tolerance;
}

bool Near(Vec2 actual, Vec2 expected) noexcept {
    return Near(actual.x, expected.x) && Near(actual.y, expected.y);
}

} // namespace

// 100 x 60 상자: 가운데·변 가까이·모서리(원호 지수 2와 superellipse 지수 4)·반경 자르기.
TEST(UiRender_GlassShapeDistanceMatchesHandValues) {
    const Vec2 size{100, 60};
    const Vec4 square{};
    GlassShapeSample sample = SampleGlassShape({50, 30}, size, square, 2);
    CHECK(Near(sample.distance, -30) && Near(sample.normal, {0, 1}));
    sample = SampleGlassShape({2, 30}, size, square, 2);
    CHECK(Near(sample.distance, -2) && Near(sample.normal, {-1, 0}));
    sample = SampleGlassShape({50, 59}, size, square, 2);
    CHECK(Near(sample.distance, -1) && Near(sample.normal, {0, 1}));

    // 반경 20 모서리 바깥 대각선(0, 0): q = (20, 20), 원호 20√2 - 20, 지수 4는 20·2^(1/4) - 20.
    const Vec4 round{20, 20, 20, 20};
    sample = SampleGlassShape({0, 0}, size, round, 2);
    CHECK(Near(sample.distance, 8.284271f) && Near(sample.normal, {-Diagonal, -Diagonal}));
    sample = SampleGlassShape({0, 0}, size, round, 4);
    CHECK(Near(sample.distance, 3.784142f) && Near(sample.normal, {-Diagonal, -Diagonal}));
    // 원호 위 점(오른쪽 아래 모서리 가운데 (80, 40) + 20(cos45°, sin45°))은 거리 0이다.
    sample = SampleGlassShape({80 + 20 * Diagonal, 40 + 20 * Diagonal}, size, round, 2);
    CHECK(Near(sample.distance, 0) && Near(sample.normal, {Diagonal, Diagonal}));
    // 모서리 반경은 사분면마다 다르다(오른쪽 위만 반경 20).
    sample = SampleGlassShape({100, 0}, size, {0, 20, 0, 0}, 2);
    CHECK(Near(sample.distance, 8.284271f));
    sample = SampleGlassShape({0, 0}, size, {0, 20, 0, 0}, 2);
    CHECK(Near(sample.distance, 0));
    // 반경은 짧은 변의 반(30)으로 잘려 캡슐 끝이 경계에 닿는다.
    sample = SampleGlassShape({0, 30}, size, {100, 100, 100, 100}, 2);
    CHECK(Near(sample.distance, 0) && Near(sample.normal, {-1, 0}));

    CHECK(Near(GlassCornerExponent(0), GlassCornerExponentMin));
    CHECK(Near(GlassCornerExponent(1), GlassCornerExponentMax));
    CHECK(Near(GlassCornerExponent(0.6f), 3.8f));
}

// 턱 높이와 굴절 밀림(턱 14, 두께 20): 가장자리 가까이 크고 안쪽으로 0, 굴절률이 크면 커진다.
TEST(UiRender_GlassRefractionMatchesHandValues) {
    CHECK(Near(GlassBezelHeight(1, 20), 20));
    CHECK(Near(GlassBezelHeight(0.5f, 20), 19.679897f));
    CHECK(Near(GlassBezelHeight(0, 20), 0.632456f));
    CHECK(Near(GlassRefractionOffset(-2, 14, 20, 1.5f), 7.217853f, 2.0e-3f));
    CHECK(Near(GlassRefractionOffset(-7, 14, 20, 1.5f), 1.224761f));
    CHECK(Near(GlassRefractionOffset(-7, 14, 20, 2.0f), 1.836267f));
    CHECK(GlassRefractionOffset(-14, 14, 20, 1.5f) == 0);
    CHECK(GlassRefractionOffset(-20, 14, 20, 1.5f) == 0);
    CHECK(GlassRefractionOffset(1, 14, 20, 1.5f) == 0);
    CHECK(GlassRefractionOffset(-2, 14, 20, 1.0f) == 0);
    CHECK(GlassRefractionOffset(-2, 0, 20, 1.5f) == 0);
    CHECK(GlassRefractionOffset(-2, 14, 0, 1.5f) == 0);
    // 턱 안쪽으로 갈수록 줄어든다.
    float previous = GlassRefractionOffset(-0.5f, 14, 20, 1.5f);
    for (float distance = -1.5f; distance > -14; distance -= 1) {
        const float offset = GlassRefractionOffset(distance, 14, 20, 1.5f);
        CHECK(offset <= previous);
        previous = offset;
    }
}

// 빛 225도(왼쪽 위): 왼쪽 가장자리는 빛 쪽, 오른쪽은 반대쪽 세기, 띠 밖·띠 폭 0은 0이다.
TEST(UiRender_GlassRimLightFollowsLightAngle) {
    const Vec2 light = GlassLightDirection(DefaultGlassLightAngle);
    CHECK(Near(light, {-Diagonal, -Diagonal}));
    CHECK(Near(GlassLightDirection(0), {1, 0}));
    CHECK(Near(GlassLightDirection(90), {0, 1}));
    CHECK(Near(GlassRimLight(0, {-1, 0}, light, 1.5f, 0.6f, 0.3f), 0.3f));
    CHECK(Near(GlassRimLight(0, {1, 0}, light, 1.5f, 0.6f, 0.3f), 0.15f));
    CHECK(Near(GlassRimLight(-1.5f, {-1, 0}, light, 1.5f, 0.6f, 0.3f), 0));
    // 띠 가운데(0.75)는 smoothstep 0.5라 반이다.
    CHECK(Near(GlassRimLight(-0.75f, {-1, 0}, light, 1.5f, 0.6f, 0.3f), 0.15f));
    CHECK(GlassRimLight(0, {-1, 0}, light, 0, 0.6f, 0.3f) == 0);
}

// 셰이더 상수는 스타일 값을 UiGlassConstants 자리에 싣는다.
TEST(UiRender_GlassShaderConstantsPackStyle) {
    GlassPaint paint;
    paint.cornerRadius = {1, 2, 3, 4};
    paint.opacity = 0.5f;
    paint.style.cornerSmoothing = 0;
    paint.style.lightAngle = 0;
    const Vec4 screen{0.1f, -0.2f, -1, 1};
    const Vec4 result{8, 4, 0.25f, 0.5f};
    const GlassShaderConstants constants = MakeGlassShaderConstants(screen, result, 2, paint);
    CHECK(constants.screen == screen && constants.resultRect == result);
    CHECK(Near(constants.light.x, 2) && Near(constants.light.y, 1) && Near(constants.light.z, 0));
    CHECK(constants.light.w == DefaultGlassRimWidth);
    CHECK(constants.shape.x == GlassCornerExponentMin && constants.shape.y == 0.5f);
    CHECK(constants.cornerRadius == paint.cornerRadius);
    CHECK(constants.optics == Vec4(DefaultGlassBezelWidth, DefaultGlassThickness,
                                   DefaultGlassRefractiveIndex, DefaultGlassDispersion));
    CHECK(constants.tint == DefaultGlassTint);
    CHECK(constants.color == Vec4(DefaultGlassSaturation, DefaultGlassBrightness,
                                  DefaultGlassRimIntensity, DefaultGlassRimBackIntensity));
}

} // namespace rocks::ui
