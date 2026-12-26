#include <Renderer/PathTracing.h>

#include <Renderer/TemporalAA.h>

// PathTracing 누적·리셋 규칙이다(Docs/Design/Renderer 35.2절 RS11b).
namespace rocks::render {

PathTracingSettings PathTracingSettingsOf(const PostSettings& post,
                                          const PathTracingSystemSettings& system) noexcept {
    PathTracingSettings settings;
    settings.samplesPerPixel = system.samplesPerPixel > 0
                                   ? static_cast<uint32>(system.samplesPerPixel)
                                   : post.pathTracingSamplesPerPixel;
    settings.maxBounces = system.maxBounces >= 0 ? static_cast<uint32>(system.maxBounces)
                                                 : post.pathTracingMaxBounces;
    settings.filterWidth = system.filterWidth;
    settings.maxPathIntensity = system.maxPathIntensity;
    settings.approximateCaustics = system.approximateCaustics;
    settings.maxTransparentLayers =
        system.maxTransparentLayers > 0 ? static_cast<uint32>(system.maxTransparentLayers) : 0u;
    settings.decalRoughnessCutoff = system.decalRoughnessCutoff;
    settings.skyLightSampling = system.skyLightSampling;
    return settings;
}

ViewDesc PathTracingViewOf(const ViewDesc& view) noexcept {
    ViewDesc lowered = view;
    lowered.viewMode = RenderViewMode::Lit;
    lowered.post.dynamicGlobalIlluminationMethod = DynamicGiMethod::None;
    lowered.post.reflectionMethod = ReflectionMethod::None;
    lowered.post.ambientOcclusionIntensity = 0.0f;
    lowered.post.antiAliasing = AntiAliasingMethod::None;
    lowered.motionBlur = false;
    lowered.subsurfaceEnable = false;
    // 그리지 않는 것을 보여 주는 화면이다.
    lowered.visualizeMotionBlur = false;
    lowered.visualizeReprojection = false;
    lowered.visualizeSuperResolution = false;
    lowered.radiaVisualization = RadiaVisualization::None;
    lowered.polyteVisualization = PolyteVisualization::None;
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
