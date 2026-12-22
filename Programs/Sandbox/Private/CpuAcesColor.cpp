#include "CpuAcesColor.h"

#include <Core/Math/MathUtility.h>
#include <Renderer/AcesTransform.h>
#include <Renderer/ColorSpaceMath.h>
#include <math.h>

namespace sandbox {

namespace {

using namespace rocks;
using render::ColorGamut;
using render::ColorMatrix;

constexpr double Degrees = 57.29577951308232;
constexpr double ReferenceNits = 100.0;
constexpr double AdaptingLuminance = 100.0;
constexpr double BackgroundLuminance = 20.0;
constexpr double SurroundC = 0.59;
constexpr double SurroundN = 0.9;
// SDR 화면의 최대 휘도다.
constexpr double PeakNits = 100.0;

const ColorMatrix XyzToCone = {{{0.3640744835, 0.5947008156, 0.04110127349},
                                {-0.2222450987, 1.0738554823, 0.14794533610},
                                {-0.0020676190, 0.0488260453, 0.95038755696}}};

AcesColor Apply(const ColorMatrix& matrix, const AcesColor& color) noexcept {
    AcesColor out{};
    render::TransformColor(matrix, color.c, out.c);
    return out;
}

ColorMatrix ToXyz(ColorGamut gamut) noexcept {
    return render::RgbToXyz(render::GamutChromaticities(gamut));
}

double Positive(double value, double exponent) noexcept {
    return value > 0.0 ? pow(value, exponent) : 0.0;
}

double Mix(double a, double b, double t) noexcept {
    return a + (b - a) * t;
}

// --- ACES 2.0: Hellwig 2022 색 외양 모델 ---

double LuminanceFactor() noexcept {
    const double k = 1.0 / (5.0 * AdaptingLuminance + 1.0);
    const double k4 = k * k * k * k;
    return 0.2 * k4 * (5.0 * AdaptingLuminance) +
           0.1 * (1.0 - k4) * (1.0 - k4) * cbrt(5.0 * AdaptingLuminance);
}

double Compress(double value) noexcept {
    const double power = Positive(LuminanceFactor() * fabs(value) / 100.0, 0.42);
    return copysign(400.0 * power / (27.13 + power), value);
}

double Expand(double value) noexcept {
    const double magnitude = fabs(value);
    return copysign(100.0 / LuminanceFactor() *
                        Positive(27.13 * magnitude / fmax(400.0 - magnitude, 1.0e-4), 1.0 / 0.42),
                    value);
}

double LightnessPower() noexcept {
    return SurroundC * (1.48 + sqrt(BackgroundLuminance / ReferenceNits));
}

// 백색 하나의 값이다: 원추 응답 배율과 무채색 응답이다.
struct White {
    AcesColor gain;
    double achromatic;
};

double Achromatic(const AcesColor& response) noexcept {
    return 2.0 * response.c[0] + response.c[1] + 0.05 * response.c[2];
}

White MakeWhite(ColorGamut gamut) noexcept {
    const AcesColor xyz =
        Apply(ToXyz(gamut), AcesColor{{ReferenceNits, ReferenceNits, ReferenceNits}});
    const AcesColor cone = Apply(XyzToCone, xyz);
    White white{};
    AcesColor response{};
    for (int index = 0; index < 3; ++index) {
        white.gain.c[index] = xyz.c[1] / cone.c[index];
        response.c[index] = Compress(white.gain.c[index] * cone.c[index]);
    }

    white.achromatic = Achromatic(response);
    return white;
}

// 색은 XYZ(nit)이고 결과는 (J, M, h)다.
AcesColor XyzToJmh(const AcesColor& xyz, const White& white) noexcept {
    const AcesColor cone = Apply(XyzToCone, xyz);
    AcesColor response{};
    for (int index = 0; index < 3; ++index) {
        response.c[index] = Compress(white.gain.c[index] * cone.c[index]);
    }

    const double a = response.c[0] - 12.0 * response.c[1] / 11.0 + response.c[2] / 11.0;
    const double b = (response.c[0] + response.c[1] - 2.0 * response.c[2]) / 9.0;
    double hue = a == 0.0 && b == 0.0 ? 0.0 : atan2(b, a) * Degrees;
    hue = hue < 0.0 ? hue + 360.0 : hue;
    const double j = 100.0 * Positive(Achromatic(response) / white.achromatic, LightnessPower());
    return AcesColor{{j, j == 0.0 ? 0.0 : 43.0 * SurroundN * sqrt(a * a + b * b), hue}};
}

AcesColor JmhToXyz(const AcesColor& jmh, const White& white) noexcept {
    const double response = white.achromatic * Positive(jmh.c[0] / 100.0, 1.0 / LightnessPower());
    const double gamma = jmh.c[1] / (43.0 * SurroundN);
    const double a = gamma * cos(jmh.c[2] / Degrees);
    const double b = gamma * sin(jmh.c[2] / Degrees);
    const double mixed[3] = {(460.0 * response + 451.0 * a + 288.0 * b) / 1403.0,
                             (460.0 * response - 891.0 * a - 261.0 * b) / 1403.0,
                             (460.0 * response - 220.0 * a - 6300.0 * b) / 1403.0};
    AcesColor cone{};
    for (int index = 0; index < 3; ++index) {
        cone.c[index] = Expand(mixed[index]) / white.gain.c[index];
    }

    return Apply(render::InverseColor(XyzToCone), cone);
}

double WhiteResponse() noexcept {
    return Compress(ReferenceNits);
}

double LightnessToNits(double j) noexcept {
    return Expand(WhiteResponse() * Positive(j / 100.0, 1.0 / LightnessPower()));
}

double NitsToLightness(double nits) noexcept {
    return 100.0 * Positive(Compress(nits) / WhiteResponse(), LightnessPower());
}

// --- ACES 2.0: 톤 곡선 ---

struct ToneScale {
    double middle;
    double s2;
    double m2;
};

ToneScale MakeToneScale() noexcept {
    const double roof = 128.0 + (896.0 - 128.0) * log(PeakNits / 100.0) / log(100.0);
    const double m0 = PeakNits / 100.0;
    const double m1 = 0.5 * (m0 + sqrt(m0 * (m0 + 4.0 * 0.04)));
    const double u = pow(roof / m1 / (roof / m1 + 1.0), 1.15);
    const double m = m1 / u;
    ToneScale scale{};
    scale.middle = 10.013 / 100.0 * (1.0 + log2(PeakNits / 100.0) * 0.14);
    const double g = 0.5 * (scale.middle + sqrt(scale.middle * (scale.middle + 4.0 * 0.04)));
    const double root = pow(g / m, 1.0 / 1.15);
    const double w2 = 0.18 / (-(m1 * root) / (root - 1.0));
    scale.s2 = w2 * m1;
    scale.m2 = m1 / pow(roof / m1 / (roof / m1 + w2), 1.15);
    return scale;
}

double EvaluateToneScale(const ToneScale& scale, double value) noexcept {
    const double x = fmax(value, 0.0);
    const double f = scale.m2 * Positive(x / (x + scale.s2), 1.15);
    return fmax(f * f / (f + 0.04), 0.0) * 100.0;
}

// --- ACES 2.0: 표 읽기 ---

const float* TableTexel(Span<const float> tables, uint32 x, uint32 row) noexcept {
    return tables.Data() + (static_cast<usize>(row) * render::AcesTransformTables::Width + x) * 4;
}

double ReachM(Span<const float> tables, double hue) noexcept {
    const uint32 index = static_cast<uint32>(hue);
    return Mix(TableTexel(tables, index, 1)[0], TableTexel(tables, (index + 1) % 360, 1)[0],
               hue - index);
}

double UpperGamma(Span<const float> tables, double hue) noexcept {
    const uint32 index = static_cast<uint32>(hue) + 1;
    return Mix(TableTexel(tables, index, 0)[3], TableTexel(tables, index + 1, 0)[3],
               hue - (index - 1));
}

void Cusp(Span<const float> tables, double hue, double (&jm)[2]) noexcept {
    uint32 high = 1;
    while (high < render::AcesTransformTables::Width - 1 && hue > TableTexel(tables, high, 0)[2]) {
        ++high;
    }

    const float* const before = TableTexel(tables, high - 1, 0);
    const float* const after = TableTexel(tables, high, 0);
    const double t = (hue - before[2]) / (static_cast<double>(after[2]) - before[2]);
    jm[0] = Mix(before[0], after[0], t);
    jm[1] = Mix(before[1], after[1], t);
}

// --- ACES 2.0: 채도·색역 압축 ---

double ChromaNorm(double hue) noexcept {
    const double h = hue / Degrees;
    const double value = 11.34072 * cos(h) + 16.46899 * cos(2.0 * h) + 7.88380 * cos(3.0 * h) +
                         14.66441 * sin(h) - 6.37224 * sin(2.0 * h) + 9.19364 * sin(3.0 * h) +
                         77.12896;
    return value * (pow(0.03379 * PeakNits, 0.30596) - 0.45135);
}

double Toe(double x, double limit, double k1Input, double k2Input) noexcept {
    if (x > limit) {
        return x;
    }

    const double k2 = fmax(k2Input, 0.001);
    const double k1 = sqrt(k1Input * k1Input + k2 * k2);
    const double k3 = (limit + k1) / (limit + k2);
    const double b = k3 * x - k1;
    return 0.5 * (b + sqrt(b * b + 4.0 * k2 * k3 * x));
}

double CompressChroma(const AcesColor& jmh, double sourceJ, double limitJ,
                      Span<const float> tables) noexcept {
    if (jmh.c[1] == 0.0) {
        return 0.0;
    }

    const double logPeak = log10(PeakNits / 100.0);
    const double normalized = jmh.c[0] / limitJ;
    const double darkness = fmax(1.0 - normalized, 0.0);
    const double norm = ChromaNorm(jmh.c[2]);
    const double gamma = 1.0 / LightnessPower();
    const double limit = pow(normalized, gamma) * ReachM(tables, jmh.c[2]) / norm;
    double m = jmh.c[1] * pow(jmh.c[0] / sourceJ, gamma) / norm;
    m = limit - Toe(limit - m, limit - 0.001, darkness * fmax(0.2, 1.3 - 1.3 * 0.69 * logPeak),
                    sqrt(normalized * normalized + 0.5 / PeakNits));
    m = Toe(m, limit, normalized * (2.4 + 2.4 * 3.3 * logPeak), darkness);
    return m * norm;
}

double FocusGain(double j, double cuspJ, double limitJ) noexcept {
    const double threshold = Mix(cuspJ, limitJ, 0.3);
    if (j <= threshold) {
        return 1.0;
    }

    return Positive(log10((limitJ - threshold) / fmax(1.0e-4, limitJ - j)), 1.0 / 0.55) + 1.0;
}

double IntersectJ(double j, double m, double focusJ, double limitJ, double gain) noexcept {
    const double a = m / (focusJ * gain);
    if (j < focusJ) {
        const double b = 1.0 - m / gain;
        const double root = sqrt(b * b + 4.0 * a * j);
        return -2.0 * j / (-b - root);
    }

    const double b = -(1.0 + m / gain + limitJ * m / (focusJ * gain));
    const double c = limitJ * m / gain + j;
    return 2.0 * c / (-b + sqrt(b * b - 4.0 * a * c));
}

double Slope(double axisJ, double focusJ, double limitJ, double gain) noexcept {
    const double side = axisJ < focusJ ? axisJ : limitJ - axisJ;
    return side * (axisJ - focusJ) / (focusJ * gain);
}

double SmoothMin(double a, double b, double s) noexcept {
    const double h = fmax(s - fabs(a - b), 0.0) / s;
    return fmin(a, b) - h * h * h * s / 6.0;
}

AcesColor CompressGamut(const AcesColor& jmh, double limitJ, double middleJ,
                        Span<const float> tables) noexcept {
    const double j = jmh.c[0];
    const double m = jmh.c[1];
    const double hue = jmh.c[2];
    if (m < 1.0e-4 || j > limitJ) {
        return AcesColor{{j, 0.0, hue}};
    }

    const double logPeak = log10(PeakNits / 100.0);
    const double focusDistance = 1.35 + 1.35 * 1.75 * logPeak;
    const double lowerGamma = 1.14 + 0.07 * logPeak;
    double cusp[2];
    Cusp(tables, hue, cusp);
    const double focusJ = Mix(cusp[0], middleJ, fmin(1.0, 1.3 - cusp[0] / limitJ));
    const double gain = limitJ * focusDistance * FocusGain(j, cusp[0], limitJ);
    const double cuspM = cusp[1] * (1.0 + 0.27 * 0.12);
    const double sourceAxis = IntersectJ(j, m, focusJ, limitJ, gain);
    const double cuspAxis = IntersectJ(cusp[0], cuspM, focusJ, limitJ, gain);
    const double slope = Slope(sourceAxis, focusJ, limitJ, gain);
    const double lower =
        cuspAxis * pow(sourceAxis / cuspAxis, 1.0 / lowerGamma) / (cusp[0] / cuspM - slope);
    const double upper =
        cuspM * (limitJ - cuspAxis) *
        Positive((limitJ - sourceAxis) / (limitJ - cuspAxis), 1.0 / UpperGamma(tables, hue)) /
        (slope * cuspM + limitJ - cusp[0]);
    const double boundaryM = cuspM * SmoothMin(lower / cuspM, upper / cuspM, 0.12);
    const double boundaryJ = sourceAxis + slope * boundaryM;

    const double reach = ReachM(tables, hue);
    const double reachGain = limitJ * focusDistance * FocusGain(boundaryJ, cusp[0], limitJ);
    const double reachAxis = IntersectJ(boundaryJ, boundaryM, focusJ, limitJ, reachGain);
    const double reachSlope = Slope(reachAxis, focusJ, limitJ, reachGain);
    const double reachM = limitJ * pow(reachAxis / limitJ, 1.0 / LightnessPower()) * reach /
                          (limitJ - reachSlope * reach);
    const double limit = fmax(1.0001, reachM / boundaryM);
    const double threshold = fmax(0.75, 1.0 / limit);
    double v = m / boundaryM;
    if (v >= threshold && limit > 1.0001) {
        const double scale = (limit - threshold) * (1.0 - threshold) / (limit - 1.0);
        const double excess = (v - threshold) / scale;
        v = threshold + scale * excess / (1.0 + excess);
    }

    return AcesColor{{sourceAxis + v * (boundaryJ - sourceAxis), v * boundaryM, hue}};
}

// --- ACES 1.3 ---

double GamutDistance(double value, double limit, double threshold) noexcept {
    constexpr double Power = 1.2;
    if (value < threshold) {
        return value;
    }

    const double scale =
        (limit - threshold) /
        pow(pow((1.0 - threshold) / (limit - threshold), -Power) - 1.0, 1.0 / Power);
    const double excess = (value - threshold) / scale;
    return threshold + scale * excess / pow(1.0 + pow(excess, Power), 1.0 / Power);
}

AcesColor CompressReferenceGamut(const AcesColor& ap0) noexcept {
    constexpr double Limits[3] = {1.147, 1.264, 1.312};
    constexpr double Thresholds[3] = {0.815, 0.803, 0.880};
    const ColorMatrix toAP1 =
        render::ColorSpaceConversion(ColorGamut::AcesAP0, ColorGamut::AcesAP1);
    AcesColor ap1 = Apply(toAP1, ap0);
    const double achromatic = fmax(fmax(ap1.c[0], ap1.c[1]), ap1.c[2]);
    if (achromatic < 1.0e-10 || ap0.c[0] < 0.0 || ap0.c[1] < 0.0 || ap0.c[2] < 0.0) {
        return ap0;
    }

    for (int index = 0; index < 3; ++index) {
        const double distance = (achromatic - ap1.c[index]) / achromatic;
        ap1.c[index] =
            achromatic - GamutDistance(distance, Limits[index], Thresholds[index]) * achromatic;
    }

    return Apply(render::InverseColor(toAP1), ap1);
}

double Sigmoid(double x) noexcept {
    const double t = fmax(1.0 - fabs(x / 2.0), 0.0);
    return (1.0 + (x > 0.0 ? 1.0 : (x < 0.0 ? -1.0 : 0.0)) * (1.0 - t * t)) / 2.0;
}

double Saturation(const AcesColor& color) noexcept {
    const double largest = fmax(fmax(color.c[0], color.c[1]), color.c[2]);
    const double smallest = fmin(fmin(color.c[0], color.c[1]), color.c[2]);
    return (fmax(largest, 1.0e-10) - fmax(smallest, 1.0e-10)) / fmax(largest, 1.0e-2);
}

// 폭 135도의 cubic B-spline을 1.5배 한 것이다(UE cubic_basis_shaper).
double RedShaper(double hue) noexcept {
    constexpr double Width = 135.0;
    constexpr double Basis[4][4] = {{-1.0 / 6.0, 3.0 / 6.0, -3.0 / 6.0, 1.0 / 6.0},
                                    {3.0 / 6.0, -6.0 / 6.0, 3.0 / 6.0, 0.0},
                                    {-3.0 / 6.0, 0.0, 3.0 / 6.0, 0.0},
                                    {1.0 / 6.0, 4.0 / 6.0, 1.0 / 6.0, 0.0}};
    if (hue <= -Width / 2.0 || hue >= Width / 2.0) {
        return 0.0;
    }

    const double coordinate = (hue + Width / 2.0) * 4.0 / Width;
    const int knot = static_cast<int>(coordinate);
    const double t = coordinate - knot;
    const double monomials[4] = {t * t * t, t * t, t, 1.0};
    double sum = 0.0;
    for (int index = 0; index < 4; ++index) {
        sum += monomials[index] * Basis[index][3 - knot];
    }

    return sum * 1.5;
}

AcesColor ReferenceRendering(const AcesColor& ap0) noexcept {
    AcesColor color = ap0;
    const double saturation = Saturation(color);
    const double r = color.c[0];
    const double g = color.c[1];
    const double b = color.c[2];
    const double yc =
        (b + g + r + 1.75 * sqrt(fmax(b * (b - g) + g * (g - r) + r * (r - b), 0.0))) / 3.0;
    const double glowGain = 0.05 * Sigmoid((saturation - 0.4) / 0.2);
    double glow = 0.0;
    if (yc <= 2.0 / 3.0 * 0.08) {
        glow = glowGain;
    } else if (yc < 2.0 * 0.08) {
        glow = glowGain * (0.08 / yc - 0.5);
    }

    for (double& channel : color.c) {
        channel *= 1.0 + glow;
    }

    double hue = 0.0;
    if (color.c[0] != color.c[1] || color.c[1] != color.c[2]) {
        hue = Degrees * atan2(sqrt(3.0) * (color.c[1] - color.c[2]),
                              2.0 * color.c[0] - color.c[1] - color.c[2]);
    }

    color.c[0] += RedShaper(hue) * saturation * (0.03 - color.c[0]) * (1.0 - 0.82);
    for (double& channel : color.c) {
        channel = fmax(channel, 0.0);
    }

    AcesColor ap1 =
        Apply(render::ColorSpaceConversion(ColorGamut::AcesAP0, ColorGamut::AcesAP1), color);
    double luminance = 0.0;
    const ColorMatrix toXyz = ToXyz(ColorGamut::AcesAP1);
    for (int index = 0; index < 3; ++index) {
        ap1.c[index] = math::Clamp(ap1.c[index], 0.0, 65504.0);
        luminance += toXyz.m[1][index] * ap1.c[index];
    }

    for (double& channel : ap1.c) {
        channel = Mix(luminance, channel, 0.96);
    }

    return ap1;
}

double EvaluateSpline(const render::Aces1ToneCurve& curve, double value) noexcept {
    const double x = log10(fmax(value, 1.0e-10));
    const double minX = log10(curve.minX);
    const double middleX = log10(curve.middleX);
    const double maxX = log10(curve.maxX);
    if (x <= minX) {
        return curve.minY;
    }

    if (x >= maxX) {
        return curve.maxY;
    }

    const bool low = x < middleX;
    const double (&c)[5] = low ? curve.low : curve.high;
    const double coordinate =
        3.0 * (low ? (x - minX) / (middleX - minX) : (x - middleX) / (maxX - middleX));
    const int knot = static_cast<int>(coordinate);
    const double t = coordinate - knot;
    // 이차 B-spline의 세 basis다.
    const double y = 0.5 * (1.0 - t) * (1.0 - t) * c[knot] + (0.5 + t - t * t) * c[knot + 1] +
                     0.5 * t * t * c[knot + 2];
    return pow(10.0, y);
}

} // namespace

AcesColor Aces2Display(const AcesColor& scene, Span<const float> tables) noexcept {
    // 100 nit의 상한은 8 × 128이다.
    AcesColor clamped{};
    for (int index = 0; index < 3; ++index) {
        clamped.c[index] = math::Clamp(scene.c[index], 0.0, 1024.0) * ReferenceNits;
    }

    const AcesColor source =
        XyzToJmh(Apply(ToXyz(ColorGamut::AcesAP1), clamped), MakeWhite(ColorGamut::AcesAP0));
    const ToneScale scale = MakeToneScale();
    const double limitJ = NitsToLightness(PeakNits);
    const double middleJ = NitsToLightness(scale.middle * 100.0);
    AcesColor jmh = source;
    jmh.c[0] =
        NitsToLightness(EvaluateToneScale(scale, LightnessToNits(source.c[0]) / ReferenceNits));
    jmh.c[1] = CompressChroma(jmh, source.c[0], limitJ, tables);
    jmh = CompressGamut(jmh, limitJ, middleJ, tables);
    AcesColor rgb = Apply(render::InverseColor(ToXyz(ColorGamut::Srgb)),
                          JmhToXyz(jmh, MakeWhite(ColorGamut::Srgb)));
    for (double& channel : rgb.c) {
        channel = math::Clamp(channel, 0.0, PeakNits);
    }

    return rgb;
}

AcesColor Aces1Display(const AcesColor& scene, double gamutCompression) noexcept {
    const AcesColor ap0 =
        Apply(render::ColorSpaceConversion(ColorGamut::AcesAP1, ColorGamut::AcesAP0), scene);
    const AcesColor inside = CompressReferenceGamut(ap0);
    AcesColor compressed{};
    for (int index = 0; index < 3; ++index) {
        compressed.c[index] = Mix(ap0.c[index], inside.c[index], gamutCompression);
    }

    const AcesColor rendered = ReferenceRendering(compressed);
    const render::Aces1ToneCurve curve = render::MakeAces1ToneCurve(1.0e-4, 15.0, 1000.0);
    AcesColor nits{};
    for (int index = 0; index < 3; ++index) {
        const double toned = EvaluateSpline(curve, rendered.c[index]);
        nits.c[index] =
            math::Clamp((toned - curve.minY) / (curve.maxY - curve.minY), 0.0, 1.0) * curve.maxY;
    }

    return Apply(render::ColorSpaceConversion(ColorGamut::AcesAP1, ColorGamut::Srgb), nits);
}

} // namespace sandbox
