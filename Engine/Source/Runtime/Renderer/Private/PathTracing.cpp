#include <Renderer/PathTracing.h>

#include <Core/Math/MathUtility.h>
#include <Renderer/PostDepthOfField.h>
#include <Renderer/RenderView.h>
#include <Renderer/TemporalAA.h>

// PathTracing 누적·리셋 규칙이다(Docs/Design/Renderer 35.2절 RS11b).
namespace rocks::render {

namespace {

// 시스템 값이 음수면 view의 것이다.
bool SwitchOf(int32 system, bool view) noexcept {
    return system < 0 ? view : system != 0;
}

} // namespace

PathTracingSettings PathTracingSettingsOf(const PostSettings& post,
                                          const PathTracingSystemSettings& system) noexcept {
    PathTracingSettings settings;
    settings.samplesPerPixel = system.samplesPerPixel > 0
                                   ? static_cast<uint32>(system.samplesPerPixel)
                                   : post.pathTracing.samplesPerPixel;
    settings.maxBounces = system.maxBounces >= 0 ? static_cast<uint32>(system.maxBounces)
                                                 : post.pathTracing.maxBounces;
    settings.maxPathIntensity = system.maxPathIntensity >= 0.0f ? system.maxPathIntensity
                                                                : post.pathTracing.maxPathIntensity;
    settings.emissiveMaterials =
        SwitchOf(system.emissiveMaterials, post.pathTracing.emissiveMaterials);
    settings.parts = post.pathTracing.parts;
    settings.filterWidth = system.filterWidth;
    settings.approximateCaustics = system.approximateCaustics;
    settings.maxTransparentLayers =
        system.maxTransparentLayers > 0 ? static_cast<uint32>(system.maxTransparentLayers) : 0u;
    settings.maxSubsurfaceBounces =
        system.maxSubsurfaceBounces > 0 ? static_cast<uint32>(system.maxSubsurfaceBounces) : 0u;
    settings.subsurfaceGuidingRatio = system.subsurfaceGuidingRatio;
    settings.energyConservation = system.energyConservation;
    settings.decalRoughnessCutoff = system.decalRoughnessCutoff;
    settings.skyLightSampling = system.skyLightSampling;
    settings.referenceAtmosphere =
        SwitchOf(system.referenceAtmosphere, post.pathTracing.referenceAtmosphere);
    settings.atmosphereGround = system.atmosphereGround;
    settings.analyticTransmittance = system.analyticTransmittance;
    settings.maxVolumeSteps = static_cast<uint32>(math::Max(system.maxVolumeSteps, 1));
    settings.fogDensityClamp = system.fogDensityClamp;
    settings.volumeLightSampling = system.volumeLightSampling;
    settings.heterogeneousVoxelSize = system.heterogeneousVoxelSize;
    settings.referenceClouds = system.referenceClouds;
    settings.cloudMapResolution = static_cast<uint32>(math::Max(system.cloudMapResolution, 1));
    settings.cloudMapSamples = static_cast<uint32>(math::Max(system.cloudMapSamples, 1));
    settings.cloudOctaves = system.cloudMultipleScattering == 1;
    settings.cloudRoughnessCutoff =
        system.cloudMultipleScattering == 2 ? 1.0f : system.cloudRoughnessCutoff;
    settings.adaptiveErrorThreshold =
        system.adaptiveSampling ? system.adaptiveErrorThreshold : 0.0f;
    return settings;
}

bool PathTracingDenoiserEnabled(const PostSettings& post,
                                const PathTracingSystemSettings& system) noexcept {
    return SwitchOf(system.denoiser, post.pathTracing.denoiser);
}

PathTracingLens PathTracingLensOf(const RenderView& view) noexcept {
    PathTracingLens lens;
    if (!ReferenceDepthOfFieldEnabled(view)) {
        return lens;
    }

    const DepthOfFieldCocModel model = MakeDepthOfFieldCocModel(view);
    const DepthOfFieldPetzvalModel petzval = MakeDepthOfFieldPetzvalModel(view.post.depthOfField);
    lens.radius[1] = 0.5f * model.focalLength / model.fstop;
    lens.radius[0] = lens.radius[1] / model.squeeze;
    lens.focusDistance = model.focusDistance;
    lens.petzvalStrength = petzval.strength;
    lens.petzvalFalloff = petzval.falloff;
    lens.petzvalBoxExtents[0] = petzval.boxExtents[0];
    lens.petzvalBoxExtents[1] = petzval.boxExtents[1];
    lens.petzvalBoxRadius = petzval.boxRadius;
    return lens;
}

PathTracingHoldoutSettings PathTracingHoldoutOf(uint32 viewFlags,
                                                bool heterogeneousVolumeHoldout) noexcept {
    const auto has = [viewFlags](uint32 flag) noexcept { return (viewFlags & flag) != 0; };
    const bool primitives = has(ViewFlagPrimitiveAlphaHoldout);
    PathTracingHoldoutSettings holdout;
    holdout.active = has(ViewFlagPropagateAlpha);
    holdout.fog = primitives && has(ViewFlagHeightFogHoldout);
    holdout.atmosphere = primitives && has(ViewFlagSkyAtmosphereHoldout);
    holdout.clouds = primitives && has(ViewFlagVolumetricCloudHoldout);
    holdout.heterogeneous = primitives && heterogeneousVolumeHoldout;
    return holdout;
}

ViewDesc PathTracingViewOf(const ViewDesc& view, const PathTracingSystemSettings& system) noexcept {
    ViewDesc lowered = view;
    lowered.viewMode = RenderViewMode::Lit;
    lowered.post.dynamicGlobalIlluminationMethod = DynamicGiMethod::None;
    lowered.post.reflectionMethod = ReflectionMethod::None;
    lowered.post.ambientOcclusionIntensity = 0.0f;
    lowered.post.antiAliasing = AntiAliasingMethod::None;
    lowered.post.pathTracing.referenceDepthOfField =
        SwitchOf(system.referenceDepthOfField, view.post.pathTracing.referenceDepthOfField);
    lowered.post.pathTracing.referenceAtmosphere =
        SwitchOf(system.referenceAtmosphere, view.post.pathTracing.referenceAtmosphere);
    lowered.motionBlur = false;
    lowered.subsurfaceEnable = false;
    // 그리지 않는 것을 보여 주는 화면이다.
    lowered.visualizeMotionBlur = false;
    lowered.visualizeReprojection = false;
    lowered.visualizeSuperResolution = false;
    lowered.radiaVisualization = RadiaVisualization::None;
    lowered.polyteVisualization = PolyteVisualization::None;
    lowered.virtualShadowVisualization = VirtualShadowVisualization::None;
    lowered.layeredVisualization = LayeredVisualization::None;
    return lowered;
}

bool PathTracingShouldReset(const PathTracingAccumulation& accumulation,
                            const PathTracingFrame& frame) noexcept {
    if (!accumulation.valid || frame.cut || frame.forceReset) {
        return true;
    }

    const PathTracingFrame& last = accumulation.last;
    return last.sceneInvalidation != frame.sceneInvalidation || last.contents != frame.contents ||
           IsLargeCameraMovement(frame.translatedWorldToView, frame.cameraLocation,
                                 last.translatedWorldToView, last.cameraLocation,
                                 PathTracingCameraRotationDegrees, PathTracingCameraTranslation) ||
           frame.viewToClipNoJitter != last.viewToClipNoJitter ||
           frame.viewRectMin != last.viewRectMin || frame.renderSize != last.renderSize ||
           frame.settings != last.settings;
}

uint32 AdvancePathTracingAccumulation(PathTracingAccumulation& accumulation,
                                      const PathTracingFrame& frame) noexcept {
    if (PathTracingShouldReset(accumulation, frame)) {
        accumulation.sampleIndex = 0;
    }

    accumulation.valid = true;
    accumulation.last = frame;
    const uint32 sample = accumulation.sampleIndex;
    if (accumulation.sampleIndex < frame.settings.samplesPerPixel) {
        ++accumulation.sampleIndex;
    }

    return sample;
}

} // namespace rocks::render
