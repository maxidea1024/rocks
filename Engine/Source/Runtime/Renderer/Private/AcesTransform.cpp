#include <Renderer/AcesTransform.h>

#include <Core/Math/MathUtility.h>
#include <Platform/PlatformMath.h>

// ACES 출력 변환의 상수와 표다(Docs/Design/Renderer 51.8.4절 PP5a).
//
// 표 만들기는 OpenColorIO v2.4.1 src/OpenColorIO/ops/fixedfunction/ACES2의 방법이다:
//
// Copyright Contributors to the OpenColorIO Project.
//
// Redistribution and use in source and binary forms, with or without modification, are permitted
// provided that the following conditions are met:
//
// * Redistributions of source code must retain the above copyright notice, this list of conditions
//   and the following disclaimer.
// * Redistributions in binary form must reproduce the above copyright notice, this list of
//   conditions and the following disclaimer in the documentation and/or other materials provided
//   with the distribution.
// * Neither the name of the copyright holder nor the names of its contributors may be used to
//   endorse or promote products derived from this software without specific prior written
//   permission.
//
// THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS "AS IS" AND ANY EXPRESS OR
// IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE IMPLIED WARRANTIES OF MERCHANTABILITY AND
// FITNESS FOR A PARTICULAR PURPOSE ARE DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT HOLDER OR
// CONTRIBUTORS BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR CONSEQUENTIAL
// DAMAGES (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE,
// DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY OF LIABILITY,
// WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY
// WAY OUT OF THE USE OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
namespace rocks::render {

namespace {

using platform::PlatformMath;

// 색 외양 모델의 관찰 조건(어둑한 주변, 순응 휘도 100, 배경 20)이다.
constexpr double AdaptingLuminance = 100.0;
constexpr double BackgroundLuminance = 20.0;
constexpr double SurroundExponent = 0.59;
constexpr double SurroundColorfulness = 0.9;
constexpr double ColorfulnessScale = 43.0 * SurroundColorfulness;
constexpr double ResponseExponent = 0.42;
constexpr double ResponseMaximum = 400.0;
constexpr double ResponseOffset = 27.13;
constexpr double AchromaticRed = 2.0;
constexpr double AchromaticBlue = 0.05;

// CAM16 원색이다(XYZ → 원추 행렬이 이 색역의 XYZ → RGB다).
constexpr ColorChromaticities ConeChromaticities = {
    {0.8336, 0.1735}, {2.3854, -1.4659}, {0.087, -0.125}, {0.333, 0.333}};

// 색역 압축의 값이다.
constexpr double SmoothCusps = 0.12;
constexpr double SmoothM = 0.27;
constexpr double CuspMiddleBlend = 1.3;
constexpr double FocusGainBlend = 0.3;
constexpr double FocusAdjustGain = 0.55;
constexpr double FocusDistance = 1.35;
constexpr double FocusDistanceScaling = 1.75;

// 표를 찾는 이분법의 폭과 정밀도다.
constexpr double ReachStep = 50.0;
constexpr double MaxReach = 1300.0;
constexpr double ReachAccuracy = 1.0e-2;
constexpr double GammaStep = 0.4;
constexpr double MaxGamma = 5.0;
constexpr double GammaAccuracy = 1.0e-5;

double Log10(double value) noexcept {
    return PlatformMath::Log(value) / PlatformMath::Log(10.0);
}

double PowPositive(double base, double exponent) noexcept {
    return base > 0.0 ? PlatformMath::Pow(base, exponent) : 0.0;
}

double WrapHue(double hue) noexcept {
    const double wrapped = PlatformMath::Fmod(hue, 360.0);
    return wrapped < 0.0 ? wrapped + 360.0 : wrapped;
}

// 1 = 100 nit인 원추 응답(F_L을 곱한 값)의 비선형 압축과 그 역이다.
double Compress(double value) noexcept {
    const double powered = PowPositive(math::Abs(value), ResponseExponent);
    return math::CopySign(ResponseMaximum * powered / (ResponseOffset + powered), value);
}

double Expand(double value) noexcept {
    const double magnitude = math::Abs(value);
    return math::CopySign(PowPositive(ResponseOffset * magnitude / (ResponseMaximum - magnitude),
                                      1.0 / ResponseExponent),
                          value);
}

double LuminanceAdaptation() noexcept {
    const double k = 1.0 / (5.0 * AdaptingLuminance + 1.0);
    const double k4 = k * k * k * k;
    const double adapted = 5.0 * AdaptingLuminance;
    return 0.2 * k4 * adapted +
           0.1 * (1.0 - k4) * (1.0 - k4) * PlatformMath::Pow(adapted, 1.0 / 3.0);
}

struct Color3 {
    double v[3];
};

// 색역 하나의 색 외양 변환이다(백색은 그 색역의 백색, Y = 100 nit).
struct AppearanceModel {
    ColorMatrix rgbToCone;
    ColorMatrix coneToRgb;
    double achromatic = 0.0;
    double lightnessAchromatic = 0.0;
    double exponent = 0.0;
    double adaptation = 0.0;
};

AppearanceModel MakeModel(const ColorChromaticities& chromaticities) noexcept {
    AppearanceModel model;
    model.adaptation = LuminanceAdaptation();
    model.exponent =
        SurroundExponent * (1.48 + PlatformMath::Sqrt(BackgroundLuminance / AdaptingLuminance));
    model.rgbToCone =
        MultiplyColor(InverseColor(RgbToXyz(ConeChromaticities)), RgbToXyz(chromaticities));
    // 백색의 응답이 Y(= 1)와 같게 채널마다 순응하고 F_L을 곱한다.
    double response = 0.0;
    for (uint32 row = 0; row < 3; ++row) {
        double (&values)[3] = model.rgbToCone.m[row];
        const double white = values[0] + values[1] + values[2];
        for (double& value : values) {
            value *= model.adaptation / white;
        }

        const double weight = row == 0 ? AchromaticRed : row == 1 ? 1.0 : AchromaticBlue;
        response += weight * Compress(model.adaptation);
    }

    model.coneToRgb = InverseColor(model.rgbToCone);
    model.achromatic = response;
    model.lightnessAchromatic = Compress(model.adaptation);
    return model;
}

double LuminanceToLightness(double luminance, const AppearanceModel& model) noexcept {
    return 100.0 * PowPositive(Compress(model.adaptation * luminance) / model.lightnessAchromatic,
                               model.exponent);
}

Color3 ToRgb(const Color3& jmh, const AppearanceModel& model) noexcept {
    const double radians = math::DegreesToRadians(jmh.v[2]);
    const double scale = jmh.v[1] / ColorfulnessScale;
    const double achromatic =
        model.achromatic * PowPositive(jmh.v[0] / 100.0, 1.0 / model.exponent);
    const double a = scale * PlatformMath::Cos(radians);
    const double b = scale * PlatformMath::Sin(radians);
    const double cone[3] = {Expand((460.0 * achromatic + 451.0 * a + 288.0 * b) / 1403.0),
                            Expand((460.0 * achromatic - 891.0 * a - 261.0 * b) / 1403.0),
                            Expand((460.0 * achromatic - 220.0 * a - 6300.0 * b) / 1403.0)};
    Color3 rgb;
    TransformColor(model.coneToRgb, cone, rgb.v);
    return rgb;
}

Color3 ToJmh(const Color3& rgb, const AppearanceModel& model) noexcept {
    double cone[3];
    TransformColor(model.rgbToCone, rgb.v, cone);
    const double red = Compress(cone[0]);
    const double green = Compress(cone[1]);
    const double blue = Compress(cone[2]);
    const double achromatic = AchromaticRed * red + green + AchromaticBlue * blue;
    const double a = red - 12.0 * green / 11.0 + blue / 11.0;
    const double b = (red + green - 2.0 * blue) / 9.0;
    Color3 jmh;
    jmh.v[0] = 100.0 * PowPositive(achromatic / model.achromatic, model.exponent);
    jmh.v[1] = jmh.v[0] == 0.0 ? 0.0 : ColorfulnessScale * PlatformMath::Sqrt(a * a + b * b);
    jmh.v[2] = WrapHue(math::RadiansToDegrees(PlatformMath::Atan2(b, a)));
    return jmh;
}

bool AnyBelowZero(const Color3& rgb) noexcept {
    return rgb.v[0] < 0.0 || rgb.v[1] < 0.0 || rgb.v[2] < 0.0;
}

// 색상 바퀴(0–1)의 가장 진한 색이다.
Color3 HueColor(double hue) noexcept {
    constexpr double Offsets[3] = {0.0, 4.0, 2.0};
    Color3 rgb;
    for (uint32 channel = 0; channel < 3; ++channel) {
        const double turn = PlatformMath::Fmod(hue * 6.0 + Offsets[channel], 6.0);
        rgb.v[channel] = math::Clamp(math::Abs(turn - 3.0) - 1.0, 0.0, 1.0);
    }

    return rgb;
}

struct HueTable {
    // cusp J·M·h다. 첫·끝 칸은 한 바퀴 돌아간 이웃이다.
    Color3 cusp[AcesTransformTables::Width];
    // h = i도의 값이다.
    double upperGamma[AcesTransformTables::HueCount];
    double reach[AcesTransformTables::HueCount];
};

void MakeReach(double peakNits, HueTable& table) noexcept {
    const AppearanceModel model = MakeModel(GamutChromaticities(ColorGamut::AcesAP1));
    const double limitJ = LuminanceToLightness(peakNits / AcesReferenceNits, model);
    for (uint32 index = 0; index < AcesTransformTables::HueCount; ++index) {
        const auto outside = [&model, limitJ, index](double m) noexcept {
            return AnyBelowZero(ToRgb(Color3{{limitJ, m, static_cast<double>(index)}}, model));
        };
        double low = 0.0;
        double high = ReachStep;
        while (high < MaxReach && !outside(high)) {
            low = high;
            high += ReachStep;
        }

        while (high - low > ReachAccuracy) {
            const double middle = 0.5 * (low + high);
            (outside(middle) ? high : low) = middle;
        }

        table.reach[index] = high;
    }
}

void MakeCusps(double peakNits, const AppearanceModel& model, HueTable& table) noexcept {
    constexpr uint32 Count = AcesTransformTables::HueCount;
    Color3 unsorted[Count];
    uint32 first = 0;
    for (uint32 index = 0; index < Count; ++index) {
        Color3 rgb = HueColor(static_cast<double>(index) / Count);
        for (double& channel : rgb.v) {
            channel *= peakNits / AcesReferenceNits;
        }

        unsorted[index] = ToJmh(rgb, model);
        if (unsorted[index].v[2] < unsorted[first].v[2]) {
            first = index;
        }
    }

    for (uint32 index = 0; index < Count; ++index) {
        table.cusp[index + 1] = unsorted[(first + index) % Count];
    }

    table.cusp[0] = table.cusp[Count];
    table.cusp[0].v[2] -= 360.0;
    table.cusp[Count + 1] = table.cusp[1];
    table.cusp[Count + 1].v[2] += 360.0;
}

// 색상 hue의 cusp (J, M)이다.
void FindCusp(const HueTable& table, double hue, double (&cusp)[2]) noexcept {
    uint32 low = 0;
    uint32 high = AcesTransformTables::Width - 1;
    while (low + 1 < high) {
        const uint32 middle = (low + high) / 2;
        (hue > table.cusp[middle].v[2] ? low : high) = middle;
    }

    const Color3& a = table.cusp[high - 1];
    const Color3& b = table.cusp[high];
    const double t = (hue - a.v[2]) / (b.v[2] - a.v[2]);
    cusp[0] = math::Lerp(a.v[0], b.v[0], t);
    cusp[1] = math::Lerp(a.v[1], b.v[1], t);
}

double FocusGain(double j, double cuspJ, double limitJ) noexcept {
    const double threshold = math::Lerp(cuspJ, limitJ, FocusGainBlend);
    if (j <= threshold) {
        return 1.0;
    }

    const double gain = (limitJ - threshold) / math::Max(1.0e-4, limitJ - math::Min(limitJ, j));
    return PowPositive(Log10(gain), 1.0 / FocusAdjustGain) + 1.0;
}

// (j, m)을 지나 초점으로 가는 줄이 무채색 축과 만나는 J다.
double AxisIntersection(double j, double m, double focusJ, double limitJ, double slope) noexcept {
    const double a = m / (focusJ * slope);
    if (j < focusJ) {
        const double b = 1.0 - m / slope;
        const double root = PlatformMath::Sqrt(b * b + 4.0 * a * j);
        return 2.0 * j / (b + root);
    }

    const double b = 1.0 + m / slope + limitJ * m / (focusJ * slope);
    const double c = limitJ * m / slope + j;
    return 2.0 * c / (b + PlatformMath::Sqrt(b * b - 4.0 * a * c));
}

double SmoothMin(double a, double b, double s) noexcept {
    const double h = math::Max(s - math::Abs(a - b), 0.0) / s;
    return math::Min(a, b) - h * h * h * s * (1.0 / 6.0);
}

struct HullSearch {
    double limitJ;
    double middleJ;
    double focusDistance;
    double lowerGamma;
    double peak;
};

// 색역 경계를 upperGamma로 흉내 낸 곡면이 test 자리마다 색역 밖인가다.
bool GammaOutside(const double (&cusp)[2], double hue, double upperGamma, const HullSearch& search,
                  const AppearanceModel& model) noexcept {
    constexpr double Positions[] = {0.01, 0.5, 0.99};
    const double focusJ = math::Lerp(cusp[0], search.middleJ,
                                     math::Min(1.0, CuspMiddleBlend - cusp[0] / search.limitJ));
    const double cuspM = cusp[1] * (1.0 + SmoothM * SmoothCusps);
    for (const double position : Positions) {
        const double j = math::Lerp(cusp[0], search.limitJ, position);
        const double slopeGain =
            search.limitJ * search.focusDistance * FocusGain(j, cusp[0], search.limitJ);
        const double source = AxisIntersection(j, cusp[1], focusJ, search.limitJ, slopeGain);
        const double corner = AxisIntersection(cusp[0], cuspM, focusJ, search.limitJ, slopeGain);
        const double slope = (source < focusJ ? source : search.limitJ - source) *
                             (source - focusJ) / (focusJ * slopeGain);
        const double lower = corner * PowPositive(source / corner, 1.0 / search.lowerGamma) /
                             (cusp[0] / cuspM - slope);
        const double upper =
            cuspM * (search.limitJ - corner) *
            PowPositive((search.limitJ - source) / (search.limitJ - corner), 1.0 / upperGamma) /
            (slope * cuspM + search.limitJ - cusp[0]);
        const double m = cuspM * SmoothMin(lower / cuspM, upper / cuspM, SmoothCusps);
        const Color3 rgb = ToRgb(Color3{{source + slope * m, m, hue}}, model);
        if (!(math::Max(rgb.v[0], math::Max(rgb.v[1], rgb.v[2])) > search.peak)) {
            return false;
        }
    }

    return true;
}

void MakeUpperGamma(const HullSearch& search, const AppearanceModel& model,
                    HueTable& table) noexcept {
    for (uint32 index = 0; index < AcesTransformTables::HueCount; ++index) {
        const double hue = static_cast<double>(index);
        double cusp[2];
        FindCusp(table, hue, cusp);
        double low = 0.0;
        double high = GammaStep;
        while (high < MaxGamma && !GammaOutside(cusp, hue, high, search, model)) {
            low = high;
            high += GammaStep;
        }

        while (high - low > GammaAccuracy) {
            const double middle = 0.5 * (low + high);
            (GammaOutside(cusp, hue, middle, search, model) ? high : low) = middle;
        }

        table.upperGamma[index] = high;
    }
}

HullSearch MakeHullSearch(double peakNits) noexcept {
    const AppearanceModel input = MakeModel(GamutChromaticities(ColorGamut::AcesAP0));
    const double logPeak = Log10(peakNits / AcesReferenceNits);
    HullSearch search;
    search.limitJ = LuminanceToLightness(peakNits / AcesReferenceNits, input);
    search.middleJ = LuminanceToLightness(MakeAcesToneCurve(peakNits).middle, input);
    search.focusDistance = FocusDistance + FocusDistance * FocusDistanceScaling * logPeak;
    search.lowerGamma = 1.14 + 0.07 * logPeak;
    search.peak = peakNits / AcesReferenceNits;
    return search;
}

// 표 하나를 texel 두 줄로 쓴다.
void WriteTable(double peakNits, const ColorChromaticities& limiting, float* rows) noexcept {
    HueTable table;
    const AppearanceModel model = MakeModel(limiting);
    MakeReach(peakNits, table);
    MakeCusps(peakNits, model, table);
    MakeUpperGamma(MakeHullSearch(peakNits), model, table);
    constexpr uint32 Count = AcesTransformTables::HueCount;
    float* const reachRow = rows + static_cast<usize>(AcesTransformTables::Width) * 4;
    for (uint32 index = 0; index < AcesTransformTables::Width; ++index) {
        float* const texel = rows + static_cast<usize>(index) * 4;
        for (uint32 channel = 0; channel < 3; ++channel) {
            texel[channel] = static_cast<float>(table.cusp[index].v[channel]);
        }

        texel[3] = static_cast<float>(table.upperGamma[(index + Count - 1) % Count]);
        reachRow[static_cast<usize>(index) * 4] = static_cast<float>(table.reach[index % Count]);
    }
}

// ACES 1.3 곡선이 정하는 정지 수와 휘도의 자리다.
constexpr double MinStopSdr = -6.5;
constexpr double MaxStopSdr = 6.5;
constexpr double MinStopRrt = -15.0;
constexpr double MaxStopRrt = 18.0;
constexpr double MinNitsSdr = 0.02;
constexpr double MaxNitsSdr = 48.0;
constexpr double MinNitsRrt = 0.0001;
constexpr double MaxNitsRrt = 10000.0;
constexpr double MiddleGrey = 0.18;
constexpr double Aces1MiddleNits = 4.8;
constexpr double Aces1MiddleSlope = 1.55;
constexpr double MinLuminance = 1.0e-10;

double Ramp(double value, double startX, double startY, double endX, double endY) noexcept {
    return math::Lerp(startY, endY, math::Clamp((value - startX) / (endX - startX), 0.0, 1.0));
}

// 노출을 옮기지 않은 곡선이다.
Aces1ToneCurve MakeUnshiftedCurve(double minNits, double maxNits) noexcept {
    const double minStop =
        Ramp(Log10(minNits), Log10(MinNitsRrt), MinStopRrt, Log10(MinNitsSdr), MinStopSdr);
    const double maxStop =
        Ramp(Log10(maxNits), Log10(MaxNitsSdr), MaxStopSdr, Log10(MaxNitsRrt), MaxStopRrt);
    Aces1ToneCurve curve{};
    curve.minX = MiddleGrey * PlatformMath::Pow(2.0, minStop);
    curve.minY = minNits;
    curve.middleX = MiddleGrey;
    curve.middleY = Aces1MiddleNits;
    curve.middleSlope = Aces1MiddleSlope;
    curve.maxX = MiddleGrey * PlatformMath::Pow(2.0, maxStop);
    curve.maxY = maxNits;
    const double logMiddleY = Log10(curve.middleY);
    const double logMinY = Log10(minNits);
    const double logMaxY = Log10(maxNits);
    const double lowStep = (Log10(curve.middleX) - Log10(curve.minX)) / 3.0;
    const double highStep = (Log10(curve.maxX) - Log10(curve.middleX)) / 3.0;
    curve.low[0] = logMinY;
    curve.low[1] = logMinY;
    curve.low[2] =
        math::Lerp(logMinY, logMiddleY, Ramp(minStop, MinStopRrt, 0.18, MinStopSdr, 0.35));
    curve.low[3] = logMiddleY - 0.5 * Aces1MiddleSlope * lowStep;
    curve.low[4] = logMiddleY + 0.5 * Aces1MiddleSlope * lowStep;
    curve.high[0] = logMiddleY - 0.5 * Aces1MiddleSlope * highStep;
    curve.high[1] = logMiddleY + 0.5 * Aces1MiddleSlope * highStep;
    curve.high[2] =
        math::Lerp(logMiddleY, logMaxY, Ramp(maxStop, MaxStopSdr, 0.89, MaxStopRrt, 0.90));
    curve.high[3] = logMaxY;
    curve.high[4] = logMaxY;
    return curve;
}

// 휘도 nits를 내는 장면 값이다.
double InvertAces1Curve(const Aces1ToneCurve& curve, double nits) noexcept {
    const double logY = Log10(math::Max(nits, MinLuminance));
    if (logY <= Log10(curve.minY)) {
        return curve.minX;
    }

    if (logY >= Log10(curve.maxY)) {
        return curve.maxX;
    }

    const bool low = logY <= Log10(curve.middleY);
    const double (&coefficients)[5] = low ? curve.low : curve.high;
    const double start = Log10(low ? curve.minX : curve.middleX);
    const double step = (Log10(low ? curve.middleX : curve.maxX) - start) / 3.0;
    uint32 knot = 0;
    while (knot < 2 && logY > 0.5 * (coefficients[knot + 1] + coefficients[knot + 2])) {
        ++knot;
    }

    const double c0 = coefficients[knot];
    const double c1 = coefficients[knot + 1];
    const double c2 = coefficients[knot + 2];
    const double a = 0.5 * c0 - c1 + 0.5 * c2;
    const double b = c1 - c0;
    const double c = 0.5 * (c0 + c1) - logY;
    const double root = PlatformMath::Sqrt(math::Max(b * b - 4.0 * a * c, 0.0));
    const double t = 2.0 * c / (-root - b);
    return PlatformMath::Pow(10.0, start + (t + static_cast<double>(knot)) * step);
}

} // namespace

AcesToneCurve MakeAcesToneCurve(double peakNits) noexcept {
    constexpr double Contrast = 1.15;
    constexpr double MiddleOutputNits = 10.013;
    constexpr double MiddleGain = 0.14;
    constexpr double Toe = 0.04;
    constexpr double MinRoof = 128.0;
    constexpr double MaxRoof = 896.0;
    const double peak = peakNits / AcesReferenceNits;
    const double roof = MinRoof + (MaxRoof - MinRoof) * Log10(peak) / 2.0;
    const double m1 = 0.5 * (peak + PlatformMath::Sqrt(peak * (peak + 4.0 * Toe)));
    const double roofRatio = roof / m1;
    const double m = m1 / PowPositive(roofRatio / (roofRatio + 1.0), Contrast);
    const double middle =
        MiddleOutputNits / AcesReferenceNits * (1.0 + PlatformMath::Log2(peak) * MiddleGain);
    const double flareless = 0.5 * (middle + PlatformMath::Sqrt(middle * (middle + 4.0 * Toe)));
    const double ratio = PowPositive(flareless / m, 1.0 / Contrast);
    const double w = MiddleGrey * (1.0 - ratio) / (m1 * ratio);
    AcesToneCurve curve;
    curve.contrast = Contrast;
    curve.toe = Toe;
    curve.middle = middle;
    curve.offset = w * m1;
    curve.scale = m1 / PowPositive(roofRatio / (roofRatio + w), Contrast);
    return curve;
}

double EvaluateAcesToneCurve(const AcesToneCurve& curve, double luminance) noexcept {
    const double positive = math::Max(luminance, 0.0);
    const double f =
        curve.scale * PowPositive(positive / (positive + curve.offset), curve.contrast);
    return f * f / (f + curve.toe);
}

double AcesToneCurveLimit(const AcesToneCurve& curve) noexcept {
    // 장면 값이 끝없이 커질 때의 출력이다. 그 값 자체는 되돌릴 수 없어 조금 줄인다.
    constexpr double Inside = 0.9999;
    return Inside * curve.scale * curve.scale / (curve.scale + curve.toe);
}

Aces2Constants MakeAces2Constants(const AcesDisplay& display) noexcept {
    constexpr double ChromaCompress = 2.4;
    constexpr double ChromaCompressFactor = 3.3;
    constexpr double ChromaExpand = 1.3;
    constexpr double ChromaExpandFactor = 0.69;
    constexpr double ChromaExpandThreshold = 0.5;
    const AppearanceModel input = MakeModel(GamutChromaticities(ColorGamut::AcesAP0));
    const AppearanceModel limit = MakeModel(display.limiting);
    const HullSearch search = MakeHullSearch(display.peakNits);
    const double logPeak = Log10(display.peakNits / AcesReferenceNits);
    Aces2Constants constants;
    // AP0의 백색에 순응하지만 색은 AP1로 받는다.
    constants.ap1ToCone = MultiplyColor(
        input.rgbToCone, ColorSpaceConversion(ColorGamut::AcesAP1, ColorGamut::AcesAP0));
    constants.coneToLimit = limit.coneToRgb;
    // 화면 색을 그대로 옮긴다: 백색이 다르면 맞추지 않고, 넘치는 채널이 1이 되게 줄인다.
    constants.limitToOutput = MultiplyColor(
        InverseColor(RgbToXyz(GamutChromaticities(display.output))), RgbToXyz(display.limiting));
    // 값이 (화소 ÷ 1024)인 화면 정보의 백색은 같은 백색으로 본다(UE DoesGamutWhitePointMatch).
    constexpr double WhiteTolerance = 3.0 / 2048.0;
    const ColorChromaticities& output = GamutChromaticities(display.output);
    double scale = 1.0;
    if (math::Abs(output.white[0] - display.limiting.white[0]) > WhiteTolerance ||
        math::Abs(output.white[1] - display.limiting.white[1]) > WhiteTolerance) {
        double largest = 0.0;
        for (const auto& row : constants.limitToOutput.m) {
            largest = math::Max(largest, row[0] + row[1] + row[2]);
        }

        scale = 1.0 / largest;
    }

    for (auto& row : constants.limitToOutput.m) {
        for (double& value : row) {
            value *= scale * AcesReferenceNits;
        }
    }

    constants.inputAchromatic = input.achromatic;
    constants.limitAchromatic = limit.achromatic;
    constants.lightnessAchromatic = input.lightnessAchromatic;
    constants.lightnessExponent = input.exponent;
    constants.luminanceAdaptation = input.adaptation;
    constants.ap1Limit = 8.0 * (128.0 + 768.0 * logPeak / 2.0);
    constants.tone = MakeAcesToneCurve(display.peakNits);
    constants.limitJ = search.limitJ;
    constants.middleJ = search.middleJ;
    constants.saturation =
        math::Max(0.2, ChromaExpand - ChromaExpand * ChromaExpandFactor * logPeak);
    constants.saturationThreshold = ChromaExpandThreshold / display.peakNits;
    constants.compression = ChromaCompress + ChromaCompress * ChromaCompressFactor * logPeak;
    constants.chromaScale = PlatformMath::Pow(0.03379 * display.peakNits, 0.30596) - 0.45135;
    constants.focusDistance = search.focusDistance;
    constants.lowerHullGamma = search.lowerGamma;
    constants.peak = search.peak;
    return constants;
}

Aces1ToneCurve MakeAces1ToneCurve(double minNits, double middleNits, double maxNits) noexcept {
    Aces1ToneCurve curve = MakeUnshiftedCurve(minNits, maxNits);
    const double shift = MiddleGrey / InvertAces1Curve(curve, middleNits);
    curve.minX *= shift;
    curve.middleX *= shift;
    curve.maxX *= shift;
    return curve;
}

bool AcesTransformTables::Update(const AcesDisplay& display) noexcept {
    if (built_ && peakNits_ == display.peakNits && limiting_ == display.limiting) {
        return false;
    }

    const ColorChromaticities& srgb = GamutChromaticities(ColorGamut::Srgb);
    float* const reference = texels_ + RowFloats * 2;
    if (!built_) {
        WriteTable(AcesReferenceNits, srgb, reference);
        built_ = true;
    }

    if (display.peakNits == AcesReferenceNits && display.limiting == srgb) {
        for (usize index = 0; index < RowFloats * 2; ++index) {
            texels_[index] = reference[index];
        }
    } else {
        WriteTable(display.peakNits, display.limiting, texels_);
    }

    peakNits_ = display.peakNits;
    limiting_ = display.limiting;
    return true;
}

} // namespace rocks::render
