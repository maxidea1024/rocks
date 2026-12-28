#include <Core/Math/MathUtility.h>
#include <Renderer/ReflectionMixing.h>

// 반사 capture와 구운 조명을 섞는 CPU 식이다(Docs/Design/Renderer 30.6.8절 RS7e3).
namespace rocks::render {

namespace reflection_mixing_detail {

// UE가 나누기 전에 두는 아래 한계다(roughness 범위와 평균 밝기).
constexpr float MinRoughnessRange = 0.001f;
constexpr float MinAverageBrightness = 0.0001f;

} // namespace reflection_mixing_detail

const char*
ValidateReflectionMixingSettings(const ViewReflectionMixingSettings& settings) noexcept {
    if (!math::IsFinite(settings.beginRoughness) || !math::IsFinite(settings.endRoughness)) {
        return "reflectionMixingSettings roughness range must be finite";
    }

    if (!math::IsFinite(settings.largestWeight) || settings.largestWeight < 0.0f) {
        return "reflectionMixingSettings.largestWeight must be finite and not negative";
    }

    return nullptr;
}

ReflectionMixing MakeReflectionMixing(const ViewReflectionMixingSettings& settings) noexcept {
    using namespace reflection_mixing_detail;

    ReflectionMixing mixing;
    mixing.largestWeight = settings.largestWeight;
    if (!settings.enabled) {
        return mixing;
    }

    if (!settings.basedOnRoughness ||
        (settings.beginRoughness == 0.0f && settings.endRoughness == 0.0f)) {
        mixing.bias = 1.0f;
        return mixing;
    }

    mixing.scale =
        1.0f / math::Max(settings.endRoughness - settings.beginRoughness, MinRoughnessRange);
    mixing.bias = -settings.beginRoughness * mixing.scale;
    return mixing;
}

float ReflectionMixingWeight(const ReflectionMixing& mixing, float indirectIrradiance,
                             float averageBrightness, float roughness) noexcept {
    using namespace reflection_mixing_detail;

    const float ramp = math::Clamp(roughness * mixing.scale + mixing.bias, 0.0f, 1.0f);
    const float amount = ramp * ramp * (3.0f - 2.0f * ramp);
    const float weight =
        math::Min(indirectIrradiance / math::Max(averageBrightness, MinAverageBrightness),
                  mixing.largestWeight);
    return 1.0f + (weight - 1.0f) * amount;
}

} // namespace rocks::render
