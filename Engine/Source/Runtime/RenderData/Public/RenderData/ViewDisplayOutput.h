#pragma once

#include <Base/Types.h>
#include <RenderData/ColorGamut.h>

// view 하나를 어떤 화면 값으로 낼지다(Docs/Design/Renderer 51.8.15절 PP5d1 — UE
// FTonemapperOutputDeviceParameters·r.HDR.*). 호스트가 render::FillViewDisplayOutput으로 채운다.
// 기본값은 SDR sRGB 화면이다. 표시 대상의 형식은 render::DisplayOutputFormat(output)이다.
//
// 사용 예(1000 nit HDR 화면):
//   render::ViewDesc desc;
//   desc.displayOutput.encoding = render::DisplayEncoding::Hdr;
//   desc.displayOutput.peakNits = 1000.0f;
//   desc.outputTarget = hdrTarget;   // RGBA16Float
namespace rocks::render {

enum class DisplayEncoding : uint8 {
    // RGBA8UnormSrgb 대상에 그 곡선의 신호를 남긴다.
    Srgb = 0,
    Rec709 = 1,
    // 지수 1 ÷ encodingGamma다.
    Gamma = 2,
    // RGBA16Float 대상에 선형 sRGB 원색을 쓴다. 1.0이 paperWhiteNits이고 1을 넘거나 음수일 수 있다.
    Hdr = 3,
    // RGBA16Float 대상의 선형 sRGB다. 앞의 것은 색 보정까지만, 뒤의 것은 톤 곡선까지 건 색이다.
    LinearNoToneCurve = 4,
    LinearWithToneCurve = 5
};

inline constexpr DisplayEncoding LastDisplayEncoding = DisplayEncoding::LinearWithToneCurve;

struct ViewDisplayOutput {
    DisplayEncoding encoding = DisplayEncoding::Srgb;
    // Srgb·Rec709·Gamma 출력의 원색이다(Srgb·DisplayP3·Rec2020). 다른 출력은 쓰지 않는다.
    ColorGamut gamut = ColorGamut::Srgb;
    // 사용자가 밝기를 맞추는 값이다. Filmic 표시 색에 지수 2.2 ÷ displayGamma를 건다.
    float displayGamma = 2.2f;
    float encodingGamma = 2.2f;
    // HDR 화면의 휘도(nit)다. min·middle은 ACES 1.3만 쓴다.
    float minNits = 1.0e-4f;
    float middleNits = 15.0f;
    float peakNits = 1000.0f;
    // SDR 흰색이 놓이는 휘도(nit)다.
    float paperWhiteNits = 203.0f;
    // HDR 화면이 낼 수 있는 원색이다.
    ColorChromaticities limiting = DisplayP3Chromaticities;

    bool operator==(const ViewDisplayOutput&) const noexcept = default;
};

} // namespace rocks::render
