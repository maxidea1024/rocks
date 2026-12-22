#include "PostMotionBlurCVars.h"

#include <Config/CVar.h>
#include <Renderer/PostMotionBlur.h>
#include <Renderer/RendererSettings.h>

// 설정 render.motion_blur.*다(Docs/Design/Renderer 51.6.2절 PP3 — UE r.MotionBlurQuality·
// r.MotionBlur.*). 범위 밖 대입은 거부한다.
namespace rocks::render {

namespace post_motion_blur_cvars_detail {

constinit CVar<int32> QualityVar =
    cvar::Var("render.motion_blur.quality", 4)
        .Help("Motion blur quality: 0 off, 1 to 4 use at most 4, 8, 12 or 16 samples (UE "
              "r.MotionBlurQuality).")
        .Range(0, MaxMotionBlurQuality);

constinit CVar<float> ScaleVar = cvar::Var("render.motion_blur.scale", 1.0f)
                                     .Help("Scale of the motion blur amount (UE "
                                           "r.MotionBlur.Scale).")
                                     .Range(0.0f, MaxMotionBlurScale);

constinit CVar<float> AmountVar =
    cvar::Var("render.motion_blur.amount", -1.0f)
        .Help("Replaces the motion blur amount of the post process settings; -1 keeps it (UE "
              "r.MotionBlur.Amount).")
        .Range(-1.0f, 1.0f);

constinit CVar<float> MaxVar =
    cvar::Var("render.motion_blur.max", -1.0f)
        .Help("Replaces the largest motion blur length of the post process settings, in percent "
              "of the screen width; -1 keeps it (UE r.MotionBlur.Max).")
        .Range(-1.0f, MaxMotionBlurPercent);

constinit CVar<int32> TargetFpsVar =
    cvar::Var("render.motion_blur.target_fps", -1)
        .Help("Replaces the motion blur target frame rate of the post process settings: -1 keeps "
              "it, 0 follows the average frame time (UE r.MotionBlur.TargetFPS).")
        .Range(-1, MaxMotionBlurTargetFps);

constinit CVar<int32> DirectionsVar =
    cvar::Var("render.motion_blur.directions", 1)
        .Help("Number of motion directions blurred per tile (UE r.MotionBlur.Directions).")
        .Range(1, MaxMotionBlurDirections);

constinit CVar<int32> SeparableVar =
    cvar::Var("render.motion_blur.separable", 0)
        .Help("Run the motion blur filter a second time to smooth its noise (UE "
              "r.MotionBlurSeparable).")
        .Range(0, 1);

constinit CVar<int32> ScatterVar =
    cvar::Var("render.motion_blur.scatter", 0)
        .Help("Always dilate the tile velocities by drawing them instead of only when the largest "
              "blur is longer than three tiles (UE r.MotionBlurScatter).")
        .Range(0, 1);

constinit CVar<int32> HalfResGatherVar =
    cvar::Var("render.motion_blur.half_res_gather", 1)
        .Help("Gather tiles that move further than the sample count at half resolution (UE "
              "r.MotionBlur.HalfResGather).")
        .Range(0, 1);

constinit CVar<int32> VisualizeVar =
    cvar::Var("render.motion_blur.visualize", 0)
        .Help("Motion blur visualization: 0 arrows, 1 direction as hue and length as brightness, "
              "2 length as a plasma color map (UE r.MotionBlur.Visualize).")
        .Range(0, MaxMotionBlurVisualizeMode);

constinit CVar<int32> VisualizeDebugInformationVar =
    cvar::Var("render.motion_blur.visualize_debug_information", 1)
        .Help("Draw the checkerboard and text of the motion blur visualization (UE "
              "r.MotionBlur.VisualizeDebugInformation).")
        .Range(0, 1);

} // namespace post_motion_blur_cvars_detail

Result<void> RegisterMotionBlurCVars(config::ConfigContext& context) noexcept {
    namespace cvars = post_motion_blur_cvars_detail;
    return context.Register(cvars::QualityVar, cvars::ScaleVar, cvars::AmountVar, cvars::MaxVar,
                            cvars::TargetFpsVar, cvars::DirectionsVar, cvars::SeparableVar,
                            cvars::ScatterVar, cvars::HalfResGatherVar, cvars::VisualizeVar,
                            cvars::VisualizeDebugInformationVar);
}

void FillViewMotionBlurSettings(ViewMotionBlurSettings& out) noexcept {
    namespace cvars = post_motion_blur_cvars_detail;
    out.quality = cvars::QualityVar.Get();
    out.scale = cvars::ScaleVar.Get();
    out.amount = cvars::AmountVar.Get();
    out.max = cvars::MaxVar.Get();
    out.targetFps = cvars::TargetFpsVar.Get();
    out.directions = cvars::DirectionsVar.Get();
    out.separable = cvars::SeparableVar.Get() != 0;
    out.scatter = cvars::ScatterVar.Get() != 0;
    out.halfResGather = cvars::HalfResGatherVar.Get() != 0;
    out.visualizeMode = cvars::VisualizeVar.Get();
    out.visualizeDebugInformation = cvars::VisualizeDebugInformationVar.Get() != 0;
}

} // namespace rocks::render
