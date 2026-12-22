#include <Renderer/DisplayOutput.h>

#include <Core/Math/MathUtility.h>

// 표시 출력 설정의 규칙이다(Docs/Design/Renderer 51.8.15절 PP5d1).
namespace rocks::render {

namespace {

bool Inside(float value, float low, float high) noexcept {
    return value >= low && value <= high;
}

// 원색 셋이 만드는 삼각형의 넓이(두 배)다. 유한하지 않은 값이 있으면 NaN이나 무한대다.
double GamutArea(const ColorChromaticities& gamut) noexcept {
    return math::Abs((gamut.green[0] - gamut.red[0]) * (gamut.blue[1] - gamut.red[1]) -
                     (gamut.blue[0] - gamut.red[0]) * (gamut.green[1] - gamut.red[1]));
}

} // namespace

bool IsFloatDisplayOutput(const ViewDisplayOutput& output) noexcept {
    return output.encoding == DisplayEncoding::Hdr ||
           output.encoding == DisplayEncoding::LinearNoToneCurve ||
           output.encoding == DisplayEncoding::LinearWithToneCurve;
}

graphics::PixelFormat DisplayOutputFormat(const ViewDisplayOutput& output) noexcept {
    return IsFloatDisplayOutput(output) ? FloatDisplayFormat : RendererDisplayFormat;
}

graphics::PixelFormat IntermediateOutputFormat(const ViewDisplayOutput& output) noexcept {
    return IsFloatDisplayOutput(output) ? FloatDisplayFormat : PostLdrFormat;
}

const char* ValidateDisplayOutput(const ViewDisplayOutput& output) noexcept {
    // 이보다 좁은 색역은 행렬의 역이 없는 것으로 본다.
    constexpr double MinGamutArea = 1.0e-4;
    if (output.encoding > LastDisplayEncoding || output.gamut > ColorGamut::Rec2020) {
        return "unknown display encoding or display gamut";
    }

    if (!Inside(output.displayGamma, MinDisplayGamma, MaxDisplayGamma) ||
        !Inside(output.encodingGamma, MinDisplayGamma, MaxDisplayGamma)) {
        return "the display gamma is out of range";
    }

    if (!(output.minNits > 0.0f) || !(output.middleNits > output.minNits) ||
        !(output.peakNits > output.middleNits) ||
        !Inside(output.peakNits, MinPeakNits, MaxPeakNits) ||
        !Inside(output.paperWhiteNits, 1.0f, MaxPeakNits)) {
        return "the display luminance range is not valid";
    }

    const double area = GamutArea(output.limiting);
    if (!(area > MinGamutArea) || !math::IsFinite(area) || !(output.limiting.white[1] > 0.0) ||
        !math::IsFinite(output.limiting.white[0]) || !math::IsFinite(output.limiting.white[1])) {
        return "the display primaries are not valid";
    }

    return nullptr;
}

} // namespace rocks::render
