#include <Renderer/PathTracing.h>

#include <Renderer/TemporalAA.h>

// PathTracing 누적·리셋 규칙이다(Docs/Design/Renderer 35.2절 RS11b).
namespace rocks::render {

PathTracingSettings PathTracingSettingsOf(const PostSettings& post) noexcept {
    PathTracingSettings settings;
    settings.samplesPerPixel = post.pathTracingSamplesPerPixel;
    settings.maxBounces = post.pathTracingMaxBounces;
    return settings;
}

bool PathTracingShouldReset(const PathTracingAccumulation& accumulation,
                            const PathTracingFrame& frame) noexcept {
    if (!accumulation.valid || frame.cut || frame.forceReset) {
        return true;
    }

    const PathTracingFrame& last = accumulation.last;
    return last.sceneInvalidation != frame.sceneInvalidation ||
           IsLargeCameraMovement(frame.translatedWorldToView, frame.cameraLocation,
                                 last.translatedWorldToView, last.cameraLocation,
                                 PathTracingCameraRotationDegrees, PathTracingCameraTranslation) ||
           frame.viewToClipNoJitter != last.viewToClipNoJitter ||
           frame.viewRectMin != last.viewRectMin || frame.renderSize != last.renderSize ||
           frame.settings.samplesPerPixel != last.settings.samplesPerPixel ||
           frame.settings.maxBounces != last.settings.maxBounces;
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
