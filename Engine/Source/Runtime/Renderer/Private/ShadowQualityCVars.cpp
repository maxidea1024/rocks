#include "ShadowQualityCVars.h"

#include <Config/CVar.h>
#include <Config/CVarGroup.h>
#include <Renderer/RendererSystemSettings.h>
#include <Renderer/ShadowSetup.h>

// 그림자의 품질 묶음이다(Docs/Design/VirtualShadows 13.5절 — UE BaseScalability.ini
// [ShadowQuality@0..Cine]). 항목은 다른 파일이 정의한 변수다. 안개를 끈 등급에는 안개 격자의 값을
// 넣지 않는다.
namespace rocks::render {

namespace renderer_system_cvars_detail {
extern cvar::CVar<int32> ShadowQualityVar;
extern cvar::CVar<int32> CsmMaxCascadesVar;
extern cvar::CVar<int32> MaxResolutionVar;
extern cvar::CVar<int32> CsmMaxResolutionVar;
extern cvar::CVar<float> CasterRadiusThresholdVar;
extern cvar::CVar<float> DistanceScaleVar;
extern cvar::CVar<float> CsmTransitionScaleVar;
extern cvar::CVar<float> ObjectPreshadowResolutionFactorVar;
} // namespace renderer_system_cvars_detail

namespace virtual_shadow_cvars_detail {
extern cvar::CVar<int32> MaxPagesVar;
extern cvar::CVar<float> DirectionalBiasVar;
extern cvar::CVar<float> DirectionalMovingBiasVar;
extern cvar::CVar<float> LocalBiasVar;
extern cvar::CVar<float> LocalMovingBiasVar;
extern cvar::CVar<int32> DirectionalRaysVar;
extern cvar::CVar<int32> DirectionalSamplesVar;
extern cvar::CVar<int32> LocalRaysVar;
extern cvar::CVar<int32> LocalSamplesVar;
} // namespace virtual_shadow_cvars_detail

namespace renderer_settings_detail {
extern cvar::CVar<int32> VolumetricFogVar;
extern cvar::CVar<int32> VolumetricFogGridPixelSizeVar;
extern cvar::CVar<int32> VolumetricFogGridSizeZVar;
extern cvar::CVar<int32> VolumetricFogHistoryMissSupersampleCountVar;
} // namespace renderer_settings_detail

namespace shadow_quality_cvars_detail {

namespace shadow = renderer_system_cvars_detail;
namespace virtual_shadow = virtual_shadow_cvars_detail;
namespace fog = renderer_settings_detail;

constexpr int32 Cascades = static_cast<int32>(MaxShadowCascades);

constinit cvar::CVarGroup ShadowGroup =
    cvar::Group("quality.shadow", DefaultQualityGroupLevel)
        .Help("Shadow scalability: 0 low (no dynamic shadows or volumetric fog), 1 medium (one "
              "cascade, no volumetric fog), 2 high, 3 epic, 4 cinematic (UE ShadowQuality)")
        .Level(0, {{shadow::ShadowQualityVar, 0},
                   {shadow::CsmMaxCascadesVar, 1},
                   {shadow::MaxResolutionVar, 512},
                   {shadow::CsmMaxResolutionVar, 512},
                   {shadow::CasterRadiusThresholdVar, 0.06f},
                   {shadow::DistanceScaleVar, 0.6f},
                   {shadow::CsmTransitionScaleVar, 0.0f},
                   {shadow::ObjectPreshadowResolutionFactorVar, 0.5f},
                   {fog::VolumetricFogVar, 0},
                   {virtual_shadow::MaxPagesVar, 512},
                   {virtual_shadow::DirectionalBiasVar, 0.0f},
                   {virtual_shadow::DirectionalMovingBiasVar, 0.0f},
                   {virtual_shadow::LocalBiasVar, 1.0f},
                   {virtual_shadow::LocalMovingBiasVar, 2.0f},
                   {virtual_shadow::DirectionalRaysVar, 0},
                   {virtual_shadow::DirectionalSamplesVar, 2},
                   {virtual_shadow::LocalRaysVar, 0},
                   {virtual_shadow::LocalSamplesVar, 2}})
        .Level(1, {{shadow::ShadowQualityVar, 3},
                   {shadow::CsmMaxCascadesVar, 1},
                   {shadow::MaxResolutionVar, 1024},
                   {shadow::CsmMaxResolutionVar, 1024},
                   {shadow::CasterRadiusThresholdVar, 0.05f},
                   {shadow::DistanceScaleVar, 0.7f},
                   {shadow::CsmTransitionScaleVar, 0.25f},
                   {shadow::ObjectPreshadowResolutionFactorVar, 0.5f},
                   {fog::VolumetricFogVar, 0},
                   {virtual_shadow::MaxPagesVar, 512},
                   {virtual_shadow::DirectionalBiasVar, 0.0f},
                   {virtual_shadow::DirectionalMovingBiasVar, 0.0f},
                   {virtual_shadow::LocalBiasVar, 1.0f},
                   {virtual_shadow::LocalMovingBiasVar, 2.0f},
                   {virtual_shadow::DirectionalRaysVar, 4},
                   {virtual_shadow::DirectionalSamplesVar, 2},
                   {virtual_shadow::LocalRaysVar, 4},
                   {virtual_shadow::LocalSamplesVar, 2}})
        .Level(2, {{shadow::ShadowQualityVar, 5},
                   {shadow::CsmMaxCascadesVar, 4},
                   {shadow::MaxResolutionVar, 1024},
                   {shadow::CsmMaxResolutionVar, 2048},
                   {shadow::CasterRadiusThresholdVar, 0.04f},
                   {shadow::DistanceScaleVar, 0.85f},
                   {shadow::CsmTransitionScaleVar, 0.8f},
                   {shadow::ObjectPreshadowResolutionFactorVar, 0.5f},
                   {fog::VolumetricFogVar, 1},
                   {fog::VolumetricFogGridPixelSizeVar, 16},
                   {fog::VolumetricFogGridSizeZVar, 64},
                   {fog::VolumetricFogHistoryMissSupersampleCountVar, 4},
                   {virtual_shadow::MaxPagesVar, 2048},
                   {virtual_shadow::DirectionalBiasVar, 0.0f},
                   {virtual_shadow::DirectionalMovingBiasVar, 0.0f},
                   {virtual_shadow::LocalBiasVar, 0.0f},
                   {virtual_shadow::LocalMovingBiasVar, 1.0f},
                   {virtual_shadow::DirectionalRaysVar, 8},
                   {virtual_shadow::DirectionalSamplesVar, 4},
                   {virtual_shadow::LocalRaysVar, 4},
                   {virtual_shadow::LocalSamplesVar, 4}})
        .Level(3, {{shadow::ShadowQualityVar, 5},
                   {shadow::CsmMaxCascadesVar, Cascades},
                   {shadow::MaxResolutionVar, 2048},
                   {shadow::CsmMaxResolutionVar, 2048},
                   {shadow::CasterRadiusThresholdVar, 0.01f},
                   {shadow::DistanceScaleVar, 1.0f},
                   {shadow::CsmTransitionScaleVar, 1.0f},
                   {shadow::ObjectPreshadowResolutionFactorVar, 1.0f},
                   {fog::VolumetricFogVar, 1},
                   {fog::VolumetricFogGridPixelSizeVar, 8},
                   {fog::VolumetricFogGridSizeZVar, 128},
                   {fog::VolumetricFogHistoryMissSupersampleCountVar, 4},
                   {virtual_shadow::MaxPagesVar, 4096},
                   {virtual_shadow::DirectionalBiasVar, -1.5f},
                   {virtual_shadow::DirectionalMovingBiasVar, -1.5f},
                   {virtual_shadow::LocalBiasVar, 0.0f},
                   {virtual_shadow::LocalMovingBiasVar, 1.0f},
                   {virtual_shadow::DirectionalRaysVar, 8},
                   {virtual_shadow::DirectionalSamplesVar, 4},
                   {virtual_shadow::LocalRaysVar, 8},
                   {virtual_shadow::LocalSamplesVar, 4}})
        .Level(4, {{shadow::ShadowQualityVar, 5},
                   {shadow::CsmMaxCascadesVar, Cascades},
                   {shadow::MaxResolutionVar, 4096},
                   {shadow::CsmMaxResolutionVar, 4096},
                   {shadow::CasterRadiusThresholdVar, 0.0f},
                   {shadow::DistanceScaleVar, 1.0f},
                   {shadow::CsmTransitionScaleVar, 1.0f},
                   {shadow::ObjectPreshadowResolutionFactorVar, 1.0f},
                   {fog::VolumetricFogVar, 1},
                   {fog::VolumetricFogGridPixelSizeVar, 4},
                   {fog::VolumetricFogGridSizeZVar, 128},
                   {fog::VolumetricFogHistoryMissSupersampleCountVar, 16},
                   {virtual_shadow::MaxPagesVar, 8192},
                   {virtual_shadow::DirectionalBiasVar, -1.5f},
                   {virtual_shadow::DirectionalMovingBiasVar, -1.5f},
                   {virtual_shadow::LocalBiasVar, 0.0f},
                   {virtual_shadow::LocalMovingBiasVar, 0.0f},
                   {virtual_shadow::DirectionalRaysVar, 16},
                   {virtual_shadow::DirectionalSamplesVar, 8},
                   {virtual_shadow::LocalRaysVar, 16},
                   {virtual_shadow::LocalSamplesVar, 8}});

} // namespace shadow_quality_cvars_detail

Result<void> RegisterShadowQualityCVars(config::ConfigContext& context) noexcept {
    return context.Register(shadow_quality_cvars_detail::ShadowGroup);
}

} // namespace rocks::render
