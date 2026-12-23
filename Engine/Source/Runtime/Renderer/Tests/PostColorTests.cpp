#include <Core/Math/MathUtility.h>
#include <Platform/PlatformMath.h>
#include <RenderData/PostSettings.h>
#include <RenderData/ViewDesc.h>
#include <Renderer/PostColor.h>
#include <TestSupport/Test.h>

// 색 보정·톤 매핑 방식의 설정 규칙 시험이다(Docs/Design/Renderer 51.8절 PP5a — UE
// PostProcessCombineLUTs.cpp·SceneView.cpp). LUT의 값은 Sandbox PostColor self-test가 본다.
using namespace rocks;

namespace post_color_tests_file {

namespace {

bool Near(double actual, double expected, double tolerance = 1.0e-5) noexcept {
    return math::Abs(actual - expected) <= tolerance * math::Max(1.0, math::Abs(expected));
}

render::RenderTextureRef Texture(uint32 slot) noexcept {
    render::RenderTextureRef texture;
    texture.slot = SlotHandle{slot, 1};
    return texture;
}

const char* Validate(const render::ViewColorSettings& settings,
                     const render::PostColorSettings& color = {},
                     const render::ViewFade& fade = {}) noexcept {
    return render::ValidateColorSettings(settings, fade, color);
}

} // namespace

// 방식은 CVar가 덮어쓴다. BT.1886 자동 값은 CVar가 아니라 view 설정의 방식을 따른다.
TEST(Renderer_PostColorMethodSelection) {
    render::PostColorSettings color;
    render::ViewColorSettings view;
    CHECK(render::EffectiveTonemappingMethod(color, view) == render::TonemappingMethod::Filmic);
    CHECK(!render::UsesRec1886Display(color, view));
    color.tonemappingMethod = render::TonemappingMethod::StandardAces;
    CHECK(render::EffectiveTonemappingMethod(color, view) ==
          render::TonemappingMethod::StandardAces);
    CHECK(render::UsesRec1886Display(color, view));
    view.tonemappingMethod = 0;
    CHECK(render::EffectiveTonemappingMethod(color, view) == render::TonemappingMethod::Filmic);
    CHECK(render::UsesRec1886Display(color, view));
    view.sdrInverseEotf = 0;
    CHECK(!render::UsesRec1886Display(color, view));
    view.sdrInverseEotf = 1;
    CHECK(render::UsesRec1886Display(render::PostColorSettings{}, view));
}

// 6500 K와 tint 0은 항등이다. 두 방법은 서로의 역이고 색온도가 높으면 화면이 따뜻하다.
TEST(Renderer_PostColorWhiteBalance) {
    render::PostColorSettings color;
    CHECK(!render::HasWhiteBalance(color));
    color.whiteTemperature = 9000.0f;
    color.whiteTint = 0.5f;
    CHECK(render::HasWhiteBalance(color));
    const render::ColorMatrix balance = render::WhiteBalanceMatrix(color);
    color.temperatureMethod = render::TemperatureMethod::ColorTemperature;
    const render::ColorMatrix product =
        render::MultiplyColor(balance, render::WhiteBalanceMatrix(color));
    for (uint32 row = 0; row < 3; ++row) {
        for (uint32 column = 0; column < 3; ++column) {
            CHECK(Near(product.m[row][column], row == column ? 1.0 : 0.0, 1.0e-9));
        }
    }

    render::PostColorSettings warm;
    warm.whiteTemperature = 10000.0f;
    double white[3];
    render::TransformColor(render::WhiteBalanceMatrix(warm), {1.0, 1.0, 1.0}, white);
    CHECK(white[0] > 1.0);
    CHECK(white[2] < 1.0);
    warm.whiteTemperature = 3000.0f;
    render::TransformColor(render::WhiteBalanceMatrix(warm), {1.0, 1.0, 1.0}, white);
    CHECK(white[0] < 1.0);
    CHECK(white[2] > 1.0);

    // 양의 tint는 초록을 줄여 자홍으로, 음의 tint는 초록으로 기운다.
    render::PostColorSettings tint;
    tint.whiteTint = 0.5f;
    render::TransformColor(render::WhiteBalanceMatrix(tint), {1.0, 1.0, 1.0}, white);
    CHECK(white[1] < white[0]);
    CHECK(white[1] < white[2]);
    tint.whiteTint = -0.5f;
    render::TransformColor(render::WhiteBalanceMatrix(tint), {1.0, 1.0, 1.0}, white);
    CHECK(white[1] > white[0]);
    CHECK(white[1] > white[2]);
}

// 이차식은 0·0.5·1을 설정한 세 값으로 보낸다. 기본은 항등이다.
TEST(Renderer_PostColorMapping) {
    const render::ColorPolynomial identity = render::MappingPolynomial(render::ViewColorSettings{});
    CHECK(identity.a == 0.0f);
    CHECK(identity.b == 1.0f);
    CHECK(identity.c == 0.0f);
    render::ViewColorSettings settings;
    settings.colorMin = 0.125f;
    settings.colorMid = 0.375f;
    settings.colorMax = 2.0f;
    const render::ColorPolynomial mapped = render::MappingPolynomial(settings);
    const auto evaluate = [&mapped](float x) noexcept {
        return (mapped.a * x + mapped.b) * x + mapped.c;
    };
    CHECK(Near(evaluate(0.0f), 0.125));
    CHECK(Near(evaluate(0.5f), 0.375));
    CHECK(Near(evaluate(1.0f), 2.0));
}

// 구간의 보정에 전체 보정과 넷째 값을 곱하고 offset만 더한다. gamma 0은 유한한 값이 된다.
TEST(Renderer_PostColorGradeFactors) {
    render::PostColorSettings color;
    CHECK(!render::HasColorGrades(color));
    color.midtones.offset[3] = 0.5f;
    CHECK(render::HasColorGrades(color));
    render::ColorGradeRange range;
    render::ColorGradeRange global;
    range.saturation[0] = 0.5f;
    range.saturation[3] = 3.0f;
    global.saturation[0] = 2.0f;
    global.saturation[3] = 0.25f;
    range.gamma[1] = 2.0f;
    global.gamma[3] = 2.0f;
    range.gain[2] = 0.0f;
    range.offset[0] = 0.125f;
    range.offset[3] = 0.25f;
    global.offset[0] = -0.5f;
    global.offset[3] = 1.0f;
    const render::ColorGradeFactors factors = render::CombineColorGrades(range, global);
    CHECK(Near(factors.saturation[0], 0.75));
    CHECK(Near(factors.saturation[1], 0.75));
    CHECK(Near(factors.contrast[2], 1.0));
    CHECK(Near(factors.inverseGamma[0], 0.5));
    CHECK(Near(factors.inverseGamma[1], 0.25));
    CHECK(factors.gain[2] == 0.0f);
    CHECK(Near(factors.offset[0], 0.875));
    CHECK(Near(factors.offset[1], 1.25));
    range.gamma[0] = 0.0f;
    CHECK(math::IsFinite(render::CombineColorGrades(range, global).inverseGamma[0]));
}

// LUT를 섞으면 앞의 가중이 줄고, 끝까지 섞으면 하나만 남는다(UE LerpTo).
TEST(Renderer_PostColorBlendLuts) {
    render::PostColorSettings color;
    render::BlendColorGradingLut(color, Texture(1), 0.5f);
    CHECK(color.gradingLutCount == 1);
    CHECK(Near(color.neutralLutWeight, 0.5));
    render::BlendColorGradingLut(color, Texture(2), 0.5f);
    CHECK(color.gradingLutCount == 2);
    CHECK(Near(color.gradingLuts[0].weight, 0.25));
    CHECK(Near(color.gradingLuts[1].weight, 0.5));
    // 있는 텍스처는 가중만 더한다. 빈 텍스처는 원래 색이다.
    render::BlendColorGradingLut(color, Texture(1), 0.5f);
    CHECK(color.gradingLutCount == 2);
    CHECK(Near(color.gradingLuts[0].weight, 0.625));
    render::BlendColorGradingLut(color, render::RenderTextureRef{}, 0.5f);
    CHECK(Near(color.neutralLutWeight, 0.0625 + 0.5));
    // 0과 NaN은 아무것도 바꾸지 않는다.
    const render::PostColorSettings before = color;
    render::BlendColorGradingLut(color, Texture(3), 0.0f);
    render::BlendColorGradingLut(color, Texture(3), platform::PlatformMath::QuietNaN<float>());
    CHECK(color == before);
    render::BlendColorGradingLut(color, Texture(3), 1.0f);
    CHECK(color.gradingLutCount == 1);
    CHECK(color.gradingLuts[0].texture == Texture(3));
    CHECK(color.gradingLuts[0].weight == 1.0f);
    CHECK(color.neutralLutWeight == 0.0f);
}

// 자리가 차면 가장 가벼운 LUT를 버린다. 그보다도 가벼우면 새것을 버린다.
TEST(Renderer_PostColorBlendLutsFull) {
    render::PostColorSettings color;
    for (uint32 index = 0; index < render::PostColorSettings::MaxGradingLuts; ++index) {
        color.gradingLuts[index] = render::ColorGradingLut{Texture(index + 1), 0.125f};
    }

    color.gradingLuts[3].weight = 0.0625f;
    color.gradingLutCount = render::PostColorSettings::MaxGradingLuts;
    const render::PostColorSettings full = color;
    render::BlendColorGradingLut(color, Texture(20), 0.5f);
    CHECK(color.gradingLutCount == render::PostColorSettings::MaxGradingLuts);
    CHECK(color.gradingLuts[3].texture == Texture(20));
    color = full;
    render::BlendColorGradingLut(color, Texture(20), 0.01f);
    CHECK(color.gradingLuts[3].texture == Texture(4));
}

// 그릴 것은 무거운 순서로 넷이고 가중의 합은 1이다. 너무 가벼운 것은 버린다.
TEST(Renderer_PostColorSelectLuts) {
    render::PostColorSettings color;
    CHECK(render::SelectGradingLuts(color).count == 0);
    CHECK(render::SelectGradingLuts(color).neutralWeight == 1.0f);
    constexpr float Weights[] = {0.05f, 0.3f, 0.001f, 0.2f, 0.1f, 0.15f};
    for (const float weight : Weights) {
        color.gradingLuts[color.gradingLutCount] =
            render::ColorGradingLut{Texture(color.gradingLutCount + 1), weight};
        ++color.gradingLutCount;
    }

    color.neutralLutWeight = 0.2f;
    render::GradingLutSelection selection = render::SelectGradingLuts(color);
    CHECK(selection.count == 4);
    CHECK(selection.luts[0].texture == Texture(2));
    CHECK(selection.luts[1].texture == Texture(4));
    CHECK(selection.luts[2].texture == Texture(6));
    CHECK(selection.luts[3].texture == Texture(5));
    float sum = selection.neutralWeight;
    for (uint32 index = 0; index < selection.count; ++index) {
        sum += selection.luts[index].weight;
    }

    CHECK(Near(sum, 1.0));
    CHECK(Near(selection.luts[0].weight, 0.3 / 0.95));

    // 모두 0에 가까우면 LUT를 쓰지 않는다.
    render::PostColorSettings empty;
    empty.neutralLutWeight = 0.0f;
    CHECK(render::SelectGradingLuts(empty).neutralWeight == 1.0f);
}

// 범위 밖 설정과 유한하지 않은 값은 거부한다.
TEST(Renderer_PostColorValidation) {
    CHECK(Validate(render::ViewColorSettings{}) == nullptr);
    const auto rejects = [](void (*change)(render::ViewColorSettings&)) noexcept {
        render::ViewColorSettings settings;
        change(settings);
        return Validate(settings) != nullptr;
    };
    CHECK(rejects([](render::ViewColorSettings& s) { s.colorMin = -11.0f; }));
    CHECK(rejects([](render::ViewColorSettings& s) {
        s.colorMid = platform::PlatformMath::QuietNaN<float>();
    }));
    CHECK(rejects([](render::ViewColorSettings& s) { s.lutSize = 15; }));
    CHECK(rejects([](render::ViewColorSettings& s) { s.innerLutSize = 129; }));
    CHECK(rejects([](render::ViewColorSettings& s) { s.lutShaper = 2; }));
    CHECK(rejects([](render::ViewColorSettings& s) { s.tonemappingMethod = 2; }));
    CHECK(rejects([](render::ViewColorSettings& s) { s.sdrInverseEotf = -2; }));
    CHECK(rejects([](render::ViewColorSettings& s) { s.acesVersion = 3; }));
    CHECK(rejects([](render::ViewColorSettings& s) { s.acesSceneColorMultiplier = 0.0f; }));
    CHECK(rejects([](render::ViewColorSettings& s) { s.acesGamutCompression = 1.5f; }));

    render::ViewFade fade;
    fade.overlayColor[3] = platform::PlatformMath::QuietNaN<float>();
    CHECK(Validate(render::ViewColorSettings{}, render::PostColorSettings{}, fade) != nullptr);
    render::PostColorSettings color;
    color.whiteTemperature = 0.0f;
    CHECK(Validate(render::ViewColorSettings{}, color) != nullptr);
    color = {};
    color.shadows.gain[1] = platform::PlatformMath::QuietNaN<float>();
    CHECK(Validate(render::ViewColorSettings{}, color) != nullptr);
    color = {};
    color.gradingLutCount = render::PostColorSettings::MaxGradingLuts + 1;
    CHECK(Validate(render::ViewColorSettings{}, color) != nullptr);
    color = {};
    color.gradingLuts[0] = render::ColorGradingLut{Texture(1), -0.5f};
    color.gradingLutCount = 1;
    CHECK(Validate(render::ViewColorSettings{}, color) != nullptr);
}

// CVar로 끄면 색 설정이 기본이 되고 LUT 텍스처는 남는다. show flag를 끄면 LUT 텍스처도 없다.
TEST(Renderer_PostColorResolve) {
    render::ViewDesc desc;
    render::PostSettings changed;
    changed.color.whiteTemperature = 4000.0f;
    changed.color.tonemappingMethod = render::TonemappingMethod::StandardAces;
    changed.filmSlope = 0.5f;
    changed.expandGamut = 0.25f;
    render::BlendColorGradingLut(changed.color, Texture(1), 0.75f);
    render::PostSettings post = changed;
    render::ResolveColorSettings(desc, post);
    CHECK(post.color == changed.color);
    CHECK(post.filmSlope == 0.5f);

    desc.colorSettings.grading = false;
    render::ResolveColorSettings(desc, post);
    CHECK(post.color.whiteTemperature == render::PostColorSettings::DefaultWhiteTemperature);
    CHECK(post.color.tonemappingMethod == render::TonemappingMethod::Filmic);
    CHECK(post.color.gradingLutCount == 1);
    CHECK(Near(post.color.neutralLutWeight, 0.25));
    CHECK(post.filmSlope == render::PostSettings::DefaultFilmSlope);
    CHECK(post.expandGamut == render::PostSettings::DefaultExpandGamut);

    desc.colorSettings.grading = true;
    desc.colorGrading = false;
    post = changed;
    render::ResolveColorSettings(desc, post);
    CHECK(post.color == render::PostColorSettings{});
}

} // namespace post_color_tests_file
