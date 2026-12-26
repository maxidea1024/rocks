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

// 이번 그림을 다음 프레임에 넘긴다. keptMedium은 첫 표본 뒤에 이어 쓰는 카메라의 매질이다.
Result<void> RecordPathTracing(const SceneGpuFrame& frame, ViewId view,
                               const PathTracingAccumulation& accumulation,
                               const PathTracingTargets& traced, RenderHandle keptMedium,
                               PathTracingHistoryList& list) noexcept {
    auto color = frame.graph.ExportTexture(traced.color);
    if (!color) {
        return Result<void>::Failure(color.Error());
    }

    PathTracingHistory history;
    history.view = view;
    history.color = color.Value();
    history.accumulation = accumulation;
    history.medium = keptMedium;
    auto background = frame.graph.ExportTexture(traced.background);
    history.background = background ? background.Value() : RenderHandle{};
    RenderHandle madeMedium;
    ErrorCode error = background ? ErrorCode::None : background.Error();
    if (background && keptMedium.IsNull() && !traced.medium.IsNull()) {
        auto medium = frame.graph.ExportBuffer(traced.medium, graphics::ResourceAccess::SrvCompute);
        madeMedium = medium ? medium.Value() : RenderHandle{};
        history.medium = madeMedium;
        error = medium ? ErrorCode::None : medium.Error();
    }

    auto recorded = error == ErrorCode::None ? list.Record(history, frame.retired)
                                             : Result<void>::Failure(error);
    if (!recorded) {
        HandBackResource(history.color, frame.retired, PathTracingImageLabel);
        HandBackResource(history.background, frame.retired, PathTracingImageLabel);
        HandBackResource(madeMedium, frame.retired, PathTracingImageLabel);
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
    inputs.sample = AdvancePathTracingAccumulation(accumulation, state.Value());
    PathTracingTargets image;
    RenderHandle keptMedium;
    if (inputs.sample != 0) {
        // 표본이 있었다면 이력도 있다.
        auto color = frame.graph.ImportTexture(history->color, "PathTracingPreviousColor");
        auto background =
            frame.graph.ImportTexture(history->background, "PathTracingPreviousBackground");
        if (!color || !background) {
            return Result<void>::Failure(!color ? color.Error() : background.Error());
        }

        image = PathTracingTargets{color.Value(), background.Value(), {}};
        keptMedium = history->medium;
        if (!keptMedium.IsNull()) {
            auto medium = frame.graph.ImportBuffer(keptMedium, "PathTracingPreviousMedium");
            if (!medium) {
                return Result<void>::Failure(medium.Error());
            }

            image.medium = medium.Value();
        }
    }

    if (inputs.sample < inputs.settings.samplesPerPixel) {
        inputs.historyColor = image.color;
        inputs.historyBackground = image.background;
        inputs.historyMedium = image.medium;
        auto traced = AddPathTracingPasses(frame, pathTracing_, inputs);
        if (!traced) {
            return Result<void>::Failure(traced.Error());
        }

        image = traced.Value();
        if (auto recorded = RecordPathTracing(frame, view.view.id, accumulation, image, keptMedium,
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
