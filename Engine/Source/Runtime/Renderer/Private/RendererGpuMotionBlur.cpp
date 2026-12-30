#include <Renderer/RendererGpu.h>

#include <Core/Diagnostics/Log.h>
#include <Renderer/PostMotionBlur.h>
#include <Renderer/PostVisualizeMotion.h>
#include <Renderer/Renderer.h>
#include <Renderer/RendererLog.h>

// 렌더러가 view마다 motion blur를 그릴지 정하고(Docs/Design/Renderer 51.6.7절 PP3c) 움직임 가시화
// 입력을 잇는(51.6.8절 PP3d·PP3e) 자리다.
namespace rocks::render {

bool RendererGpu::DrawsMotionBlur(const RenderViewResult& view,
                                  const RendererSceneOutput& output) noexcept {
    if (!MotionBlurEnabled(view.view) || view.historyReset || view.skyLightCapture ||
        view.reflectionCapture || output.velocity.IsNull() || output.depth.IsNull()) {
        return false;
    }

    if (!motionBlur_.IsOpen()) {
        if (!motionBlurMissingReported_) {
            motionBlurMissingReported_ = true;
            Log::Error(LogRenderer, "Renderer has no motion blur shaders in the engine shader set "
                                    "(recook the engine shaders); motion blur is not drawn");
        }

        return false;
    }

    return true;
}

Result<void> RendererGpu::PrepareMotionVisualization(
    RenderGraph& graph, const SceneBuffers& buffers, const RenderViewResult& view,
    const RendererSceneOutput& output, MotionBlurVisualization& motionBlur,
    PostMotionVisualizationInputs& inputs, PostChainInputs& post) noexcept {
    const bool visualizesBlur = MotionBlurVisualized(view.view);
    if ((!visualizesBlur && !view.view.visualizeReprojection) || view.skyLightCapture ||
        view.reflectionCapture) {
        return Result<void>::Success();
    }

    if (visualizesBlur) {
        motionBlur = MakeMotionBlurVisualization(view.view, view.previousViewHash);
        inputs.motionBlur = &motionBlur;
    }

    inputs.reprojection = view.view.visualizeReprojection;
    inputs.depth = output.depth;
    inputs.velocity = output.velocity;
    inputs.clipToPrevClip = view.clipToPrevClip;
    inputs.orthographic = view.view.projection == ViewProjection::Orthographic;
    for (const ReprojectionColorEntry& entry : buffers.previousReprojectionColor) {
        if (!inputs.reprojection || !(entry.view == view.view.id)) {
            continue;
        }

        auto previous = graph.ImportTexture(entry.handle, "PostReprojectionPrevious");
        if (!previous) {
            return Result<void>::Failure(previous.Error());
        }

        inputs.previousColor = previous.Value();
        inputs.previousColorSize = entry.size;
    }

    post.motionVisualization = &inputs;
    return Result<void>::Success();
}

Result<void> RendererGpu::KeepReprojectionColor(RenderGraph& graph, SceneBuffers& buffers,
                                                Array<RenderHandle>& retired, ViewId view,
                                                const PostChainOutputs& outputs) noexcept {
    if (outputs.reprojectionColor.IsNull()) {
        return Result<void>::Success();
    }

    // 도중에 실패해도 export한 handle을 넘길 수 있게 자리를 먼저 확보한다.
    if (auto reserved = retired.TryReserve(retired.Size() + 1); !reserved) {
        return reserved;
    }

    auto exported = graph.ExportTexture(outputs.reprojectionColor);
    if (!exported) {
        return Result<void>::Failure(exported.Error());
    }

    const ReprojectionColorEntry entry{view, exported.Value(), outputs.reprojectionColorSize};
    if (auto pushed = buffers.latestReprojectionColor.TryPushBack(entry); !pushed) {
        (void)retired.TryPushBack(entry.handle);
        return pushed;
    }

    return Result<void>::Success();
}

} // namespace rocks::render
