#include <Renderer/RendererGpu.h>

#include <Core/Diagnostics/Log.h>
#include <Renderer/Renderer.h>
#include <Renderer/RendererLog.h>
#include <Shared/RadiaLightingLayout.h>

// 렌더러가 surface cache 조명에 장면 표와 view를 잇는(Docs/Design/Renderer 37.5h절) 자리다.
namespace rocks::render {

Result<void> RendererGpu::PrepareRadiaLighting(const SceneGpuFrame& frame,
                                               RenderSceneId scene) noexcept {
    if (!renderer_->Radia().IsActive()) {
        radiaLighting_.Release(frame.retired);
        return Result<void>::Success();
    }

    RadiaSceneBinding tables;
    RadiaSurfaceBinding surface;
    if (!radiaScenes_.FindBinding(scene, frame.number, tables) ||
        !radiaSurfaces_.FindBinding(scene, frame.number, surface)) {
        return Result<void>::Success();
    }

    return radiaLighting_.Prepare(frame, renderer_->Radia().Settings(), tables, surface, scene);
}

Result<void> RendererGpu::AddRadiaLighting(const SceneGpuFrame& frame, RenderSceneId scene,
                                           usize viewIndex, RadiaLightingInputs& inputs) noexcept {
    const RadiaLightingFrame& lighting = renderer_->RadiaLighting();
    if (lighting.views.IsEmpty() || lighting.views[0] != viewIndex ||
        !radiaScenes_.FindBinding(scene, frame.number, inputs.scene) ||
        !radiaSurfaces_.FindBinding(scene, frame.number, inputs.surface)) {
        return Result<void>::Success();
    }

    // 전역 거리장이 아직 없는 view는 추적하지 못하므로 뺀다. 첫 view에 없으면 이번에는 비추지
    // 않는다(광원의 위치가 그 카메라에 상대적이다).
    RadiaLightingView views[RadiaLightingMaxViews];
    usize count = 0;
    for (const uint32 index : lighting.views) {
        const RenderView& view = renderer_->Views()[index].view;
        if (globalDistanceFields_.FindBinding(scene, view.id, views[count].field)) {
            views[count++].view = &view;
        } else if (count == 0) {
            return Result<void>::Success();
        }
    }

    inputs.settings = renderer_->Radia().Settings();
    inputs.views = Span<const RadiaLightingView>(views, count);
    inputs.lights = &lighting.lights;
    inputs.firstClipmapExtent = lighting.firstClipmapExtent;
    // 거리장 객체가 없으면 격자 없이 전역 거리장만 추적한다(그것도 비어 있다).
    if (distanceFields_.FindBinding(scene, inputs.meshFields) &&
        inputs.meshFields.objectCount != 0) {
        inputs.shadowGrids = lighting.shadows.View();
    }

    return radiaLighting_.RecordLighting(frame, inputs, scene);
}

Result<void> RendererGpu::AddRadiaVisualization(const SceneGpuFrame& frame, RenderSceneId scene,
                                                const RenderView& view,
                                                RadiaVisualizeInputs& inputs) noexcept {
    const RendererRadia& radia = renderer_->Radia();
    const bool open = radiaVisualize_.IsOpen() && distanceFieldVisualize_.IsOpen();
    if (!open || radia.FindScene(scene) == nullptr) {
        if (!radiaVisualizeReported_) {
            radiaVisualizeReported_ = true;
            Log::Warning(LogRenderer,
                         "Renderer cannot draw the Radia surface cache: {Reason}; the scene is "
                         "drawn as usual (reported once)",
                         open ? "the scene has no Radia scene (not supported by the device)"
                              : "the engine shader set has no Radia visualization shaders");
        }

        return Result<void>::Success();
    }

    if (!globalDistanceFields_.FindBinding(scene, view.id, inputs.globalField) ||
        !distanceFields_.FindBinding(scene, inputs.meshFields) ||
        !radiaScenes_.FindBinding(scene, frame.number, inputs.scene) ||
        !radiaSurfaces_.FindBinding(scene, frame.number, inputs.surface) ||
        !radiaLighting_.FindBinding(scene, frame.number, inputs.lighting)) {
        return Result<void>::Success();
    }

    auto feedback = RadiaFeedbackFor(frame, scene, view.id);
    if (!feedback) {
        return Result<void>::Failure(feedback.Error());
    }

    inputs.feedback = feedback.Value();
    inputs.mode = view.radiaVisualization;
    inputs.settings = radia.Settings();
    inputs.frameNumber = frame.number;
    inputs.viewRectMin = view.viewRectMin;
    inputs.renderSize = view.renderSize;
    return AddRadiaVisualizePasses(frame.graph, frame.cache, frame.shaders, radiaVisualize_,
                                   distanceFieldVisualize_, inputs);
}

} // namespace rocks::render
