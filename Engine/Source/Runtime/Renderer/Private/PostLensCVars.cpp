#include "PostLensCVars.h"

#include <Config/CVar.h>
#include <Renderer/PostLens.h>
#include <Renderer/RendererSettings.h>

// 렌즈·필름 설정이다(Docs/Design/Renderer 51.7.2절 PP4 — UE r.SceneColorFringe*·r.FilmGrain*·
// r.LensFlareQuality·r.LensDistortion.*). 범위 밖 대입은 거부한다.
namespace rocks::render {

namespace post_lens_cvars_detail {

constexpr ViewLensSettings Defaults;

constinit CVar<int32> FringeQualityVar =
    cvar::Var("render.scene_color_fringe.quality", Defaults.fringeQuality)
        .Help("Chromatic aberration: 0 off, 1 on (UE r.SceneColorFringeQuality).")
        .Range(0, MaxFringeQuality);

constinit CVar<float> FringeMaxVar =
    cvar::Var("render.scene_color_fringe.max", Defaults.fringeMax)
        .Help("Largest chromatic aberration intensity in percent; -1 does not limit it (UE "
              "r.SceneColorFringe.Max).")
        .Range(-1.0f, MaxFringePercent);

constinit CVar<int32> FilmGrainVar =
    cvar::Var("render.film_grain.enable", 1).Help("Draw film grain (UE r.FilmGrain).").Range(0, 1);

constinit CVar<int32> FilmGrainSequenceLengthVar =
    cvar::Var("render.film_grain.sequence_length", Defaults.filmGrainSequenceLength)
        .Help("Number of frames before the film grain offsets repeat (UE "
              "r.FilmGrain.SequenceLength).")
        .Range(1, MaxFilmGrainSequenceLength);

constinit CVar<int32> LensFlareQualityVar =
    cvar::Var("render.lens_flare.quality", Defaults.lensFlareQuality)
        .Help("Lens flare quality: 0 off, 1 to 3 build the flares at an eighth, a quarter or half "
              "of the resolution (UE r.LensFlareQuality).")
        .Range(0, MaxLensFlareQuality);

constinit CVar<float> LutPercentageVar =
    cvar::Var("render.lens_distortion.lut_screen_percentage", Defaults.distortionLutPercentage)
        .Help("Size of the lens distortion lookup texture in percent of the output size (UE "
              "r.LensDistortion.LUTScreenPercentage).")
        .Range(MinDistortionLutPercentage, MaxDistortionLutPercentage);

constinit CVar<float> AffectScreenPercentageVar =
    cvar::Var("render.lens_distortion.affect_screen_percentage",
              Defaults.distortionAffectsScreenPercentage)
        .Help("How much the render resolution rises to make up for the enlarged screen center of "
              "the lens distortion (UE r.LensDistortion.AffectScreenPercentage).")
        .Range(0.0f, 1.0f);

constinit CVar<float> PaniniDistanceVar =
    cvar::Var("render.lens_distortion.panini_d", Defaults.paniniDistance)
        .Help("Panini projection: 0 off, 1 cylindrical stereographic; values between fade it (UE "
              "r.LensDistortion.Panini.D). Views too wide for the projection are not distorted.")
        .Range(0.0f, MaxPaniniDistance);

constinit CVar<float> PaniniVerticalCompressionVar =
    cvar::Var("render.lens_distortion.panini_s", Defaults.paniniVerticalCompression)
        .Help("Panini vertical compression: 0 none, 1 hard (UE r.LensDistortion.Panini.S).")
        .Range(-MaxPaniniVerticalCompression, MaxPaniniVerticalCompression);

constinit CVar<float> PaniniScreenFitVar =
    cvar::Var("render.lens_distortion.panini_screen_fit", Defaults.paniniScreenFit)
        .Help("Panini screen fit: 0 fits vertically, 1 horizontally (UE "
              "r.LensDistortion.Panini.ScreenFit).")
        .Range(0.0f, 1.0f);

} // namespace post_lens_cvars_detail

Result<void> RegisterLensCVars(config::ConfigContext& context) noexcept {
    namespace cvars = post_lens_cvars_detail;
    return context.Register(cvars::FringeQualityVar, cvars::FringeMaxVar, cvars::FilmGrainVar,
                            cvars::FilmGrainSequenceLengthVar, cvars::LensFlareQualityVar,
                            cvars::LutPercentageVar, cvars::AffectScreenPercentageVar,
                            cvars::PaniniDistanceVar, cvars::PaniniVerticalCompressionVar,
                            cvars::PaniniScreenFitVar);
}

void FillViewLensSettings(ViewLensSettings& out) noexcept {
    namespace cvars = post_lens_cvars_detail;
    out.fringeQuality = cvars::FringeQualityVar.Get();
    out.fringeMax = cvars::FringeMaxVar.Get();
    out.filmGrain = cvars::FilmGrainVar.Get() != 0;
    out.filmGrainSequenceLength = cvars::FilmGrainSequenceLengthVar.Get();
    out.lensFlareQuality = cvars::LensFlareQualityVar.Get();
    out.distortionLutPercentage = cvars::LutPercentageVar.Get();
    out.distortionAffectsScreenPercentage = cvars::AffectScreenPercentageVar.Get();
    out.paniniDistance = cvars::PaniniDistanceVar.Get();
    out.paniniVerticalCompression = cvars::PaniniVerticalCompressionVar.Get();
    out.paniniScreenFit = cvars::PaniniScreenFitVar.Get();
}

} // namespace rocks::render
