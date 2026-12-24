#include "DisplayOutputCVars.h"

#include <Config/CVar.h>
#include <Core/Math/MathUtility.h>
#include <Graphics/DeviceTypes.h>
#include <Platform/PlatformMath.h>
#include <Renderer/DisplayOutput.h>
#include <Renderer/RendererSettings.h>

// 표시 출력 설정이다(Docs/Design/Renderer 51.8.15절 PP5d1 — UE r.HDR.*·r.TonemapperGamma·
// UEngine::DisplayGamma). 범위 밖 대입은 거부한다.
namespace rocks::render {

namespace display_output_cvars_detail {

constexpr ViewDisplayOutput Defaults;
constexpr int32 AutomaticEncoding = -1;
constexpr float DefaultMinNitsLog10 = -4.0f;

constinit CVar<int32> HdrEnableVar =
    cvar::Var("render.hdr.enable", 0)
        .Help("Uses high dynamic range output when the display has it turned on (UE "
              "r.HDR.EnableHDROutput).")
        .Range(0, 1);

constinit CVar<int32> EncodingVar =
    cvar::Var("render.display.encoding", AutomaticEncoding)
        .Help("Display output: -1 automatic, 0 sRGB, 1 Rec.709, 2 gamma, 3 high dynamic range, "
              "4 linear without the tone curve, 5 linear with the tone curve (UE "
              "r.HDR.Display.OutputDevice).")
        .Range(AutomaticEncoding, static_cast<int32>(LastDisplayEncoding));

constinit CVar<int32> GamutVar =
    cvar::Var("render.display.gamut", static_cast<int32>(Defaults.gamut))
        .Help("Primaries of standard range output: 0 sRGB, 1 Display P3, 2 Rec.2020 (UE "
              "r.HDR.Display.ColorGamut).")
        .Range(0, static_cast<int32>(ColorGamut::Rec2020));

constinit CVar<float> DisplayGammaVar =
    cvar::Var("render.display.gamma", Defaults.displayGamma)
        .Help("Brightness adjustment of the player. 2.2 leaves filmic colors unchanged (UE "
              "UEngine::DisplayGamma).")
        .Range(MinDisplayGamma, MaxDisplayGamma);

constinit CVar<float> TonemapperGammaVar =
    cvar::Var("render.display.tonemapper_gamma", 0.0f)
        .Help("Encodes standard range output with this gamma instead of sRGB when it is at least "
              "0.5 (UE r.TonemapperGamma).")
        .Range(0.0f, MaxDisplayGamma);

constinit CVar<float> MinNitsVar =
    cvar::Var("render.hdr.min_nits_log10", DefaultMinNitsLog10)
        .Help("Base 10 logarithm of the darkest luminance of the display in nits, used by ACES "
              "1.3 (UE r.HDR.Display.MinLuminanceLog10).")
        .Range(-6.0f, 0.0f);

constinit CVar<float> MiddleNitsVar =
    cvar::Var("render.hdr.middle_nits", Defaults.middleNits)
        .Help("Luminance of middle grey in nits, used by ACES 1.3 (UE "
              "r.HDR.Display.MidLuminance).")
        .Range(1.5f, 90.0f);

constinit CVar<float> MaxNitsVar =
    cvar::Var("render.hdr.max_nits", 0.0f)
        .Help("Brightest luminance of the display in nits. Below 100 it comes from the display, "
              "or is 1000 when the display does not report it (UE r.HDR.Display.MaxLuminance).")
        .Range(0.0f, MaxPeakNits);

constinit CVar<int32> OverrideMaxNitsVar =
    cvar::Var("render.hdr.override_max_nits", 0)
        .Help("Uses render.hdr.max_nits even when the display reports its luminance (UE "
              "r.HDR.Display.OverrideOSMaxLuminance).")
        .Range(0, 1);

constinit CVar<float> PaperWhiteVar =
    cvar::Var("render.hdr.paper_white", Defaults.paperWhiteNits)
        .Help("Luminance of standard range white on a high dynamic range display in nits (UE "
              "r.HDR.PaperWhite).")
        .Range(80.0f, 1000.0f);

float PeakNits(const graphics::SwapChainDisplay* display) noexcept {
    const float setting = MaxNitsVar.Get();
    const bool hasSetting = setting >= MinPeakNits;
    const bool reported = display != nullptr && display->maxNits > 0.0f;
    if (reported && !(hasSetting && OverrideMaxNitsVar.Get() != 0)) {
        return math::Clamp(display->maxNits, MinPeakNits, MaxPeakNits);
    }

    return hasSetting ? setting : Defaults.peakNits;
}

DisplayEncoding Encoding(const graphics::SwapChainDisplay* display) noexcept {
    const int32 setting = EncodingVar.Get();
    if (setting != AutomaticEncoding) {
        return static_cast<DisplayEncoding>(setting);
    }

    if (HdrEnableVar.Get() != 0 && display != nullptr && display->hdr) {
        return DisplayEncoding::Hdr;
    }

    return TonemapperGammaVar.Get() >= MinDisplayGamma ? DisplayEncoding::Gamma
                                                       : DisplayEncoding::Srgb;
}

} // namespace display_output_cvars_detail

Result<void> RegisterDisplayOutputCVars(config::ConfigContext& context) noexcept {
    namespace cvars = display_output_cvars_detail;
    return context.Register(cvars::HdrEnableVar, cvars::EncodingVar, cvars::GamutVar,
                            cvars::DisplayGammaVar, cvars::TonemapperGammaVar, cvars::MinNitsVar,
                            cvars::MiddleNitsVar, cvars::MaxNitsVar, cvars::OverrideMaxNitsVar,
                            cvars::PaperWhiteVar);
}

bool HdrOutputSetting() noexcept {
    return display_output_cvars_detail::HdrEnableVar.Get() != 0;
}

float HdrPaperWhiteSetting() noexcept {
    return display_output_cvars_detail::PaperWhiteVar.Get();
}

void FillViewDisplayOutput(ViewDisplayOutput& out,
                           const graphics::SwapChainDisplay* display) noexcept {
    namespace cvars = display_output_cvars_detail;
    out = ViewDisplayOutput{};
    out.encoding = cvars::Encoding(display);
    out.gamut = static_cast<ColorGamut>(cvars::GamutVar.Get());
    out.displayGamma = cvars::DisplayGammaVar.Get();
    const float encodingGamma = cvars::TonemapperGammaVar.Get();
    if (encodingGamma >= MinDisplayGamma) {
        out.encodingGamma = encodingGamma;
    }

    out.minNits = platform::PlatformMath::Pow(10.0f, cvars::MinNitsVar.Get());
    out.middleNits = cvars::MiddleNitsVar.Get();
    out.peakNits = cvars::PeakNits(display);
    out.paperWhiteNits = cvars::PaperWhiteVar.Get();
    if (display != nullptr) {
        for (uint32 axis = 0; axis < 2; ++axis) {
            out.limiting.red[axis] = static_cast<double>(display->red[axis]);
            out.limiting.green[axis] = static_cast<double>(display->green[axis]);
            out.limiting.blue[axis] = static_cast<double>(display->blue[axis]);
            out.limiting.white[axis] = static_cast<double>(display->white[axis]);
        }
    }
}

} // namespace rocks::render
