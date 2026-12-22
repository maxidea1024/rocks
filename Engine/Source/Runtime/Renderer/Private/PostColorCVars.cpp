#include "PostColorCVars.h"

#include <Config/CVar.h>
#include <Renderer/PostColor.h>
#include <Renderer/RendererSettings.h>

// 색 보정·톤 매핑 LUT·ACES 설정이다(Docs/Design/Renderer 51.8.2절 PP5a — UE r.Color.*·r.LUT.*·
// r.HDR.Aces.*). 범위 밖 대입은 거부한다.
namespace rocks::render {

namespace post_color_cvars_detail {

constexpr ViewColorSettings Defaults;
// 배율은 0보다 커야 한다.
constexpr float MinSceneColorMultiplier = 1.0e-4f;

constinit CVar<int32> GradingVar =
    cvar::Var("render.color.grading", 1)
        .Help("Color grading: 0 uses the default grading and film curve, 1 the view settings (UE "
              "r.Color.Grading).")
        .Range(0, 1);

constinit CVar<float> MinVar =
    cvar::Var("render.color.min", Defaults.colorMin)
        .Help("Display color that black maps to after tone mapping (UE r.Color.Min).")
        .Range(-MaxColorMapping, MaxColorMapping);

constinit CVar<float> MidVar =
    cvar::Var("render.color.mid", Defaults.colorMid)
        .Help("Display color that 0.5 maps to after tone mapping (UE r.Color.Mid).")
        .Range(-MaxColorMapping, MaxColorMapping);

constinit CVar<float> MaxVar =
    cvar::Var("render.color.max", Defaults.colorMax)
        .Help("Display color that white maps to after tone mapping (UE r.Color.Max).")
        .Range(-MaxColorMapping, MaxColorMapping);

constinit CVar<int32> LutSizeVar =
    cvar::Var("render.lut.size", Defaults.lutSize)
        .Help("Side of the tone mapping lookup table (UE r.LUT.Size).")
        .Range(MinColorLutSize, MaxColorLutSize);

constinit CVar<int32> InnerLutSizeVar =
    cvar::Var("render.lut.inner_size", Defaults.innerLutSize)
        .Help("Side of the lookup table that holds the ACES output transform (UE "
              "r.LUT.Inner.Size).")
        .Range(MinColorLutSize, MaxInnerColorLutSize);

constinit CVar<int32> LutShaperVar =
    cvar::Var("render.lut.shaper", Defaults.lutShaper)
        .Help("Spacing of the tone mapping lookup table: 0 logarithmic, 1 PQ (UE r.LUT.Shaper).")
        .Range(0, 1);

constinit CVar<int32> TonemappingMethodVar =
    cvar::Var("render.lut.tonemapping_method", Defaults.tonemappingMethod)
        .Help("Tone mapping: -1 the view setting, 0 filmic, 1 ACES (UE r.LUT.TonemappingMethod).")
        .Range(-1, static_cast<int32>(LastTonemappingMethod));

constinit CVar<int32> SdrInverseEotfVar =
    cvar::Var("render.lut.sdr_inverse_eotf", Defaults.sdrInverseEotf)
        .Help("Curve that standard range displays are assumed to decode with: -1 sRGB for filmic "
              "and BT.1886 for ACES, 0 sRGB, 1 BT.1886 (UE r.LUT.TonemappingSDRInvEOTF).")
        .Range(-1, 1);

constinit CVar<int32> AcesVersionVar =
    cvar::Var("render.hdr.aces.version", Defaults.acesVersion)
        .Help("ACES output transform: 1 for ACES 1.3, 2 for ACES 2.0 (UE r.HDR.Aces.Version).")
        .Range(1, 2);

constinit CVar<float> AcesSceneColorMultiplierVar =
    cvar::Var("render.hdr.aces.scene_color_multiplier", Defaults.acesSceneColorMultiplier)
        .Help("Scene color multiplier before the ACES output transform (UE "
              "r.HDR.Aces.SceneColorMultiplier).")
        .Range(MinSceneColorMultiplier, MaxAcesSceneColorMultiplier);

constinit CVar<float> AcesGamutCompressionVar =
    cvar::Var("render.hdr.aces.gamut_compression", Defaults.acesGamutCompression)
        .Help("How much ACES 1.3 compresses colors outside its gamut, 0 to 1 (UE "
              "r.HDR.Aces.GamutCompression).")
        .Range(0.0f, 1.0f);

} // namespace post_color_cvars_detail

Result<void> RegisterColorCVars(config::ConfigContext& context) noexcept {
    namespace cvars = post_color_cvars_detail;
    return context.Register(cvars::GradingVar, cvars::MinVar, cvars::MidVar, cvars::MaxVar,
                            cvars::LutSizeVar, cvars::InnerLutSizeVar, cvars::LutShaperVar,
                            cvars::TonemappingMethodVar, cvars::SdrInverseEotfVar,
                            cvars::AcesVersionVar, cvars::AcesSceneColorMultiplierVar,
                            cvars::AcesGamutCompressionVar);
}

void FillViewColorSettings(ViewColorSettings& out) noexcept {
    namespace cvars = post_color_cvars_detail;
    out.grading = cvars::GradingVar.Get() != 0;
    out.colorMin = cvars::MinVar.Get();
    out.colorMid = cvars::MidVar.Get();
    out.colorMax = cvars::MaxVar.Get();
    out.lutSize = cvars::LutSizeVar.Get();
    out.innerLutSize = cvars::InnerLutSizeVar.Get();
    out.lutShaper = cvars::LutShaperVar.Get();
    out.tonemappingMethod = cvars::TonemappingMethodVar.Get();
    out.sdrInverseEotf = cvars::SdrInverseEotfVar.Get();
    out.acesVersion = cvars::AcesVersionVar.Get();
    out.acesSceneColorMultiplier = cvars::AcesSceneColorMultiplierVar.Get();
    out.acesGamutCompression = cvars::AcesGamutCompressionVar.Get();
}

} // namespace rocks::render
