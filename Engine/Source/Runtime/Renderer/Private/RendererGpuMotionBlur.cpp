#include <Renderer/RendererGpu.h>

#include <Core/Diagnostics/Log.h>
#include <Renderer/PostMotionBlur.h>
#include <Renderer/Renderer.h>
#include <Renderer/RendererLog.h>

// 렌더러가 view마다 motion blur를 그릴지 정하는 자리(Docs/Design/Renderer 51.6.7절 PP3c)다.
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

} // namespace rocks::render
