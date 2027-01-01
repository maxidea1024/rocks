#include <Renderer/RendererGpu.h>

#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Move.h>
#include <Renderer/Renderer.h>
#include <Renderer/RendererLog.h>
#include <Renderer/RendererRayScenes.h>
#include <Renderer/SceneGpuFrame.h>
#include <Shared/RaySceneLayout.h>

#include "OwnedBuffer.h"
#include "RendererGpuRayHit.h"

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

constexpr char RayShadowHistoryName[] = "Ray shadow history";

// 누적한 신호와 표면을 export해 다음 프레임에 넘긴다. 누적하지 않았으면 아무것도 하지 않는다.
// 실패하면 이미 export한 것을 놓는다.
Result<void> RecordRayShadowHistory(const SceneGpuFrame& frame, ViewId view,
                                    Span<const RayShadowLight> lights,
                                    const RayShadowTargets& targets,
                                    RayShadowHistoryList& list) noexcept {
    if (targets.signal.IsNull()) {
        return Result<void>::Success();
    }

    RayShadowHistory history;
    history.view = view;
    for (const RayShadowLight& light : lights) {
        if (light.denoise) {
            history.lights[history.lightCount++] = RayShadowHistoryLight{light.id, light.kind};
        }
    }

    auto surface = frame.graph.ExportTexture(targets.surface);
    if (!surface) {
        return Result<void>::Failure(surface.Error());
    }

    history.surface = surface.Value();
    auto signal = frame.graph.ExportTexture(targets.signal);
    if (signal) {
        history.signal = signal.Value();
    }

    auto status = signal ? list.Record(history) : Result<void>::Failure(signal.Error());
    if (!status) {
        HandBackResource(history.surface, frame.retired, RayShadowHistoryName);
        HandBackResource(history.signal, frame.retired, RayShadowHistoryName);
    }

    return status;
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
    RayHitGatherShaders gather;
    ReportRaySceneOpen(OpenRayHitGather(*allocator_, shaders, gather), "ray hit");
    rayHitGather_ = Move(gather);
    RayDecalShaders decals;
    ReportRaySceneOpen(OpenRayDecals(*allocator_, shaders, decals), "ray decal");
    rayDecals_ = Move(decals);
    RadiaHitLightingShaders hitLighting;
    ReportRaySceneOpen(OpenRadiaHitLighting(*allocator_, shaders, slots, hitLighting),
                       "Radia ray hit lighting");
    radiaHitLighting_ = Move(hitLighting);
    radiaHitRaysOverLimitReported_ = false;
    RayTracedGiShaders globalIllumination;
    ReportRaySceneOpen(OpenRayTracedGi(*allocator_, shaders, slots, globalIllumination),
                       "ray traced global illumination");
    rayTracedGi_ = Move(globalIllumination);
    rayTracedGiReported_ = false;
    PathTracingShaders pathTracing;
    ReportRaySceneOpen(OpenPathTracing(*allocator_, shaders, slots, pathTracing), "path tracing");
    pathTracing_ = Move(pathTracing);
    RayShadowShaders shadow;
    ReportRaySceneOpen(OpenRayShadow(*allocator_, shaders, slots, shadow), "ray shadow");
    rayShadow_ = Move(shadow);
}

Result<void> RendererGpu::AddRaySceneVisualization(const SceneGpuFrame& frame, RenderSceneId scene,
                                                   const RenderView& view,
                                                   const RayHitContext& context,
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
    if (!ShowsRaySurface(inputs.mode)) {
        return AddRaySceneVisualizePasses(frame.graph, frame.cache, frame.shaders,
                                          raySceneVisualize_, distanceFieldVisualize_, inputs);
    }

    // 쿠킹하지 않은 프로젝트의 까닭은 RendererRayScenes가 알린다.
    if (!renderer_->RayScenes().HasHitMaterials()) {
        return Result<void>::Success();
    }

    const uint64 rays =
        static_cast<uint64>(view.renderSize.x) * static_cast<uint64>(view.renderSize.y);
    if (rays * RayHitRecordBytes > frame.device.Caps().limits.storageBufferBytes) {
        if (!raySceneVisualizeReported_) {
            raySceneVisualizeReported_ = true;
            Log::Warning(LogRenderer,
                         "Renderer cannot draw the materials at ray hits: the view needs a larger "
                         "buffer than the device allows; the scene is drawn as usual (reported "
                         "once)");
        }

        return Result<void>::Success();
    }

    auto hits =
        AddRayHitTraceViewPass(frame.graph, frame.cache, frame.shaders, raySceneVisualize_, inputs);
    if (!hits) {
        return Result<void>::Failure(hits.Error());
    }

    RayHitPasses passes(*this, scene, context);
    RayHitSurfaceRequest request;
    request.hits = hits.Value();
    request.rayCount = static_cast<uint32>(rays);
    auto surfaces = passes.AddSurfaces(frame, view.id, *binding, request);
    if (!surfaces) {
        return Result<void>::Failure(surfaces.Error());
    }

    return AddRaySurfaceVisualizePasses(frame.graph, frame.cache, frame.shaders, raySceneVisualize_,
                                        distanceFieldVisualize_, inputs, hits.Value(),
                                        surfaces.Value());
}

const RaySceneBinding* RendererGpu::RayShadowSceneOf(RenderSceneId scene,
                                                     const RenderViewResult& view) const noexcept {
    return view.rayShadows.IsEmpty() || !rayShadow_.IsOpen()
               ? nullptr
               : rayScenes_.FindBinding(scene, view.view.id);
}

Result<GraphTexture> RendererGpu::AddRayShadows(const SceneGpuFrame& frame, SceneBuffers& buffers,
                                                RenderSceneId scene, const RenderViewResult& view,
                                                RayShadowInputs& inputs) noexcept {
    using Out = Result<GraphTexture>;
    const RaySceneBinding* const binding = RayShadowSceneOf(scene, view);
    if (binding == nullptr) {
        return CreateRayShadowMaskEmpty(frame.graph);
    }

    inputs.scene = *binding;
    inputs.lights = view.rayShadows.View();
    inputs.settings = renderer_->RayShadows();
    inputs.renderSize = view.view.renderSize;
    const RayShadowDenoiserSettings& denoiser = inputs.settings.denoiser;
    const RayShadowHistory* const history = denoiser.enabled && denoiser.temporal
                                                ? buffers.rayShadowHistory.Previous(view.view.id)
                                                : nullptr;
    if (history != nullptr) {
        auto surface = frame.graph.ImportTexture(history->surface, "RayShadowPreviousSurface");
        // 신호는 지난 프레임에 잡음을 없앤 광원마다 층 하나다.
        GraphImportOptions signalOptions;
        signalOptions.slices = history->lightCount;
        auto signal =
            frame.graph.ImportTexture(history->signal, "RayShadowPreviousSignal", signalOptions);
        if (!surface || !signal) {
            return Out::Failure(!surface ? surface.Error() : signal.Error());
        }

        inputs.history = history;
        inputs.historySurface = surface.Value();
        inputs.historySignal = signal.Value();
    }

    auto targets = AddRayShadowPasses(frame.graph, frame.cache, frame.shaders, rayShadow_, inputs);
    if (!targets) {
        return Out::Failure(targets.Error());
    }

    if (auto recorded = RecordRayShadowHistory(frame, view.view.id, inputs.lights, targets.Value(),
                                               buffers.rayShadowHistory);
        !recorded) {
        return Out::Failure(recorded.Error());
    }

    return Out::Success(targets.Value().mask);
}

} // namespace rocks::render
