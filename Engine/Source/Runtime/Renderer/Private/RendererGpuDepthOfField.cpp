#include <Renderer/RendererGpu.h>

#include <Core/Diagnostics/Log.h>
#include <Renderer/PostDepthOfField.h>
#include <Renderer/PostDepthOfFieldChain.h>
#include <Renderer/Renderer.h>
#include <Renderer/RendererLog.h>

// 렌더러가 view마다 DOF를 넣는 자리(Docs/Design/Renderer 51.5.9절 PP2d)다.
namespace rocks::render {

bool RendererGpu::DrawsDepthOfField(const RenderViewResult& view) noexcept {
    if (!DepthOfFieldEnabled(view.view) || view.skyLightCapture || view.reflectionCapture) {
        return false;
    }

    if (!depthOfField_.IsOpen()) {
        if (!depthOfFieldMissingReported_) {
            depthOfFieldMissingReported_ = true;
            Log::Error(LogRenderer, "Renderer has no depth of field shaders in the engine shader "
                                    "set (recook the engine shaders); depth of field is not drawn");
        }

        return false;
    }

    return true;
}

Result<void> RendererGpu::AddViewDepthOfField(
    const graphics::Device& device, RenderGraph& graph, PipelineCache& cache, SceneBuffers& buffers,
    Array<RenderHandle>& retired, const RenderViewResult& view, RendererSceneOutput& output,
    IntVec2 bufferSize, GraphTexture& exposure, RenderHandle& exposureHandle) noexcept {
    // 직전 노출이다(SSR 시간 필터와 같은 항목 — cut에도 남는다).
    for (const ExposureEntry& entry : buffers.temporalExposure) {
        if (!(entry.view == view.view.id) || !exposure.IsNull()) {
            continue;
        }

        auto imported = graph.ImportTexture(entry.handle, "DepthOfFieldExposure");
        if (!imported) {
            return Result<void>::Failure(imported.Error());
        }

        exposure = imported.Value();
        exposureHandle = entry.handle;
    }

    DepthOfFieldChainInputs inputs;
    inputs.view = &view.view;
    inputs.sceneColor = output.sceneColor;
    inputs.sceneDepth = output.depth;
    inputs.bufferSize = bufferSize;
    inputs.velocity = output.velocity;
    inputs.exposure = exposure;
    inputs.clipToPrevClip = view.clipToPrevClip;
    inputs.reset = view.historyReset;
    for (const DepthOfFieldHistoryEntry& entry : buffers.previousDepthOfFieldHistory) {
        if (!(entry.view == view.view.id) || view.historyReset || !view.view.temporalAA) {
            continue;
        }

        auto color = graph.ImportTexture(entry.color, "DepthOfFieldHistory");
        if (!color) {
            return Result<void>::Failure(color.Error());
        }

        inputs.history.texture.color = color.Value();
        if (!entry.coc.IsNull()) {
            auto coc = graph.ImportTexture(entry.coc, "DepthOfFieldHistoryCoc");
            if (!coc) {
                return Result<void>::Failure(coc.Error());
            }

            inputs.history.texture.coc = coc.Value();
        }

        inputs.history.viewSize = entry.viewSize;
        inputs.history.divisor = entry.divisor;
        inputs.history.preExposure = entry.preExposure;
    }

    auto drawn = AddDepthOfFieldPasses(graph, device, cache, *shaders_, depthOfField_, inputs);
    if (!drawn) {
        return Result<void>::Failure(drawn.Error());
    }

    output.sceneColor = drawn.Value().sceneColor;
    const DepthOfFieldHistory& history = drawn.Value().history;
    if (history.texture.color.IsNull()) {
        return Result<void>::Success();
    }

    // 도중에 실패해도 export한 handle을 넘길 수 있게 자리를 먼저 확보한다.
    if (auto reserved = retired.TryReserve(retired.Size() + 2); !reserved) {
        return reserved;
    }

    auto color = graph.ExportTexture(history.texture.color);
    if (!color) {
        return Result<void>::Failure(color.Error());
    }

    DepthOfFieldHistoryEntry entry;
    entry.view = view.view.id;
    entry.color = color.Value();
    entry.viewSize = history.viewSize;
    entry.divisor = history.divisor;
    entry.preExposure = history.preExposure;
    if (!history.texture.coc.IsNull()) {
        auto coc = graph.ExportTexture(history.texture.coc);
        if (!coc) {
            (void)retired.TryPushBack(entry.color);
            return Result<void>::Failure(coc.Error());
        }

        entry.coc = coc.Value();
    }

    if (auto pushed = buffers.latestDepthOfFieldHistory.TryPushBack(entry); !pushed) {
        (void)retired.TryPushBack(entry.color);
        if (!entry.coc.IsNull()) {
            (void)retired.TryPushBack(entry.coc);
        }

        return pushed;
    }

    return Result<void>::Success();
}

} // namespace rocks::render
