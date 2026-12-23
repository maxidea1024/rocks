#include "PostColorValues.h"

#include <Core/Assert.h>
#include <Core/Math/MathUtility.h>
#include <Platform/PlatformMath.h>
#include <RenderData/PostSettings.h>
#include <Renderer/PostColor.h>

// LUT 셰이더 상수를 채운다(Docs/Design/Renderer 51.8.3절 PP5a).
namespace rocks::render::color_lut {

namespace {

// 이보다 좁은 구간은 이 폭으로 본다.
constexpr float MinRangeWidth = 1.0e-6f;

float InverseWidth(float width) noexcept {
    return 1.0f / (math::Abs(width) < MinRangeWidth ? MinRangeWidth : width);
}

Value FromDoubles(double x, double y, double z, double w = 0.0) noexcept {
    return Value{static_cast<float>(x), static_cast<float>(y), static_cast<float>(z),
                 static_cast<float>(w)};
}

Value FromChannels(const float (&rgb)[3]) noexcept {
    return Value{rgb[0], rgb[1], rgb[2], 0.0f};
}

void FillMatrix(const ColorMatrix& matrix, Span<Value> values, uint32 first) noexcept {
    for (uint32 row = 0; row < 3; ++row) {
        values[first + row] = FromDoubles(matrix.m[row][0], matrix.m[row][1], matrix.m[row][2]);
    }
}

// 화면 하나의 다섯 칸이다.
void FillAces2Display(const Aces2Constants& constants, Span<Value> values, uint32 first) noexcept {
    values[first] = FromDoubles(constants.lightnessAchromatic, constants.lightnessExponent,
                                constants.luminanceAdaptation, 1.0 / constants.lightnessExponent);
    values[first + 1] = FromDoubles(constants.tone.contrast, constants.tone.toe,
                                    constants.tone.scale, constants.tone.offset);
    values[first + 2] = FromDoubles(constants.limitJ, constants.middleJ, constants.focusDistance,
                                    constants.lowerHullGamma);
    values[first + 3] = FromDoubles(constants.saturation, constants.saturationThreshold,
                                    constants.compression, constants.chromaScale);
    values[first + 4] = FromDoubles(constants.inputAchromatic, constants.limitAchromatic,
                                    constants.peak, AcesToneCurveLimit(constants.tone));
}

float OutputKind(DisplayEncoding encoding) noexcept {
    switch (encoding) {
    case DisplayEncoding::Hdr:
        return 1.0f;
    case DisplayEncoding::LinearWithToneCurve:
        return 2.0f;
    case DisplayEncoding::LinearNoToneCurve:
        return 3.0f;
    case DisplayEncoding::Srgb:
    case DisplayEncoding::Rec709:
    case DisplayEncoding::Gamma:
        break;
    }

    return 0.0f;
}

// SDR 화면이 신호를 되돌리는 곡선의 번호다(ColorLutValues.rsh ColorLutOptions).
float SignalCurve(const PostColorSettings& color, const PostColorInputs& inputs) noexcept {
    if (inputs.output.encoding == DisplayEncoding::Rec709) {
        return 2.0f;
    }

    if (inputs.output.encoding == DisplayEncoding::Gamma) {
        return 3.0f;
    }

    return UsesRec1886Display(color, inputs.settings) ? 1.0f : 0.0f;
}

double Log10(double value) noexcept {
    return platform::PlatformMath::Log(value) / platform::PlatformMath::Log(10.0);
}

} // namespace

void FillCombineValues(const PostSettings& settings, const PostColorInputs& inputs,
                       Span<Value> values) noexcept {
    ROCKS_ASSERT(values.Size() == ValueCount);
    const PostColorSettings& color = settings.color;
    values[Film] =
        Value{settings.filmSlope, settings.filmToe, settings.filmShoulder, settings.filmBlackClip};
    values[FilmMore] = Value{settings.filmWhiteClip, settings.blueCorrection, settings.expandGamut,
                             settings.toneCurveAmount};
    FillMatrix(WhiteBalanceMatrix(color), values, WhiteBalance);
    values[WhiteBalance + 2].w = HasWhiteBalance(color) ? 1.0f : 0.0f;

    const ColorGradeRange* const ranges[] = {&color.shadows, &color.midtones, &color.highlights};
    uint32 cursor = Grades;
    for (uint32 range = 0; range < 3; ++range) {
        const ColorGradeFactors factors = CombineColorGrades(*ranges[range], color.global);
        values[cursor] = FromChannels(factors.saturation);
        values[cursor + 1] = FromChannels(factors.contrast);
        values[cursor + 2] = FromChannels(factors.inverseGamma);
        values[cursor + 3] = FromChannels(factors.gain);
        values[cursor + 4] = FromChannels(factors.offset);
        cursor += GradeStride;
    }

    values[GradeRange] = Value{InverseWidth(color.shadowsMax), color.highlightsMin,
                               InverseWidth(color.highlightsMax - color.highlightsMin),
                               HasColorGrades(color) ? 1.0f : 0.0f};
    const ColorPolynomial polynomial = MappingPolynomial(inputs.settings);
    values[Polynomial] = Value{polynomial.a, polynomial.b, polynomial.c, 0.0f};
    values[FadeScale] = FromChannels(inputs.fade.colorScale);
    values[FadeOverlay] = Value{inputs.fade.overlayColor[0], inputs.fade.overlayColor[1],
                                inputs.fade.overlayColor[2], inputs.fade.overlayColor[3]};
    float weights[GradingLutSelection::MaxLuts] = {};
    float heights[GradingLutSelection::MaxLuts] = {};
    for (uint32 index = 0; index < inputs.lutCount; ++index) {
        weights[index] = inputs.luts[index].weight;
        heights[index] = static_cast<float>(inputs.luts[index].height);
    }

    values[Weights] = Value{weights[0], weights[1], weights[2], weights[3]};
    values[Options] = Value{inputs.neutralWeight, SignalCurve(color, inputs),
                            static_cast<float>(inputs.settings.innerLutSize), 0.0f};
    values[Heights] = Value{heights[0], heights[1], heights[2], heights[3]};
    values[Output] = Value{OutputKind(inputs.output.encoding),
                           ReferenceDisplayGamma / inputs.output.displayGamma,
                           1.0f / inputs.output.encodingGamma, 0.0f};
    FillMatrix(ColorSpaceConversion(ColorGamut::Srgb, inputs.output.gamut), values, OutputMatrix);
}

void FillAces2Values(const Aces2Constants& constants, float sceneColorMultiplier,
                     Span<Value> values) noexcept {
    ROCKS_ASSERT(values.Size() == Aces2ValueCount);
    FillMatrix(constants.ap1ToCone, values, Aces2ApToCone);
    values[Aces2ApToCone].w = static_cast<float>(constants.ap1Limit);
    values[Aces2ApToCone + 1].w = sceneColorMultiplier;
    FillMatrix(constants.coneToLimit, values, Aces2ConeToLimit);
    FillMatrix(constants.limitToOutput, values, Aces2LimitToOutput);
    FillAces2Display(constants, values, Aces2MainDisplay);
    // SDR로 톤 매핑한 색은 100 nit sRGB 화면의 값이다.
    const Aces2Constants sdr = MakeAces2Constants(AcesDisplay{});
    FillMatrix(InverseColor(sdr.coneToLimit), values, Aces2SdrLimitToCone);
    FillMatrix(InverseColor(sdr.ap1ToCone), values, Aces2SdrConeToAP1);
    FillAces2Display(sdr, values, Aces2SdrDisplay);
}

void FillAces1Values(const Aces1ToneCurve& curve, ColorGamut output, float sceneColorMultiplier,
                     float gamutCompression, Span<Value> values) noexcept {
    ROCKS_ASSERT(values.Size() == Aces1ValueCount);
    values[Aces1Ends] =
        FromDoubles(Log10(curve.minX), Log10(curve.minY), Log10(curve.maxX), Log10(curve.maxY));
    values[Aces1Middle] =
        FromDoubles(Log10(curve.middleX), gamutCompression, curve.minY, curve.maxY);
    values[Aces1Low] = FromDoubles(curve.low[0], curve.low[1], curve.low[2], curve.low[3]);
    values[Aces1High] = FromDoubles(curve.high[0], curve.high[1], curve.high[2], curve.high[3]);
    values[Aces1Last] = FromDoubles(curve.low[4], curve.high[4], sceneColorMultiplier);
    FillMatrix(ColorSpaceConversion(ColorGamut::AcesAP1, output), values, Aces1ToOutput);
}

} // namespace rocks::render::color_lut
