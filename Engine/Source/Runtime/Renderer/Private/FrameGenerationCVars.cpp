#include "FrameGenerationCVars.h"

#include <Config/CVar.h>
#include <Renderer/FrameGeneration.h>
#include <Renderer/RendererSettings.h>

// 프레임 생성 설정이다(Docs/Design/Renderer 57.7절 FG4). 범위 밖 대입은 거부한다.
namespace rocks::render {

namespace frame_generation_cvars_detail {

constinit CVar<int32> MethodVar =
    cvar::Var("render.frame_generation", static_cast<int32>(FrameGenerationMethod::None))
        .Help("Shows a generated frame between two rendered frames: 0 off, 1 FSR. It adds about "
              "half a rendered frame of latency.")
        .Range(0, static_cast<int32>(FrameGenerationMethod::Fsr));

constinit CVar<int32> VisualizeVar =
    cvar::Var("render.frame_generation.visualize",
              static_cast<int32>(FrameInterpolationView::Scene))
        .Help("What the generated frames show: 0 the scene, 1 motion, 2 disocclusion.")
        .Range(0, static_cast<int32>(FrameInterpolationView::Disocclusion));

} // namespace frame_generation_cvars_detail

Result<void> RegisterFrameGenerationCVars(config::ConfigContext& context) noexcept {
    namespace cvars = frame_generation_cvars_detail;
    return context.Register(cvars::MethodVar, cvars::VisualizeVar);
}

void FillFrameGenerationSettings(FrameGenerationSettings& out) noexcept {
    namespace cvars = frame_generation_cvars_detail;
    out.method = static_cast<FrameGenerationMethod>(cvars::MethodVar.Get());
    out.view = static_cast<FrameInterpolationView>(cvars::VisualizeVar.Get());
}

} // namespace rocks::render
