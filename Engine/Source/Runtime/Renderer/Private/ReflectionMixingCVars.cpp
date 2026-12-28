#include "ReflectionMixingCVars.h"

#include <Config/CVar.h>
#include <Renderer/RendererSettings.h>

// 설정 render.reflection_capture.lightmap_*다(Docs/Design/Renderer 30.6.8절 RS7e3 — UE
// r.ReflectionEnvironmentLightmapMixing 등 다섯). 범위 밖 대입은 거부한다.
namespace rocks::render {

namespace reflection_mixing_cvars_detail {

constexpr float MaxMixingRoughness = 1.0f;
constexpr float MaxLargestWeight = 1000000.0f;

constinit CVar<int32> MixingVar =
    cvar::Var("render.reflection_capture.lightmap_mixing", 1)
        .Help("Scale reflection captures so that their average brightness matches the baked "
              "indirect lighting (UE r.ReflectionEnvironmentLightmapMixing).")
        .Range(0, 1);

constinit CVar<int32> BasedOnRoughnessVar =
    cvar::Var("render.reflection_capture.lightmap_mix_based_on_roughness", 1)
        .Help("Mix only on rough surfaces, fading in between the begin and end roughness (UE "
              "r.ReflectionEnvironmentLightmapMixBasedOnRoughness).")
        .Range(0, 1);

constinit CVar<float> BeginRoughnessVar =
    cvar::Var("render.reflection_capture.lightmap_begin_mixing_roughness", 0.1f)
        .Help("Roughness where the mixing starts (UE "
              "r.ReflectionEnvironmentBeginMixingRoughness).")
        .Range(0.0f, MaxMixingRoughness);

constinit CVar<float> EndRoughnessVar =
    cvar::Var("render.reflection_capture.lightmap_end_mixing_roughness", 0.3f)
        .Help("Roughness where the mixing is complete (UE "
              "r.ReflectionEnvironmentEndMixingRoughness).")
        .Range(0.0f, MaxMixingRoughness);

constinit CVar<float> LargestWeightVar =
    cvar::Var("render.reflection_capture.lightmap_mix_largest_weight", 10000.0f)
        .Help("Largest scale the mixing applies to a capture; 1 only darkens captures (UE "
              "r.ReflectionEnvironmentLightmapMixLargestWeight).")
        .Range(0.0f, MaxLargestWeight);

} // namespace reflection_mixing_cvars_detail

Result<void> RegisterReflectionMixingCVars(config::ConfigContext& context) noexcept {
    namespace cvars = reflection_mixing_cvars_detail;
    return context.Register(cvars::MixingVar, cvars::BasedOnRoughnessVar, cvars::BeginRoughnessVar,
                            cvars::EndRoughnessVar, cvars::LargestWeightVar);
}

void FillViewReflectionMixingSettings(ViewReflectionMixingSettings& out) noexcept {
    namespace cvars = reflection_mixing_cvars_detail;
    out.enabled = cvars::MixingVar.Get() != 0;
    out.basedOnRoughness = cvars::BasedOnRoughnessVar.Get() != 0;
    out.beginRoughness = cvars::BeginRoughnessVar.Get();
    out.endRoughness = cvars::EndRoughnessVar.Get();
    out.largestWeight = cvars::LargestWeightVar.Get();
}

} // namespace rocks::render
