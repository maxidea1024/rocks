#include "PostAntiAliasingCVars.h"

#include "PostSuperResolutionCVars.h"

#include <Config/CVar.h>
#include <Renderer/RendererSettings.h>

// anti-aliasing·upscale 설정이다(Docs/Design/Renderer 53.8절 FU8 — UE r.AntiAliasingMethod·
// r.Upscale.*·r.SMAA.*). 범위 밖 대입은 거부한다.
namespace rocks::render {

namespace post_anti_aliasing_cvars_detail {

constexpr PostSettings Defaults;

constinit CVar<int32> MethodVar =
    cvar::Var("render.anti_aliasing.method", static_cast<int32>(Defaults.antiAliasing))
        .Help("Anti-aliasing method: 0 none, 1 FXAA, 2 temporal AA, 4 temporal super resolution, 5 "
              "SMAA (UE r.AntiAliasingMethod). Multisampling is render.msaa_count.")
        .Validate([](const int32& value) noexcept -> StringView {
            switch (static_cast<AntiAliasingMethod>(value)) {
            case AntiAliasingMethod::None:
            case AntiAliasingMethod::Fxaa:
            case AntiAliasingMethod::TemporalAA:
            case AntiAliasingMethod::TemporalSuperResolution:
            case AntiAliasingMethod::Smaa:
                return StringView();
            }

            return "must be 0, 1, 2, 4 or 5";
        });

constinit CVar<int32> UpscaleQualityVar =
    cvar::Var("render.upscale.quality", static_cast<int32>(Defaults.upscaleMethod))
        .Help("Filter of the spatial upscale: 0 nearest, 1 bilinear, 2 directional blur with "
              "unsharp mask, 3 Catmull-Rom, 4 Lanczos-3, 5 Gaussian with unsharp mask (UE "
              "r.Upscale.Quality).")
        .Range(0, static_cast<int32>(LastUpscaleMethod));

constinit CVar<float> UpscaleSoftnessVar =
    cvar::Var("render.upscale.softness", Defaults.upscaleSoftness)
        .Help("Sharpening of the Gaussian upscale filter: 1 normal, 0 pure Gaussian. Reduce it if "
              "ringing is visible (UE r.Upscale.Softness).")
        .Range(0.0f, 1.0f);

constinit CVar<float> UpscaleSharpeningVar =
    cvar::Var("render.upscale.sharpening", Defaults.upscaleSharpening)
        .Help("Sharpening of the spatial upscale output, 0 off (UE r.Upscale.Sharpening).")
        .Range(0.0f, 1.0f);

constinit CVar<int32> SmaaQualityVar =
    cvar::Var("render.smaa.quality", static_cast<int32>(Defaults.smaa.quality))
        .Help("SMAA quality: 0 low, 1 medium, 2 high, 3 ultra (UE r.SMAA.Quality).")
        .Range(0, static_cast<int32>(LastSmaaQuality));

constinit CVar<int32> SmaaEdgeModeVar =
    cvar::Var("render.smaa.edge_mode", static_cast<int32>(Defaults.smaa.edgeMode))
        .Help("SMAA edge detection: 0 color, 1 luminance (UE r.SMAA.EdgeMode).")
        .Range(0, static_cast<int32>(SmaaEdgeMode::Luma));

constinit CVar<int32> SmaaVisualizationVar =
    cvar::Var("render.smaa.visualization", static_cast<int32>(Defaults.smaa.visualization))
        .Help("SMAA visualization: 0 off, 1 edges, 2 blending weights, 3 blended pixels in red "
              "(UE r.SMAA.DebugVisualization).")
        .Range(0, static_cast<int32>(SmaaVisualization::Blended));

} // namespace post_anti_aliasing_cvars_detail

Result<void> RegisterAntiAliasingCVars(config::ConfigContext& context) noexcept {
    namespace cvars = post_anti_aliasing_cvars_detail;
    if (auto registered = RegisterSuperResolutionCVars(context); !registered) {
        return registered;
    }

    return context.Register(cvars::MethodVar, cvars::UpscaleQualityVar, cvars::UpscaleSoftnessVar,
                            cvars::UpscaleSharpeningVar, cvars::SmaaQualityVar,
                            cvars::SmaaEdgeModeVar, cvars::SmaaVisualizationVar);
}

void FillPostAntiAliasingSettings(PostSettings& out) noexcept {
    namespace cvars = post_anti_aliasing_cvars_detail;
    out.antiAliasing = static_cast<AntiAliasingMethod>(cvars::MethodVar.Get());
    out.upscaleMethod = static_cast<UpscaleMethod>(cvars::UpscaleQualityVar.Get());
    out.upscaleSoftness = cvars::UpscaleSoftnessVar.Get();
    out.upscaleSharpening = cvars::UpscaleSharpeningVar.Get();
    FillSuperResolutionSettings(out.superResolution);
    out.smaa.quality = static_cast<uint32>(cvars::SmaaQualityVar.Get());
    out.smaa.edgeMode = static_cast<SmaaEdgeMode>(cvars::SmaaEdgeModeVar.Get());
    out.smaa.visualization = static_cast<SmaaVisualization>(cvars::SmaaVisualizationVar.Get());
}

} // namespace rocks::render
