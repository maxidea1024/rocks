#include <Renderer/RendererGpu.h>

#include "RendererMaterialDraw.h"

#include <Core/Diagnostics/Log.h>
#include <Renderer/PostLens.h>
#include <Renderer/Renderer.h>
#include <Renderer/RendererLog.h>

// 렌더러가 view마다 렌즈·필름 효과의 텍스처와 셰이더를 잇는(Docs/Design/Renderer 51.7절 PP4)
// 자리다.
namespace rocks::render {

Result<void> RendererGpu::PrepareLens(graphics::Device& device, const RenderHandleTable& handles,
                                      RenderGraph& graph, Array<ImportedTexture>& imported,
                                      const RenderViewResult& view, PostLensInputs& inputs,
                                      PostChainInputs& post) noexcept {
    const PostSettings& settings = view.view.post;
    const PostLensSettings& lens = settings.lens;
    if (!view.view.postProcessing) {
        return Result<void>::Success();
    }

    const bool grain = lens.filmGrainIntensity > 0.0f;
    const bool flares = LensFlareEnabled(settings, view.view.lensSettings);
    if ((grain || flares) && !lens_.IsOpen() && !lensMissingReported_) {
        lensMissingReported_ = true;
        Log::Error(LogRenderer, "Renderer has no lens shaders in the engine shader set (recook "
                                "the engine shaders); film grain and lens flares are not drawn");
    }

    struct Slot {
        RenderTextureRef source;
        PostLensTexture* target;
        bool used;
        const char* name;
        const char* fallback;
    };

    const Slot slots[LensTextureReportCount] = {
        {lens.bloomDirtMask, &inputs.bloomDirtMask,
         lens.bloomDirtMaskIntensity > 0.0f && settings.bloomIntensity > 0.0f, "bloom dirt mask",
         "bloom is drawn without dirt"},
        {lens.vignetteTexture, &inputs.vignette,
         lens.vignetteType == VignetteType::Texture && settings.vignetteIntensity > 0.0f,
         "vignette texture", "the view is drawn without a vignette"},
        {lens.filmGrainTexture, &inputs.filmGrain, grain, "film grain texture",
         "the built-in grain is used"},
        {lens.lensFlareBokehShape, &inputs.lensFlareBokeh, flares, "lens flare bokeh shape",
         "the built-in shape is used"}};
    for (uint32 index = 0; index < LensTextureReportCount; ++index) {
        const Slot& slot = slots[index];
        if (!slot.used || slot.source.IsNull()) {
            continue;
        }

        auto texture = ImportSettingTexture(device, handles, graph, imported, slot.source);
        if (!texture) {
            return Result<void>::Failure(texture.Error());
        }

        SettingTexture found = texture.Value();
        if (found.reason == nullptr && (found.size.x <= 0 || found.size.y <= 0)) {
            found.reason = "has an unknown size on this device";
        }

        TextureReportSet& reported = lensTexturesReported_[index];
        if (found.reason == nullptr) {
            slot.target->texture = found.texture;
            slot.target->size = found.size;
            slot.target->mips = found.mips;
            reported.Forget(slot.source);
        } else if (reported.Report(slot.source)) {
            Log::Warning(LogRenderer, "The {Name} of view {Index} {Reason}; {Fallback}", slot.name,
                         view.view.id.slot.index, found.reason, slot.fallback);
        }
    }

    inputs.shaders = &lens_;
    inputs.shaderSet = shaders_;
    inputs.settings = view.view.lensSettings;
    post.lens = &inputs;
    return Result<void>::Success();
}

Result<RendererGpu::ViewLensDistortion>
RendererGpu::PrepareLensDistortion(RenderGraph& graph, PipelineCache& cache,
                                   const RenderViewResult& view) noexcept {
    using ResultType = Result<ViewLensDistortion>;
    ViewLensDistortion distortion;
    if (view.reflectionCapture) {
        return ResultType::Success(distortion);
    }

    distortion.plan = MakeLensDistortionPlan(view.view);
    if (distortion.plan.problem != nullptr && !lensDistortionProblemReported_) {
        lensDistortionProblemReported_ = true;
        Log::Warning(LogRenderer, "View {Index} is drawn without lens distortion: {Reason}",
                     view.view.id.slot.index, distortion.plan.problem);
    }

    if (!distortion.plan.enabled) {
        return ResultType::Success(distortion);
    }

    if (!lensDistortion_.IsOpen()) {
        if (!lensDistortionMissingReported_) {
            lensDistortionMissingReported_ = true;
            Log::Error(LogRenderer, "Renderer has no lens distortion shaders in the engine shader "
                                    "set (recook the engine shaders); the view is not distorted");
        }

        return ResultType::Success(distortion);
    }

    auto lut = AddLensDistortionLutPass(graph, cache, *shaders_, lensDistortion_, distortion.plan);
    if (!lut) {
        return ResultType::Failure(lut.Error());
    }

    distortion.lut = lut.Value();
    return ResultType::Success(distortion);
}

Result<RendererGpu::TracedHistory> RendererGpu::StraightenHistory(RenderGraph& graph,
                                                                  PipelineCache& cache,
                                                                  const TemporalHistoryEntry& entry,
                                                                  GraphTexture imported) noexcept {
    using ResultType = Result<TracedHistory>;
    TracedHistory history{imported, entry.size, entry.rectMin, entry.rectSize};
    if (!entry.distortion.enabled) {
        return ResultType::Success(history);
    }

    if (!lensDistortion_.IsOpen()) {
        history.color = GraphTexture{};
        return ResultType::Success(history);
    }

    auto lut = AddLensDistortionLutPass(graph, cache, *shaders_, lensDistortion_, entry.distortion);
    if (!lut) {
        return ResultType::Failure(lut.Error());
    }

    LensWarpInputs warp;
    warp.color = imported;
    warp.extent = entry.size;
    warp.rectMin = entry.rectMin;
    warp.rectSize = entry.rectSize;
    warp.lut = lut.Value();
    warp.lutSize = entry.distortion.lutSize;
    warp.straighten = true;
    auto straight = AddLensWarpPass(graph, cache, *shaders_, lensDistortion_, warp);
    if (!straight) {
        return ResultType::Failure(straight.Error());
    }

    history = TracedHistory{straight.Value(), entry.rectSize, IntVec2(0, 0), entry.rectSize};
    return ResultType::Success(history);
}

Result<RendererGpu::TracedHistory>
RendererGpu::TraceTemporalHistory(RenderGraph& graph, PipelineCache& cache,
                                  const TemporalHistoryEntry& entry,
                                  GraphTexture& imported) noexcept {
    if (imported.IsNull()) {
        auto history = graph.ImportTexture(entry.handle, "PostTemporalHistory");
        if (!history) {
            return Result<TracedHistory>::Failure(history.Error());
        }

        imported = history.Value();
    }

    return StraightenHistory(graph, cache, entry, imported);
}

} // namespace rocks::render
