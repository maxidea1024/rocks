#include <Renderer/RendererGpu.h>

#include <Core/Diagnostics/Log.h>
#include <RenderGraph/RenderGraph.h>
#include <Renderer/RadiaSceneQuality.h>
#include <Renderer/Renderer.h>
#include <Renderer/RendererLog.h>
#include <Shared/RadiaLightingLayout.h>

#include "OwnedBuffer.h"
#include "RadiaEmptyScene.h"
#include "RadiaTraceBindings.h"

// 렌더러가 surface cache 조명에 장면 표와 view를 잇는(Docs/Design/Renderer 37.5h절) 자리다.
namespace rocks::render {

namespace {

constexpr char RadiaGatherLabel[] = "RadiaGather";

// 이력으로 넘길 텍스처와 그 handle을 둘 자리다.
struct RadiaHistoryExport {
    GraphTexture source;
    RenderHandle* target;
};

// 비어 있지 않은 것만 export한다.
Result<void> ExportRadiaHistory(RenderGraph& graph,
                                Span<const RadiaHistoryExport> requests) noexcept {
    for (const RadiaHistoryExport& request : requests) {
        if (request.source.IsNull()) {
            continue;
        }

        auto exported = graph.ExportTexture(request.source);
        if (!exported) {
            return Result<void>::Failure(exported.Error());
        }

        *request.target = exported.Value();
    }

    return Result<void>::Success();
}

// 이력으로 넘길 텍스처를 export해 담는다. rays는 광선 추적 GI의 표본이고 다른 방식의 view에서는
// 비어 있다. 추적하지 않은 view의 reflections와 앞층이 없는 view의
// frontLayer, 볼륨을 누적하지 않은 view의 translucency, 구하지 않은 closure의 closures는 비어 있다.
// 실패하면 이미 export한 것을 놓는다.
Result<void> RecordRadiaGatherHistory(
    const SceneGpuFrame& frame, const RenderView& view, const RadiaProbeTargets& targets,
    const RayTracedGiTargets& rays, const RadiaReflectionTargets& reflections,
    const RadiaReflectionTargets& frontLayer, const RadiaTranslucencyTargets& translucency,
    const RadiaClosureTargets& closures, RadiaGatherHistoryList& list) noexcept {
    RadiaGatherHistory history;
    history.view = view.id;
    history.preExposure = view.preExposure;
    history.frameNumber = frame.number;
    history.layout = targets.layout;
    history.occlusion = targets.occlusion;
    history.roughReflection = targets.roughReflection;
    history.translucencyLayout = translucency.layout;
    const RadiaHistoryExport requests[] = {{targets.position, &history.probePosition},
                                           {targets.radiance, &history.probeRadiance},
                                           {targets.gather, &history.gather},
                                           {targets.sceneDepth, &history.sceneDepth},
                                           {reflections.accumulated, &history.reflection},
                                           {reflections.frames, &history.reflectionFrames},
                                           {frontLayer.accumulated, &history.frontLayerReflection},
                                           {frontLayer.frames, &history.frontLayerFrames},
                                           {translucency.frontLayerDepth, &history.frontLayerDepth},
                                           {translucency.accumulated, &history.translucency},
                                           {rays.samples, &history.rayTracedGiSamples},
                                           {rays.radiance, &history.rayTracedGiRadiance}};
    constexpr usize ClosureTextures = 3;
    RadiaHistoryExport closureRequests[RadiaClosureHistoryCount * ClosureTextures];
    for (uint32 index = 0; index < RadiaClosureHistoryCount; ++index) {
        RadiaClosureHistory& target = history.closures[index];
        const RadiaReflectionTargets& traced = closures.reflections[index];
        RadiaHistoryExport* const slots = closureRequests + index * ClosureTextures;
        slots[0] = {closures.gather[index], &target.gather};
        slots[1] = {traced.accumulated, &target.reflection};
        slots[2] = {traced.frames, &target.reflectionFrames};
    }

    auto status = ExportRadiaHistory(frame.graph, requests);
    if (status) {
        status = ExportRadiaHistory(frame.graph, closureRequests);
    }

    if (status) {
        status = list.Record(history);
    }

    if (!status) {
        for (const RadiaHistoryExport& request : requests) {
            HandBackResource(*request.target, frame.retired, RadiaGatherLabel);
        }

        for (const RadiaHistoryExport& request : closureRequests) {
            HandBackResource(*request.target, frame.retired, RadiaGatherLabel);
        }
    }

    return status;
}

} // namespace

void RendererGpu::FillRadiaRays(RenderSceneId scene, ViewId view,
                                RadiaRaySceneBinding& out) const noexcept {
    if (const RaySceneBinding* rays = rayScenes_.FindBinding(scene, view); rays != nullptr) {
        out.binding = *rays;
        out.radius = static_cast<float>(renderer_->RayScenes().Settings().cullingRadius);
    }
}

Result<void> RendererGpu::PrepareRadiaLighting(const SceneGpuFrame& frame,
                                               RenderSceneId scene) noexcept {
    if (!renderer_->Radia().IsActive()) {
        radiaLighting_.Release(frame.retired);
        radiaWorldProbes_.Release(frame.retired);
        radiaTranslucencyProbes_.Release(frame.retired);
        return Result<void>::Success();
    }

    radiaWorldProbes_.Collect(frame);
    radiaTranslucencyProbes_.Collect(frame);

    RadiaSceneBinding tables;
    RadiaSurfaceBinding surface;
    if (!radiaScenes_.FindBinding(scene, frame.number, tables) ||
        !radiaSurfaces_.FindBinding(scene, frame.number, surface)) {
        return Result<void>::Success();
    }

    // Radia를 쓰는 view가 없는 프레임에는 view의 값이 없다. 비춘 것을 지우지 않도록 직전 값을 쓴다.
    const RadiaLightingFrame& lighting = renderer_->RadiaLighting();
    return radiaLighting_.Prepare(frame, renderer_->Radia().Settings(),
                                  lighting.views.IsEmpty() ? nullptr : &lighting.quality, tables,
                                  surface, scene);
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
            FillRadiaRays(scene, view.id, views[count].rays);
            views[count++].view = &view;
        } else if (count == 0) {
            return Result<void>::Success();
        }
    }

    inputs.settings = renderer_->Radia().Settings();
    inputs.quality = lighting.quality;
    inputs.views = Span<const RadiaLightingView>(views, count);
    inputs.lights = &lighting.lights;
    inputs.firstClipmapExtent = lighting.firstClipmapExtent;
    // 거리장 객체도 지형도 없으면 격자 없이 전역 거리장만 추적한다(그것도 비어 있다).
    if (distanceFields_.FindBinding(scene, inputs.meshFields) &&
        (inputs.meshFields.objectCount != 0 || inputs.scene.heightfieldCount != 0)) {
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

RenderHandle RendererGpu::LatestRadiaGather(RenderSceneId scene, ViewId view) const noexcept {
    const SceneBuffers* buffers = FindScene(scene);
    const RadiaGatherHistory* latest =
        buffers != nullptr ? buffers->radiaGather.Latest(view) : nullptr;
    return latest != nullptr ? latest->gather : RenderHandle{};
}

RendererGpu::RadiaReflectionHistoryInfo
RendererGpu::LatestRadiaReflection(RenderSceneId scene, ViewId view) const noexcept {
    const SceneBuffers* buffers = FindScene(scene);
    const RadiaGatherHistory* latest =
        buffers != nullptr ? buffers->radiaGather.Latest(view) : nullptr;
    return latest != nullptr
               ? RadiaReflectionHistoryInfo{latest->reflection, latest->reflectionFrames}
               : RadiaReflectionHistoryInfo{};
}

Result<void> RendererGpu::ImportRadiaGatherHistory(const SceneGpuFrame& frame,
                                                   const SceneBuffers& buffers,
                                                   const RenderViewResult& view,
                                                   RadiaProbeInputs& inputs,
                                                   GraphTexture& importedHistory) noexcept {
    const RadiaGatherHistory* history = buffers.radiaGather.Previous(view.view.id);
    if (history == nullptr) {
        return Result<void>::Success();
    }

    RadiaProbeHistory& previous = inputs.previous;
    struct Request {
        RenderHandle source;
        GraphTexture* target;
        const char* name;
        bool wanted;
    };

    const bool sameProbes = history->layout == inputs.layout;
    // 렌더 경로가 바뀐 view는 칸의 배치가 달라 이어 쓰지 못한다.
    const bool sameRows = history->roughReflection == !inputs.gbufferA.IsNull();
    const Request requests[] = {
        {history->probePosition, &previous.probePosition, "RadiaPreviousProbePosition", sameProbes},
        {history->probeRadiance, &previous.probeRadiance, "RadiaPreviousProbeRadiance", sameProbes},
        {history->gather, &previous.gather, "RadiaPreviousGather", sameRows},
        {history->sceneDepth, &previous.sceneDepth, "RadiaPreviousSceneDepth", true}};
    for (const Request& request : requests) {
        if (!request.wanted || request.source.IsNull()) {
            continue;
        }

        auto imported = frame.graph.ImportTexture(request.source, request.name);
        if (!imported) {
            return Result<void>::Failure(imported.Error());
        }

        *request.target = imported.Value();
    }

    previous.occlusion = history->occlusion;
    for (const TemporalHistoryEntry& entry : buffers.previousTemporal) {
        if (!(entry.view == view.view.id)) {
            continue;
        }

        auto traced = TraceTemporalHistory(frame.graph, frame.cache, entry, importedHistory);
        if (!traced) {
            return Result<void>::Failure(traced.Error());
        }

        const TracedHistory& color = traced.Value();
        if (color.color.IsNull() || color.extent.x <= 0 || color.extent.y <= 0) {
            continue;
        }

        const Vec2 scale(1.0f / static_cast<float>(color.extent.x),
                         1.0f / static_cast<float>(color.extent.y));
        previous.sceneColor = color.color;
        previous.sceneColorUvScale = Vec2(static_cast<float>(color.rectSize.x) * scale.x,
                                          static_cast<float>(color.rectSize.y) * scale.y);
        previous.sceneColorUvBias = Vec2(static_cast<float>(color.rectMin.x) * scale.x,
                                         static_cast<float>(color.rectMin.y) * scale.y);
        previous.sceneColorScale =
            entry.preExposure > 0.0f ? view.view.preExposure / entry.preExposure : 1.0f;
    }

    return Result<void>::Success();
}

Result<void> RendererGpu::AddRadiaGather(const SceneGpuFrame& frame, SceneBuffers& buffers,
                                         const RenderViewResult& view, RadiaProbeInputs& inputs,
                                         const RadiaReflectionSurface& frontLayer,
                                         const LayeredRadiaSurfaces& surfaces,
                                         GraphTexture& importedHistory, GraphTexture& irradiance,
                                         GraphTexture& reflection, LayeredRadiaLighting& closures,
                                         RadiaTranslucencyBinding& translucency) noexcept {
    const RendererRadia& radia = renderer_->Radia();
    const RenderSceneId scene = buffers.scene;
    const bool open =
        radiaProbes_.IsOpen() && radiaWorldProbes_.IsOpen() && radiaLighting_.IsOpen();
    if (!open || radia.FindScene(scene) == nullptr || inputs.closestHzb.IsNull() ||
        inputs.furthestHzb.IsNull()) {
        if (!radiaGatherReported_) {
            radiaGatherReported_ = true;
            const char* reason = "the view has no hierarchical depth";
            if (!open) {
                reason = "the engine shader set has no Radia shaders (recook the engine shaders)";
            } else if (radia.FindScene(scene) == nullptr) {
                reason = "the scene has no Radia scene";
            }

            Log::Error(LogRenderer,
                       "Renderer cannot gather Radia global illumination: {Reason}; views that "
                       "request it are drawn without indirect diffuse light (reported once)",
                       reason);
        }

        return Result<void>::Success();
    }

    // 자원이 아직 없는 프레임이다(장면을 막 만들었거나 거리장을 짓는 중이다).
    if (!globalDistanceFields_.FindBinding(scene, view.view.id, inputs.globalField) ||
        inputs.globalField.pageObjects.IsNull() ||
        !distanceFields_.FindBinding(scene, inputs.meshFields) ||
        !radiaScenes_.FindBinding(scene, frame.number, inputs.scene) ||
        !radiaSurfaces_.FindBinding(scene, frame.number, inputs.surface) ||
        !radiaLighting_.FindBinding(scene, frame.number, inputs.lighting)) {
        return Result<void>::Success();
    }

    FillRadiaRays(scene, view.view.id, inputs.rayScene);
    auto feedback = RadiaFeedbackFor(frame, scene, view.view.id);
    if (!feedback) {
        return Result<void>::Failure(feedback.Error());
    }

    inputs.feedback = feedback.Value();
    // surface cache를 그리는 view는 화면에 보이는 자리의 페이지만 부른다.
    const RadiaVisualization visualization = view.view.radiaVisualization;
    if (visualization != RadiaVisualization::None &&
        visualization != RadiaVisualization::CardPlacement) {
        inputs.feedback.tileSize = 0;
    }

    inputs.settings = radia.Settings();
    inputs.quality = view.view.post.radia;
    inputs.renderSize = view.view.renderSize;
    inputs.layout = MakeRadiaProbeLayout(inputs.settings.probe, inputs.quality.finalGatherQuality,
                                         inputs.renderSize);
    inputs.frameNumber = frame.number;
    inputs.worldProbes = &radiaWorldProbes_;
    inputs.sceneId = scene;
    inputs.view = view.view.id;
    inputs.cameraLocation = view.view.cameraLocation;
    // 여러 겹 화소의 첫 closure로 probe를 놓는다(LayeredSurface 14.2절).
    if (surfaces.count != 0) {
        inputs.gbufferA = surfaces.closures[0].gbufferA;
        inputs.gbufferB = surfaces.closures[0].gbufferB;
        inputs.gbufferD = surfaces.closures[0].gbufferD;
    }

    if (auto imported = ImportRadiaGatherHistory(frame, buffers, view, inputs, importedHistory);
        !imported) {
        return imported;
    }

    auto gathered = AddRadiaProbePasses(frame, radiaProbes_, radiaLighting_.Shaders(), inputs);
    if (!gathered) {
        return Result<void>::Failure(gathered.Error());
    }

    irradiance = gathered.Value().gather;
    auto traced =
        AddRadiaReflections(frame, buffers, view.view, inputs, RadiaReflectionSurface{}, 0);
    if (!traced) {
        return Result<void>::Failure(traced.Error());
    }

    reflection = traced.Value().layer;
    RadiaReflectionTargets front;
    if (!frontLayer.IsNull()) {
        auto layer = AddRadiaReflections(frame, buffers, view.view, inputs, frontLayer, 0);
        if (!layer) {
            return Result<void>::Failure(layer.Error());
        }

        front = layer.Value();
    }

    auto volume =
        AddRadiaTranslucency(frame, buffers, view.view, inputs,
                             front.layer.IsNull() ? GraphTexture{} : frontLayer.depth, front.layer);
    if (!volume) {
        return Result<void>::Failure(volume.Error());
    }

    // 담지 못한 앞층은 이력도 없다.
    if (volume.Value().frontLayerDepth.IsNull()) {
        front = RadiaReflectionTargets{};
    }

    if (!volume.Value().binding.volume.IsNull()) {
        translucency = volume.Value().binding;
    }

    RadiaClosureTargets closureTargets;
    if (surfaces.count > 1) {
        if (auto added = AddRadiaClosures(frame, buffers, view.view, inputs, surfaces,
                                          gathered.Value(), closureTargets);
            !added) {
            return added;
        }

        closures.count = surfaces.count;
        closures.irradiance[0] = irradiance;
        closures.reflection[0] = reflection;
        for (uint32 index = 1; index < surfaces.count; ++index) {
            closures.irradiance[index] = closureTargets.gather[index - 1];
            closures.reflection[index] = closureTargets.reflections[index - 1].layer;
        }
    }

    return RecordRadiaGatherHistory(frame, view.view, gathered.Value(), RayTracedGiTargets{},
                                    traced.Value(), front, volume.Value(), closureTargets,
                                    buffers.radiaGather);
}

Result<void> RendererGpu::AddRadiaClosures(const SceneGpuFrame& frame, const SceneBuffers& buffers,
                                           const RenderView& view, const RadiaProbeInputs& first,
                                           const LayeredRadiaSurfaces& surfaces,
                                           const RadiaProbeTargets& probes,
                                           RadiaClosureTargets& out) noexcept {
    const RadiaGatherHistory* history = buffers.radiaGather.Previous(view.id);
    for (uint32 index = 1; index < surfaces.count; ++index) {
        const uint32 slot = index - 1;
        RadiaProbeInputs inputs = first;
        inputs.gbufferA = surfaces.closures[index].gbufferA;
        inputs.gbufferB = surfaces.closures[index].gbufferB;
        inputs.gbufferD = surfaces.closures[index].gbufferD;
        inputs.previous.gather = GraphTexture{};
        if (history != nullptr && !history->closures[slot].gather.IsNull()) {
            auto imported = frame.graph.ImportTexture(history->closures[slot].gather,
                                                      "RadiaPreviousClosureGather");
            if (!imported) {
                return Result<void>::Failure(imported.Error());
            }

            inputs.previous.gather = imported.Value();
        }

        auto gathered = AddRadiaSurfaceGatherPasses(frame, radiaProbes_, inputs, probes);
        if (!gathered) {
            return Result<void>::Failure(gathered.Error());
        }

        auto traced =
            AddRadiaReflections(frame, buffers, view, inputs, RadiaReflectionSurface{}, index);
        if (!traced) {
            return Result<void>::Failure(traced.Error());
        }

        out.gather[slot] = gathered.Value();
        out.reflections[slot] = traced.Value();
    }

    return Result<void>::Success();
}

bool RendererGpu::CanTraceRayTracedGi(const SceneGpuFrame& frame, const RenderView& view,
                                      const RadiaProbeInputs& inputs) noexcept {
    const char* reason = nullptr;
    if (!rayTracedGi_.IsOpen() || !radiaProbes_.IsOpen() || !radiaHitLighting_.IsOpen()) {
        reason = "the engine shader set has no ray traced global illumination shaders (recook the "
                 "engine shaders)";
    } else if (inputs.furthestHzb.IsNull()) {
        reason = "the view has no hierarchical depth";
    } else if (!RayTracedGiFits(frame, renderer_->RayTracedGi(), view.renderSize)) {
        reason = "the rays of the view do not fit in one buffer of the device (raise "
                 "render.ray_traced_gi.downsample or lower the resolution)";
    }

    if (reason != nullptr && !rayTracedGiReported_) {
        rayTracedGiReported_ = true;
        Log::Error(LogRenderer,
                   "Renderer cannot trace global illumination with rays: {Reason}; views that "
                   "request it are drawn without indirect diffuse light (reported once)",
                   reason);
    }

    return reason == nullptr;
}

Result<RayTracedGiInputs>
RendererGpu::MakeRayTracedGiInputs(const SceneGpuFrame& frame, const SceneBuffers& buffers,
                                   const RenderView& view) const noexcept {
    using Out = Result<RayTracedGiInputs>;
    RayTracedGiInputs inputs;
    inputs.settings = renderer_->RayTracedGi();
    inputs.bounces = RayTracedGiBouncesOf(inputs.settings, view.post.rayTracedGiMaxBounces);
    const RadiaGatherHistory* const history = buffers.radiaGather.Previous(view.id);
    if (history == nullptr || history->rayTracedGiSamples.IsNull()) {
        return Out::Success(inputs);
    }

    auto samples =
        frame.graph.ImportTexture(history->rayTracedGiSamples, "RayTracedGiPreviousSamples");
    auto radiance =
        frame.graph.ImportTexture(history->rayTracedGiRadiance, "RayTracedGiPreviousRadiance");
    if (!samples || !radiance) {
        return Out::Failure(!samples ? samples.Error() : radiance.Error());
    }

    inputs.previousSamples = samples.Value();
    inputs.previousRadiance = radiance.Value();
    inputs.previousScale =
        history->preExposure > 0.0f ? view.preExposure / history->preExposure : 1.0f;
    inputs.previousFrameNumber = history->frameNumber;
    return Out::Success(inputs);
}

Result<void> RendererGpu::AddRayTracedIndirect(
    const SceneGpuFrame& frame, SceneBuffers& buffers, const RenderViewResult& view,
    RadiaProbeInputs& inputs, const LayeredRadiaSurfaces& surfaces, GraphTexture& importedHistory,
    GraphTexture& irradiance, GraphTexture& reflection, LayeredRadiaLighting& closures) noexcept {
    const IndirectLightingResolution& methods = view.view.indirectLighting;
    const RenderSceneId scene = buffers.scene;
    FillRadiaRays(scene, view.view.id, inputs.rayScene);
    if (inputs.rayScene.binding.scene.IsNull()) {
        return Result<void>::Success();
    }

    const bool gathers =
        methods.gi == DynamicGiMethod::RayTraced && CanTraceRayTracedGi(frame, view.view, inputs);
    bool reflects = methods.reflection == ReflectionMethod::RayTraced;
    if (reflects &&
        (!radiaReflections_.IsOpen() || !radiaLighting_.IsOpen() || inputs.closestHzb.IsNull())) {
        reflects = false;
        if (!radiaReflectionsReported_) {
            radiaReflectionsReported_ = true;
            Log::Error(LogRenderer,
                       "Renderer cannot trace reflections: {Reason}; views that request them use "
                       "the other sources of reflected light (reported once)",
                       inputs.closestHzb.IsNull()
                           ? "the view has no hierarchical depth"
                           : "the engine shader set has no Radia reflection shaders (recook the "
                             "engine shaders)");
        }
    }

    // 히트를 비추지 못하는 프레임에는 구할 것이 없다.
    if ((!gathers && !reflects) || inputs.hitLighting == nullptr) {
        return Result<void>::Success();
    }

    if (auto filled = FillEmptyRadiaScene(frame.graph, inputs); !filled) {
        return filled;
    }

    inputs.settings = renderer_->Radia().Settings();
    inputs.quality = view.view.post.radia;
    inputs.renderSize = view.view.renderSize;
    // 짧은 거리 AO가 닿는 거리는 화면 probe의 간격에서 온다(9.3.4절).
    inputs.layout = MakeRadiaProbeLayout(inputs.settings.probe, inputs.quality.finalGatherQuality,
                                         inputs.renderSize);
    inputs.frameNumber = frame.number;
    inputs.sceneId = scene;
    inputs.view = view.view.id;
    inputs.cameraLocation = view.view.cameraLocation;
    if (surfaces.count != 0) {
        inputs.gbufferA = surfaces.closures[0].gbufferA;
        inputs.gbufferB = surfaces.closures[0].gbufferB;
        inputs.gbufferD = surfaces.closures[0].gbufferD;
    }

    if (auto imported = ImportRadiaGatherHistory(frame, buffers, view, inputs, importedHistory);
        !imported) {
        return imported;
    }

    RayTracedGiTargets lit;
    if (gathers) {
        auto gi = MakeRayTracedGiInputs(frame, buffers, view.view);
        if (!gi) {
            return Result<void>::Failure(gi.Error());
        }

        gi.Value().trace = &inputs;
        auto traced = AddRayTracedGiPasses(frame, rayTracedGi_, radiaProbes_, gi.Value());
        if (!traced) {
            return Result<void>::Failure(traced.Error());
        }

        lit = traced.Value();
        irradiance = lit.surface.irradiance;
    }

    RadiaReflectionTargets first;
    if (reflects) {
        auto traced =
            AddRadiaReflections(frame, buffers, view.view, inputs, RadiaReflectionSurface{}, 0);
        if (!traced) {
            return Result<void>::Failure(traced.Error());
        }

        first = traced.Value();
        reflects = !first.layer.IsNull();
        reflection = first.layer;
    }

    if (!gathers && !reflects) {
        return Result<void>::Success();
    }

    RadiaClosureTargets closureTargets;
    if (surfaces.count > 1) {
        if (auto added =
                AddRayTracedClosures(frame, buffers, view.view, inputs, surfaces,
                                     gathers ? &lit : nullptr, reflects, closureTargets, closures);
            !added) {
            return added;
        }

        closures.count = surfaces.count;
        closures.irradiance[0] = irradiance;
        closures.reflection[0] = first.layer;
    }

    // 간접광을 구한 view는 시간 누적이 깊이를 적었다.
    RadiaProbeTargets targets = lit.surface.targets;
    if (!gathers) {
        auto depth = AddRadiaSceneDepthPass(frame, radiaReflections_, inputs);
        if (!depth) {
            return Result<void>::Failure(depth.Error());
        }

        targets.sceneDepth = depth.Value();
    }

    return RecordRadiaGatherHistory(frame, view.view, targets, lit, first, RadiaReflectionTargets{},
                                    RadiaTranslucencyTargets{}, closureTargets,
                                    buffers.radiaGather);
}

Result<void> RendererGpu::AddRayTracedClosures(const SceneGpuFrame& frame,
                                               const SceneBuffers& buffers, const RenderView& view,
                                               const RadiaProbeInputs& first,
                                               const LayeredRadiaSurfaces& surfaces,
                                               const RayTracedGiTargets* gi, bool reflects,
                                               RadiaClosureTargets& out,
                                               LayeredRadiaLighting& lighting) noexcept {
    const RadiaGatherHistory* const history = buffers.radiaGather.Previous(view.id);
    for (uint32 index = 1; index < surfaces.count; ++index) {
        const uint32 slot = index - 1;
        RadiaProbeInputs inputs = first;
        inputs.gbufferA = surfaces.closures[index].gbufferA;
        inputs.gbufferB = surfaces.closures[index].gbufferB;
        inputs.gbufferD = surfaces.closures[index].gbufferD;
        inputs.previous.gather = GraphTexture{};
        if (gi != nullptr) {
            if (history != nullptr && !history->closures[slot].gather.IsNull()) {
                auto imported = frame.graph.ImportTexture(history->closures[slot].gather,
                                                          "RadiaPreviousClosureGather");
                if (!imported) {
                    return Result<void>::Failure(imported.Error());
                }

                inputs.previous.gather = imported.Value();
            }

            RayTracedGiInputs closure;
            closure.trace = &inputs;
            closure.settings = renderer_->RayTracedGi();
            auto lit = AddRayTracedGiSurfacePasses(frame, rayTracedGi_, radiaProbes_, closure, *gi);
            if (!lit) {
                return Result<void>::Failure(lit.Error());
            }

            out.gather[slot] = lit.Value().targets.gather;
            lighting.irradiance[index] = lit.Value().irradiance;
        }

        if (reflects) {
            auto traced =
                AddRadiaReflections(frame, buffers, view, inputs, RadiaReflectionSurface{}, index);
            if (!traced) {
                return Result<void>::Failure(traced.Error());
            }

            out.reflections[slot] = traced.Value();
            lighting.reflection[index] = traced.Value().layer;
        }
    }

    return Result<void>::Success();
}

Result<RadiaTranslucencyTargets>
RendererGpu::AddRadiaTranslucency(const SceneGpuFrame& frame, const SceneBuffers& buffers,
                                  const RenderView& view, const RadiaProbeInputs& trace,
                                  GraphTexture frontDepth, GraphTexture frontReflection) noexcept {
    using Out = Result<RadiaTranslucencyTargets>;
    const RadiaTranslucencySettings& settings = trace.settings.translucency;
    if (!settings.enabled) {
        return Out::Success(RadiaTranslucencyTargets{});
    }

    if (!radiaTranslucency_.IsOpen()) {
        if (!radiaTranslucencyReported_) {
            radiaTranslucencyReported_ = true;
            Log::Error(LogRenderer,
                       "Renderer cannot build the Radia indirect lighting volume: the engine "
                       "shader set has no Radia translucency shaders (recook the engine shaders); "
                       "translucency and volumetric fog receive the unoccluded sky (reported "
                       "once)");
        }

        return Out::Success(RadiaTranslucencyTargets{});
    }

    RadiaTranslucencyInputs inputs;
    inputs.trace = &trace;
    inputs.worldProbes = &radiaTranslucencyProbes_;
    inputs.frontLayerDepth = frontDepth;
    inputs.frontLayerReflection = frontReflection;
    inputs.layout = MakeRadiaTranslucencyLayout(
        settings,
        RadiaTranslucencyEndDistanceOf(settings,
                                       RadiaMaxTraceDistanceOf(trace.settings, trace.quality)),
        trace.renderSize);
    const RadiaGatherHistory* history = buffers.radiaGather.Previous(view.id);
    if (settings.temporal && history != nullptr && !history->translucency.IsNull() &&
        history->translucencyLayout == inputs.layout) {
        auto imported =
            frame.graph.ImportTexture(history->translucency, "RadiaPreviousTranslucency");
        if (!imported) {
            return Out::Failure(imported.Error());
        }

        inputs.previous = imported.Value();
    }

    return AddRadiaTranslucencyPasses(frame, radiaTranslucency_, radiaLighting_.Shaders(), inputs);
}

RendererGpu::RadiaTranslucencyHistoryInfo
RendererGpu::LatestRadiaTranslucency(RenderSceneId scene, ViewId view) const noexcept {
    const SceneBuffers* buffers = FindScene(scene);
    const RadiaGatherHistory* latest =
        buffers != nullptr ? buffers->radiaGather.Latest(view) : nullptr;
    return latest != nullptr
               ? RadiaTranslucencyHistoryInfo{latest->translucency, latest->translucencyLayout}
               : RadiaTranslucencyHistoryInfo{};
}

Result<RadiaReflectionTargets>
RendererGpu::AddRadiaReflections(const SceneGpuFrame& frame, const SceneBuffers& buffers,
                                 const RenderView& view, const RadiaProbeInputs& trace,
                                 const RadiaReflectionSurface& surface, uint32 closure) noexcept {
    using Out = Result<RadiaReflectionTargets>;
    if (!TracesReflections(view.indirectLighting.reflection) || trace.gbufferA.IsNull()) {
        return Out::Success(RadiaReflectionTargets{});
    }

    if (!radiaReflections_.IsOpen()) {
        if (!radiaReflectionsReported_) {
            radiaReflectionsReported_ = true;
            Log::Error(LogRenderer,
                       "Renderer cannot trace reflections: the engine shader set has no Radia "
                       "reflection shaders (recook the engine shaders); views that request them "
                       "use the other sources of reflected light (reported once)");
        }

        return Out::Success(RadiaReflectionTargets{});
    }

    RadiaReflectionInputs inputs;
    inputs.trace = &trace;
    RadiaProbeInputs rays;
    if (view.indirectLighting.reflection == ReflectionMethod::RayTraced) {
        rays = trace;
        UseRayTracedReflections(rays.settings.rayTracing, rays.quality);
        // 장면이 아직 없는 프레임이다. 거리장을 대신 추적하지 않는다(RayScene 9.2.2절).
        if (!radia_trace::ProbesTraceRays(rays, radiaReflections_.rayTrace, true)) {
            return Out::Success(RadiaReflectionTargets{});
        }

        inputs.trace = &rays;
    }

    inputs.bufferSize = view.bufferSize;
    inputs.surface = surface;
    const bool front = !surface.IsNull();
    const RadiaGatherHistory* history = buffers.radiaGather.Previous(view.id);
    // 이 표면이 지난 프레임에 남긴 반사와 센 프레임 수다.
    RadiaReflectionHistoryInfo previous;
    if (history != nullptr && front) {
        previous = {history->frontLayerReflection, history->frontLayerFrames};
    } else if (history != nullptr && closure != 0) {
        const RadiaClosureHistory& layer = history->closures[closure - 1];
        previous = {layer.reflection, layer.reflectionFrames};
    } else if (history != nullptr) {
        previous = {history->reflection, history->reflectionFrames};
    }

    if (!previous.accumulated.IsNull()) {
        auto accumulated = frame.graph.ImportTexture(previous.accumulated,
                                                     front ? "RadiaPreviousFrontLayerReflection"
                                                           : "RadiaPreviousReflection");
        auto frames =
            frame.graph.ImportTexture(previous.frames, front ? "RadiaPreviousFrontLayerFrames"
                                                             : "RadiaPreviousReflectionFrames");
        auto depth = front ? frame.graph.ImportTexture(history->frontLayerDepth,
                                                       "RadiaPreviousFrontLayerDepth")
                           : Result<GraphTexture>::Success(trace.previous.sceneDepth);
        if (!accumulated || !frames || !depth) {
            return Out::Failure(!accumulated ? accumulated.Error()
                                : !frames    ? frames.Error()
                                             : depth.Error());
        }

        inputs.previousReflection = accumulated.Value();
        inputs.previousFrames = frames.Value();
        inputs.previousDepth = depth.Value();
        inputs.previousScale =
            history->preExposure > 0.0f ? view.preExposure / history->preExposure : 1.0f;
    }

    return AddRadiaReflectionPasses(frame, radiaReflections_, radiaLighting_.Shaders(), inputs);
}

} // namespace rocks::render
