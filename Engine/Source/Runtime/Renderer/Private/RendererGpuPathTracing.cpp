#include <Core/Hash/TypeHash.h>
#include <RenderGraph/RenderGraph.h>
#include <Renderer/PathTracingGpu.h>
#include <Renderer/Renderer.h>
#include <Renderer/RendererGpu.h>
#include <Renderer/SceneGpuFrame.h>

#include "OwnedBuffer.h"
#include "RendererGpuRayDecals.h"
#include "RendererGpuRayHit.h"

// 경로 추적 view의 누적과 합성이다(Docs/Design/RayScene 10장).
namespace rocks::render {

namespace {

constexpr char PathTracingImageLabel[] = "Path tracing image";

// 첫 표본 뒤에 이어 쓰는 버퍼들의 handle이다. 첫 표본이면 모두 null이다.
struct KeptPathTracingBuffers {
    RenderHandle medium;
    RenderHandle skyTable;
};

// 이력의 버퍼를 읽는다. 없으면 null이다.
Result<GraphBuffer> ImportKeptBuffer(RenderGraph& graph, RenderHandle handle,
                                     const char* name) noexcept {
    return handle.IsNull() ? Result<GraphBuffer>::Success(GraphBuffer{})
                           : graph.ImportBuffer(handle, name);
}

// 전부터 쓰던 kept가 있으면 그대로 두고, 없으면 이번에 만든 made를 넘긴다. 넘긴 handle은
// exported에도 적는다.
Result<RenderHandle> KeepBuffer(RenderGraph& graph, RenderHandle kept, GraphBuffer made,
                                RenderHandle& exported) noexcept {
    if (!kept.IsNull() || made.IsNull()) {
        return Result<RenderHandle>::Success(kept);
    }

    auto handle = graph.ExportBuffer(made, graphics::ResourceAccess::SrvCompute);
    if (handle) {
        exported = handle.Value();
    }

    return handle;
}

// 이번 그림을 다음 프레임에 넘긴다.
Result<void> RecordPathTracing(const SceneGpuFrame& frame, ViewId view,
                               const PathTracingAccumulation& accumulation,
                               const PathTracingTargets& traced, const KeptPathTracingBuffers& kept,
                               PathTracingHistoryList& list) noexcept {
    auto color = frame.graph.ExportTexture(traced.color);
    if (!color) {
        return Result<void>::Failure(color.Error());
    }

    PathTracingHistory history;
    history.view = view;
    history.color = color.Value();
    history.accumulation = accumulation;
    history.skyLevels = traced.skyLevels;
    KeptPathTracingBuffers exported;
    auto background = frame.graph.ExportTexture(traced.background);
    history.background = background ? background.Value() : RenderHandle{};
    ErrorCode error = background ? ErrorCode::None : background.Error();
    if (error == ErrorCode::None && !traced.stats.IsNull()) {
        auto stats = frame.graph.ExportTexture(traced.stats);
        history.stats = stats ? stats.Value() : RenderHandle{};
        error = stats ? ErrorCode::None : stats.Error();
    }

    if (error == ErrorCode::None) {
        auto medium = KeepBuffer(frame.graph, kept.medium, traced.medium, exported.medium);
        history.medium = medium ? medium.Value() : RenderHandle{};
        error = medium ? ErrorCode::None : medium.Error();
    }

    if (error == ErrorCode::None) {
        auto table = KeepBuffer(frame.graph, kept.skyTable, traced.skyTable, exported.skyTable);
        history.skyTable = table ? table.Value() : RenderHandle{};
        error = table ? ErrorCode::None : table.Error();
    }

    auto recorded = error == ErrorCode::None ? list.Record(history, frame.retired)
                                             : Result<void>::Failure(error);
    if (!recorded) {
        HandBackResource(history.color, frame.retired, PathTracingImageLabel);
        HandBackResource(history.background, frame.retired, PathTracingImageLabel);
        HandBackResource(history.stats, frame.retired, PathTracingImageLabel);
        HandBackResource(exported.medium, frame.retired, PathTracingImageLabel);
        HandBackResource(exported.skyTable, frame.retired, PathTracingImageLabel);
    }

    return recorded;
}

} // namespace

Result<PathTracingFrame> RendererGpu::PathTracingFrameOf(const SceneGpuFrame& frame,
                                                         const SceneBuffers& buffers,
                                                         RenderSceneId scene,
                                                         const RenderViewResult& view,
                                                         const RayHitContext& context,
                                                         const RaySceneBinding& rays) noexcept {
    RayHitPasses surfaces(*this, scene, context);
    auto readiness = surfaces.Contents(frame, view.view.id);
    if (!readiness) {
        return Result<PathTracingFrame>::Failure(readiness.Error());
    }

    PathTracingFrame state;
    state.sceneInvalidation = renderer_->PathTracingInvalidation();
    state.cameraLocation = rays.origin;
    state.translatedWorldToView = view.view.translatedWorldToView;
    state.viewToClipNoJitter = view.view.viewToClipNoJitter;
    state.viewRectMin = view.view.viewRectMin;
    state.renderSize = view.view.renderSize;
    state.settings = PathTracingSettingsOf(view.view.post, renderer_->PathTracing());
    state.settings.lens = PathTracingLensOf(view.view);
    const uint64 surfaceContents = HashCombine(readiness.Value(), context.decals->Contents());
    state.contents =
        HashCombine(HashCombine(rays.contents, surfaceContents), buffers.skyCaptureSerial);
    state.cut = view.historyReset;
    return Result<PathTracingFrame>::Success(state);
}

Result<void> RendererGpu::AddPathTracing(const SceneGpuFrame& frame, SceneBuffers& buffers,
                                         RenderSceneId scene, const RenderViewResult& view,
                                         const RayHitContext& context, PathTracingInputs& inputs,
                                         PathTracingCompositeInputs& composite) noexcept {
    // BLAS나 셰이더가 아직 없는 프레임은 하늘만 보인다.
    const RaySceneBinding* const rays = rayScenes_.FindBinding(scene, view.view.id);
    if (rays == nullptr || !pathTracing_.IsOpen()) {
        return Result<void>::Success();
    }

    if (auto planned = context.decals->Plan(frame, context); !planned) {
        return planned;
    }

    auto state = PathTracingFrameOf(frame, buffers, scene, view, context, *rays);
    if (!state) {
        return Result<void>::Failure(state.Error());
    }

    PathTracingHistory* const history = buffers.pathTracingHistory.Find(view.view.id);
    PathTracingAccumulation accumulation;
    if (history != nullptr) {
        accumulation = history->accumulation;
    }

    inputs.scene = *rays;
    inputs.settings = state.Value().settings;
    inputs.renderSize = view.view.renderSize;
    inputs.skyCubeSize = renderer_->SkyLight().present ? buffers.skyCubeSize : 0u;
    inputs.sample = AdvancePathTracingAccumulation(accumulation, state.Value());
    PathTracingTargets image;
    KeptPathTracingBuffers kept;
    if (inputs.sample != 0) {
        // 표본이 있었다면 이력도 있다.
        auto color = frame.graph.ImportTexture(history->color, "PathTracingPreviousColor");
        auto background =
            frame.graph.ImportTexture(history->background, "PathTracingPreviousBackground");
        if (!color || !background) {
            return Result<void>::Failure(!color ? color.Error() : background.Error());
        }

        if (!history->stats.IsNull()) {
            auto stats = frame.graph.ImportTexture(history->stats, "PathTracingPreviousStats");
            if (!stats) {
                return Result<void>::Failure(stats.Error());
            }

            image.stats = stats.Value();
        }

        kept = KeptPathTracingBuffers{history->medium, history->skyTable};
        auto medium = ImportKeptBuffer(frame.graph, kept.medium, "PathTracingPreviousMedium");
        auto skyTable = ImportKeptBuffer(frame.graph, kept.skyTable, "PathTracingPreviousSkyTable");
        if (!medium || !skyTable) {
            return Result<void>::Failure(!medium ? medium.Error() : skyTable.Error());
        }

        image.color = color.Value();
        image.background = background.Value();
        image.medium = medium.Value();
        image.skyTable = skyTable.Value();
        image.skyLevels = history->skyLevels;
    }

    if (inputs.sample < inputs.settings.samplesPerPixel) {
        inputs.historyColor = image.color;
        inputs.historyBackground = image.background;
        inputs.historyStats = image.stats;
        inputs.historyMedium = image.medium;
        inputs.historySkyTable = image.skyTable;
        inputs.historySkyLevels = image.skyLevels;
        auto traced = AddPathTracingPasses(frame, pathTracing_, inputs);
        if (!traced) {
            return Result<void>::Failure(traced.Error());
        }

        image = traced.Value();
        if (auto recorded = RecordPathTracing(frame, view.view.id, accumulation, image, kept,
                                              buffers.pathTracingHistory);
            !recorded) {
            return recorded;
        }
    } else {
        history->accumulation = accumulation;
    }

    composite.bindings = inputs.bindings;
    composite.traced = image;
    composite.viewRectMin = view.view.viewRectMin;
    composite.renderSize = view.view.renderSize;
    return AddPathTracingCompositePass(frame, pathTracing_, composite);
}

} // namespace rocks::render
