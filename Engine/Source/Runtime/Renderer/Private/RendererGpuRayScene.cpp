#include <Renderer/RendererGpu.h>

#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Move.h>
#include <Renderer/Renderer.h>
#include <Renderer/RendererLog.h>
#include <Renderer/RendererRayScenes.h>
#include <Renderer/SceneGpuFrame.h>

// 하드웨어 광선 추적 장면을 렌더러의 view에 잇는 자리다(Docs/Design/RayScene 4장).
namespace rocks::render {

namespace {

// 셰이더가 없거나(옛 쿠킹, D3D11·OpenGL) 장치가 광선 추적을 받지 않으면 닫힌 채 둔다.
void ReportRaySceneOpen(const Result<void>& opened, const char* what) noexcept {
    if (!opened && opened.Error() != ErrorCode::NotFound &&
        opened.Error() != ErrorCode::Unsupported) {
        Log::Error(LogRenderer, "The {What} shaders could not be opened: {Error}", what,
                   ErrorCodeName(opened.Error()));
    }
}

} // namespace

void RendererGpu::OpenRayScene(ShaderSet& shaders, const SharedConstantSlotTable& slots) noexcept {
    RaySceneShaders scene;
    ReportRaySceneOpen(OpenRaySceneShaders(*allocator_, shaders, scene), "ray scene");
    rayScenes_.SetShaders(Move(scene));
    RaySceneVisualizeShaders visualize;
    ReportRaySceneOpen(OpenRaySceneVisualize(*allocator_, shaders, slots, visualize),
                       "ray scene visualization");
    raySceneVisualize_ = Move(visualize);
    raySceneVisualizeReported_ = false;
    RayShadowShaders shadow;
    ReportRaySceneOpen(OpenRayShadow(*allocator_, shaders, slots, shadow), "ray shadow");
    rayShadow_ = Move(shadow);
}

Result<void> RendererGpu::AddRaySceneVisualization(const SceneGpuFrame& frame, RenderSceneId scene,
                                                   const RenderView& view,
                                                   RaySceneVisualizeInputs& inputs) noexcept {
    const RaySceneBinding* binding = rayScenes_.FindBinding(scene, view.id);
    if (binding == nullptr || !raySceneVisualize_.IsOpen() || !distanceFieldVisualize_.IsOpen()) {
        // 장치가 못 하는 까닭은 RendererRayScenes가 알린다.
        if (!raySceneVisualizeReported_ && rayScenes_.IsOpen()) {
            raySceneVisualizeReported_ = true;
            Log::Warning(LogRenderer,
                         "Renderer cannot draw the ray scene: {Reason}; the scene is drawn as "
                         "usual (reported once)",
                         renderer_->RayScenes().Settings().enabled
                             ? "the ray scene or its visualization shaders are not ready"
                             : "it is disabled by render.ray_scene.enabled");
        }

        return Result<void>::Success();
    }

    inputs.scene = *binding;
    inputs.mode = view.raySceneVisualization;
    inputs.viewRectMin = view.viewRectMin;
    inputs.renderSize = view.renderSize;
    return AddRaySceneVisualizePasses(frame.graph, frame.cache, frame.shaders, raySceneVisualize_,
                                      distanceFieldVisualize_, inputs);
}

Result<GraphTexture> RendererGpu::AddRayShadows(const SceneGpuFrame& frame, RenderSceneId scene,
                                                const RenderViewResult& view,
                                                RayShadowInputs& inputs) noexcept {
    const RaySceneBinding* binding =
        view.rayShadows.IsEmpty() ? nullptr : rayScenes_.FindBinding(scene, view.view.id);
    if (binding == nullptr || !rayShadow_.IsOpen()) {
        return CreateRayShadowMaskEmpty(frame.graph);
    }

    inputs.scene = *binding;
    inputs.lights = view.rayShadows.View();
    inputs.settings = renderer_->RayShadows();
    inputs.renderSize = view.view.renderSize;
    return AddRayShadowPasses(frame.graph, frame.cache, frame.shaders, rayShadow_, inputs);
}

} // namespace rocks::render
