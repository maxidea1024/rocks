#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>
#include <Platform/PlatformMath.h>
#include <Renderer/ReflectionMixing.h>
#include <TestSupport/Test.h>

// 반사 capture와 구운 조명을 섞는 식이다(Docs/Design/Renderer 30.6.8절 RS7e3).
namespace reflection_mixing_tests {
using namespace rocks;

constexpr float Tolerance = 1.0e-5f;

bool Near(float a, float b) noexcept {
    return math::Abs(a - b) <= Tolerance * math::Max(1.0f, math::Abs(b));
}

TEST(ReflectionMixing_CoefficientsFollowSettings) {
    render::ViewReflectionMixingSettings settings;
    const render::ReflectionMixing standard = render::MakeReflectionMixing(settings);
    CHECK(Near(standard.scale, 5.0f));
    CHECK(Near(standard.bias, -0.5f));
    CHECK(standard.largestWeight == 10000.0f);

    settings.enabled = false;
    const render::ReflectionMixing off = render::MakeReflectionMixing(settings);
    CHECK((off.scale == 0.0f && off.bias == 0.0f));
    CHECK(off.largestWeight == 10000.0f);

    settings.enabled = true;
    settings.basedOnRoughness = false;
    const render::ReflectionMixing always = render::MakeReflectionMixing(settings);
    CHECK((always.scale == 0.0f && always.bias == 1.0f));

    settings.basedOnRoughness = true;
    settings.beginRoughness = 0.0f;
    settings.endRoughness = 0.0f;
    const render::ReflectionMixing zero = render::MakeReflectionMixing(settings);
    CHECK((zero.scale == 0.0f && zero.bias == 1.0f));

    // 끝이 시작보다 작아도 나누는 값은 0.001 아래로 내려가지 않는다.
    settings.beginRoughness = 0.5f;
    settings.endRoughness = 0.2f;
    const render::ReflectionMixing step = render::MakeReflectionMixing(settings);
    CHECK((Near(step.scale, 1000.0f) && Near(step.bias, -500.0f)));
}

TEST(ReflectionMixing_WeightMatchesBakedBrightness) {
    render::ViewReflectionMixingSettings settings;
    const render::ReflectionMixing mixing = render::MakeReflectionMixing(settings);
    // 매끈한 표면은 그대로이고 거친 표면은 밝기 비율을 모두 받는다.
    for (const float roughness : {0.0f, 0.1f}) {
        CHECK(Near(render::ReflectionMixingWeight(mixing, 0.25f, 0.5f, roughness), 1.0f));
    }

    for (const float roughness : {0.3f, 1.0f}) {
        CHECK(Near(render::ReflectionMixingWeight(mixing, 0.25f, 0.5f, roughness), 0.5f));
        CHECK(Near(render::ReflectionMixingWeight(mixing, 2.0f, 0.5f, roughness), 4.0f));
        CHECK(Near(render::ReflectionMixingWeight(mixing, 0.0f, 0.5f, roughness), 0.0f));
    }

    // 가운데 roughness는 절반이다.
    CHECK(Near(render::ReflectionMixingWeight(mixing, 0.25f, 0.5f, 0.2f), 0.75f));
    // 검은 capture는 0으로 나누지 않고, 상한이 배율을 막는다.
    CHECK(Near(render::ReflectionMixingWeight(mixing, 0.5f, 0.0f, 1.0f), 5000.0f));
    settings.largestWeight = 1.0f;
    CHECK(Near(
        render::ReflectionMixingWeight(render::MakeReflectionMixing(settings), 2.0f, 0.5f, 1.0f),
        1.0f));

    settings.enabled = false;
    CHECK(render::ReflectionMixingWeight(render::MakeReflectionMixing(settings), 0.0f, 0.5f,
                                         1.0f) == 1.0f);
}

TEST(ReflectionMixing_RejectsInvalidSettings) {
    render::ViewReflectionMixingSettings settings;
    CHECK(render::ValidateReflectionMixingSettings(settings) == nullptr);
    settings.largestWeight = -1.0f;
    CHECK(render::ValidateReflectionMixingSettings(settings) != nullptr);
    settings = {};
    settings.beginRoughness = platform::PlatformMath::Infinity<float>();
    CHECK(render::ValidateReflectionMixingSettings(settings) != nullptr);
}

} // namespace reflection_mixing_tests
