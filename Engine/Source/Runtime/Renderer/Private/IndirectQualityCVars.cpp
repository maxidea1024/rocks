#include "IndirectQualityCVars.h"

#include <Config/CVar.h>
#include <Config/CVarGroup.h>
#include <Renderer/RendererSystemSettings.h>

// 간접광과 반사의 품질 묶음이다(Docs/Design/Renderer 37.5q절 — UE BaseScalability.ini
// [GlobalIlluminationQuality@0..Cine]·[ReflectionQuality@0..Cine]). 등급은 Low·Medium·High·Epic·
// Cinematic이고, 항목은 다른 파일이 정의한 변수다.
namespace rocks::render {

namespace radia_cvars_detail {
extern cvar::CVar<bool> EnabledVar;
extern cvar::CVar<int32> AtlasSizeVar;
extern cvar::CVar<float> TexelDensityScaleVar;
extern cvar::CVar<int32> MinResolutionVar;
extern cvar::CVar<int32> MaxResolutionVar;
extern cvar::CVar<float> DirectUpdateFactorVar;
extern cvar::CVar<bool> MeshDistanceFieldsVar;
extern cvar::CVar<float> RadiosityUpdateFactorVar;
extern cvar::CVar<int32> RadiosityProbeSpacingVar;
extern cvar::CVar<int32> RadiosityProbeResolutionVar;
} // namespace radia_cvars_detail

namespace ray_traced_gi_cvars_detail {
extern cvar::CVar<bool> EnabledVar;
} // namespace ray_traced_gi_cvars_detail

namespace radia_probe_cvars_detail {
extern cvar::CVar<int32> DownsampleVar;
extern cvar::CVar<int32> TraceResolutionVar;
extern cvar::CVar<float> MeshTraceDistanceVar;
} // namespace radia_probe_cvars_detail

namespace radia_world_probe_cvars_detail {
extern cvar::CVar<int32> ProbeResolutionVar;
extern cvar::CVar<int32> TraceBudgetVar;
} // namespace radia_world_probe_cvars_detail

namespace radia_occlusion_cvars_detail {
extern cvar::CVar<int32> DownsampleVar;
extern cvar::CVar<int32> SlicesVar;
extern cvar::CVar<float> ForegroundPowerVar;
} // namespace radia_occlusion_cvars_detail

namespace radia_translucency_cvars_detail {
extern cvar::CVar<int32> GridPixelSizeVar;
extern cvar::CVar<bool> TraceVar;
extern cvar::CVar<int32> RaysVar;
extern cvar::CVar<bool> SpatialFilterVar;
extern cvar::CVar<int32> ProbeGridResolutionVar;
extern cvar::CVar<int32> ProbeResolutionVar;
extern cvar::CVar<int32> ProbeTraceBudgetVar;
} // namespace radia_translucency_cvars_detail

namespace renderer_system_cvars_detail {
extern cvar::CVar<int32> SsrQualityVar;
} // namespace renderer_system_cvars_detail

namespace radia_reflection_cvars_detail {
extern cvar::CVar<bool> EnabledVar;
extern cvar::CVar<int32> DownsampleVar;
extern cvar::CVar<float> FoliageMaxRoughnessVar;
extern cvar::CVar<int32> ReconstructionSamplesVar;
extern cvar::CVar<bool> FrontLayerVar;
extern cvar::CVar<bool> FrontLayerAllowedVar;
} // namespace radia_reflection_cvars_detail

namespace indirect_quality_cvars_detail {

namespace scene = radia_cvars_detail;
namespace probe = radia_probe_cvars_detail;
namespace world_probe = radia_world_probe_cvars_detail;
namespace occlusion = radia_occlusion_cvars_detail;
namespace translucency = radia_translucency_cvars_detail;
namespace reflection = radia_reflection_cvars_detail;
namespace ray_traced = ray_traced_gi_cvars_detail;
namespace system = renderer_system_cvars_detail;

constinit cvar::CVarGroup GlobalIlluminationGroup =
    cvar::Group("quality.global_illumination", DefaultIndirectQualityLevel)
        .Help("Global illumination scalability: 0 low (no Radia or ray traced global "
              "illumination), 1 medium, 2 high, 3 epic, 4 "
              "cinematic (UE GlobalIlluminationQuality)")
        .Level(0, {{scene::EnabledVar, false}, {ray_traced::EnabledVar, false}})
        .Level(1, {{scene::EnabledVar, true},
                   {ray_traced::EnabledVar, true},
                   {scene::AtlasSizeVar, 2048},
                   {scene::TexelDensityScaleVar, 50.0f},
                   {scene::MinResolutionVar, 2},
                   {scene::MaxResolutionVar, 256},
                   {scene::DirectUpdateFactorVar, 128.0f},
                   {scene::MeshDistanceFieldsVar, false},
                   {scene::RadiosityUpdateFactorVar, 128.0f},
                   {scene::RadiosityProbeSpacingVar, 4},
                   {scene::RadiosityProbeResolutionVar, 3},
                   {probe::DownsampleVar, 32},
                   {probe::TraceResolutionVar, 8},
                   {probe::MeshTraceDistanceVar, 0.0f},
                   {world_probe::ProbeResolutionVar, 16},
                   {world_probe::TraceBudgetVar, 100},
                   {occlusion::DownsampleVar, 1},
                   {occlusion::SlicesVar, 1},
                   {occlusion::ForegroundPowerVar, 1.5f},
                   {translucency::GridPixelSizeVar, 128},
                   {translucency::TraceVar, false},
                   {translucency::RaysVar, 3},
                   {translucency::SpatialFilterVar, false},
                   {translucency::ProbeGridResolutionVar, 12},
                   {translucency::ProbeResolutionVar, 8},
                   {translucency::ProbeTraceBudgetVar, 30}})
        .Level(2, {{scene::EnabledVar, true},
                   {ray_traced::EnabledVar, true},
                   {scene::AtlasSizeVar, 3584},
                   {scene::TexelDensityScaleVar, 100.0f},
                   {scene::MinResolutionVar, 4},
                   {scene::MaxResolutionVar, 512},
                   {scene::DirectUpdateFactorVar, 64.0f},
                   {scene::MeshDistanceFieldsVar, false},
                   {scene::RadiosityUpdateFactorVar, 128.0f},
                   {scene::RadiosityProbeSpacingVar, 8},
                   {scene::RadiosityProbeResolutionVar, 3},
                   {probe::DownsampleVar, 32},
                   {probe::TraceResolutionVar, 8},
                   {probe::MeshTraceDistanceVar, 0.0f},
                   {world_probe::ProbeResolutionVar, 16},
                   {world_probe::TraceBudgetVar, 100},
                   {occlusion::DownsampleVar, 2},
                   {occlusion::SlicesVar, 2},
                   {occlusion::ForegroundPowerVar, 1.5f},
                   {translucency::GridPixelSizeVar, 64},
                   {translucency::TraceVar, false},
                   {translucency::RaysVar, 3},
                   {translucency::SpatialFilterVar, true},
                   {translucency::ProbeGridResolutionVar, 24},
                   {translucency::ProbeResolutionVar, 8},
                   {translucency::ProbeTraceBudgetVar, 70}})
        .Level(3, {{scene::EnabledVar, true},
                   {ray_traced::EnabledVar, true},
                   {scene::AtlasSizeVar, 4096},
                   {scene::TexelDensityScaleVar, 100.0f},
                   {scene::MinResolutionVar, 2},
                   {scene::MaxResolutionVar, 512},
                   {scene::DirectUpdateFactorVar, 32.0f},
                   {scene::MeshDistanceFieldsVar, true},
                   {scene::RadiosityUpdateFactorVar, 64.0f},
                   {scene::RadiosityProbeSpacingVar, 4},
                   {scene::RadiosityProbeResolutionVar, 4},
                   {probe::DownsampleVar, 16},
                   {probe::TraceResolutionVar, 8},
                   {probe::MeshTraceDistanceVar, 180.0f},
                   {world_probe::ProbeResolutionVar, 32},
                   {world_probe::TraceBudgetVar, 150},
                   {occlusion::DownsampleVar, 1},
                   {occlusion::SlicesVar, 2},
                   {occlusion::ForegroundPowerVar, 1.0f},
                   {translucency::GridPixelSizeVar, 32},
                   {translucency::TraceVar, true},
                   {translucency::RaysVar, 3},
                   {translucency::SpatialFilterVar, true},
                   {translucency::ProbeGridResolutionVar, 24},
                   {translucency::ProbeResolutionVar, 8},
                   {translucency::ProbeTraceBudgetVar, 100}})
        .Level(4, {{scene::EnabledVar, true},
                   {ray_traced::EnabledVar, true},
                   {scene::AtlasSizeVar, 4096},
                   {scene::TexelDensityScaleVar, 100.0f},
                   {scene::MinResolutionVar, 2},
                   {scene::MaxResolutionVar, 512},
                   {scene::DirectUpdateFactorVar, 32.0f},
                   {scene::MeshDistanceFieldsVar, true},
                   {scene::RadiosityUpdateFactorVar, 64.0f},
                   {scene::RadiosityProbeSpacingVar, 4},
                   {scene::RadiosityProbeResolutionVar, 4},
                   {probe::DownsampleVar, 8},
                   {probe::TraceResolutionVar, 16},
                   {probe::MeshTraceDistanceVar, 180.0f},
                   {world_probe::ProbeResolutionVar, 32},
                   {world_probe::TraceBudgetVar, 350},
                   {occlusion::DownsampleVar, 1},
                   {occlusion::SlicesVar, 2},
                   {occlusion::ForegroundPowerVar, 1.0f},
                   {translucency::GridPixelSizeVar, 32},
                   {translucency::TraceVar, true},
                   {translucency::RaysVar, 4},
                   {translucency::SpatialFilterVar, true},
                   {translucency::ProbeGridResolutionVar, 24},
                   {translucency::ProbeResolutionVar, 16},
                   {translucency::ProbeTraceBudgetVar, 350}});

constinit cvar::CVarGroup ReflectionGroup =
    cvar::Group("quality.reflections", DefaultIndirectQualityLevel)
        .Help("Reflection scalability: 0 low and 1 medium (screen space only), 2 high, 3 epic, 4 "
              "cinematic (UE ReflectionQuality)")
        .Level(0, {{system::SsrQualityVar, 0}, {reflection::EnabledVar, false}})
        .Level(1, {{system::SsrQualityVar, 2}, {reflection::EnabledVar, false}})
        .Level(2, {{system::SsrQualityVar, 2},
                   {reflection::EnabledVar, true},
                   {reflection::DownsampleVar, 2},
                   {reflection::FoliageMaxRoughnessVar, 0.2f},
                   {reflection::ReconstructionSamplesVar, 3},
                   {reflection::FrontLayerVar, false},
                   {reflection::FrontLayerAllowedVar, false}})
        .Level(3, {{system::SsrQualityVar, 3},
                   {reflection::EnabledVar, true},
                   {reflection::DownsampleVar, 1},
                   {reflection::FoliageMaxRoughnessVar, 0.4f},
                   {reflection::ReconstructionSamplesVar, 5},
                   {reflection::FrontLayerVar, false},
                   {reflection::FrontLayerAllowedVar, true}})
        .Level(4, {{system::SsrQualityVar, 4},
                   {reflection::EnabledVar, true},
                   {reflection::DownsampleVar, 1},
                   {reflection::FoliageMaxRoughnessVar, 0.4f},
                   {reflection::ReconstructionSamplesVar, 5},
                   {reflection::FrontLayerVar, true},
                   {reflection::FrontLayerAllowedVar, true}});

} // namespace indirect_quality_cvars_detail

Result<void> RegisterIndirectQualityCVars(config::ConfigContext& context) noexcept {
    namespace cvars = indirect_quality_cvars_detail;
    return context.Register(cvars::GlobalIlluminationGroup, cvars::ReflectionGroup);
}

} // namespace rocks::render
