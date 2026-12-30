#include "CustomDepthCVars.h"

#include <Config/CVar.h>
#include <Renderer/CustomDepth.h>
#include <Renderer/RendererSettings.h>

// 설정 render.custom_depth*다(Docs/Design/Renderer 51.9.5절 PP6b — UE r.CustomDepth·
// r.CustomDepth.Order·r.CustomDepthTemporalAAJitter). 범위 밖 대입은 거부한다.
namespace rocks::render {

namespace custom_depth_cvars_detail {

constinit CVar<int32> ModeVar =
    cvar::Var("render.custom_depth", 1)
        .Help("Custom depth pass: 0 off, 1 and 2 depth only, 3 depth and stencil (UE "
              "r.CustomDepth).")
        .Range(0, MaxCustomDepthMode);

constinit CVar<int32> OrderVar =
    cvar::Var("render.custom_depth.order", 2)
        .Help("When custom depth is drawn: 0 before the base pass, 1 after it, 2 before it only "
              "in views with DBuffer decals (UE r.CustomDepth.Order).")
        .Range(0, MaxCustomDepthOrder);

constinit CVar<int32> TemporalAaJitterVar =
    cvar::Var("render.custom_depth.temporal_aa_jitter", 1)
        .Help("Keep the temporal AA jitter in the custom depth pass; 0 removes it (UE "
              "r.CustomDepthTemporalAAJitter).")
        .Range(0, 1);

} // namespace custom_depth_cvars_detail

Result<void> RegisterCustomDepthCVars(config::ConfigContext& context) noexcept {
    namespace cvars = custom_depth_cvars_detail;
    return context.Register(cvars::ModeVar, cvars::OrderVar, cvars::TemporalAaJitterVar);
}

void FillViewCustomDepthSettings(ViewCustomDepthSettings& out) noexcept {
    namespace cvars = custom_depth_cvars_detail;
    out.mode = cvars::ModeVar.Get();
    out.order = cvars::OrderVar.Get();
    out.temporalAaJitter = cvars::TemporalAaJitterVar.Get() != 0;
}

} // namespace rocks::render
