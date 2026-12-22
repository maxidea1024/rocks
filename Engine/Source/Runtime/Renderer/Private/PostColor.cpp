#include <Renderer/PostColor.h>

#include <Core/Math/MathUtility.h>
#include <Platform/PlatformMath.h>
#include <RenderData/PostSettings.h>
#include <RenderData/ViewDesc.h>

// 색 보정과 톤 매핑 방식의 설정 규칙이다(Docs/Design/Renderer 51.8절 PP5a).
namespace rocks::render {

namespace {

using platform::PlatformMath;

// 이보다 작은 흰색 균형 차이는 없는 것으로 본다(UE Epsilon).
constexpr float MinWhiteBalanceOffset = 1.0e-8f;
// 이 색온도보다 낮으면 주광 대신 흑체의 색도를 쓴다.
constexpr double DaylightStart = 4000.0;
// tint 1이 옮기는 CIE 1960 uv 거리다.
constexpr double TintDistance = 0.05;
// gamma는 이보다 작아지지 않는다(나누는 값이다).
constexpr float MinGradeGamma = 1.0e-4f;
// 이보다 가벼운 LUT는 버리고, 합이 이 이하면 LUT를 쓰지 않는다(UE).
constexpr float MinLutWeight = 1.0f / 512.0f;
constexpr float MinLutWeightSum = 0.001f;

bool Within(int32 value, int32 low, int32 high) noexcept {
    return value >= low && value <= high;
}

// NaN이면 거짓이다.
bool Inside(float value, float low, float high) noexcept {
    return value >= low && value <= high;
}

template <usize Count>
bool AllFinite(const float (&values)[Count]) noexcept {
    for (const float value : values) {
        if (!math::IsFinite(value)) {
            return false;
        }
    }

    return true;
}

bool AllFinite(const ColorGradeRange& range) noexcept {
    return AllFinite(range.saturation) && AllFinite(range.contrast) && AllFinite(range.gamma) &&
           AllFinite(range.gain) && AllFinite(range.offset);
}

struct Uv {
    double u;
    double v;
};

void UvToXy(const Uv& uv, double (&xy)[2]) noexcept {
    const double divisor = 2.0 * uv.u - 8.0 * uv.v + 4.0;
    xy[0] = 3.0 * uv.u / divisor;
    xy[1] = 2.0 * uv.v / divisor;
}

// 흑체의 CIE 1960 uv다(Krystek 1985, 1000–15000 K).
Uv PlanckianUv(double kelvin) noexcept {
    const double square = kelvin * kelvin;
    return Uv{(0.860117757 + 1.54118254e-4 * kelvin + 1.28641212e-7 * square) /
                  (1.0 + 8.42420235e-4 * kelvin + 7.08145163e-7 * square),
              (0.317398726 + 4.22806245e-5 * kelvin + 4.20481691e-8 * square) /
                  (1.0 - 2.89741816e-5 * kelvin + 1.61456053e-7 * square)};
}

// 흑체 궤적에서 등온선을 따라 tint만큼 옮긴 uv다.
Uv IsothermalUv(double kelvin, double tint) noexcept {
    const double square = kelvin * kelvin;
    const double u = (-1.13758118e9 - 1.91615621e6 * kelvin - 1.53177 * square) /
                     math::Square(1.41213984e6 + 1189.62 * kelvin + square);
    const double v = (1.97471536e9 - 705674.0 * kelvin - 308.607 * square) /
                     math::Square(6.19363586e6 - 179.456 * kelvin + square);
    const double inverse = 1.0 / PlatformMath::Sqrt(u * u + v * v);
    const Uv locus = PlanckianUv(kelvin);
    return Uv{locus.u + v * inverse * tint * TintDistance,
              locus.v - u * inverse * tint * TintDistance};
}

// CIE 주광 궤적의 xy다(4000–25000 K). 플랑크 상수의 개정을 반영해 6500 K가 D65다.
void DaylightXy(double kelvin, double (&xy)[2]) noexcept {
    const double inverse = 1.438 / (1.4388 * kelvin);
    const double x =
        inverse >= 1.0 / 7000.0
            ? 0.244063 + (0.09911e3 + (2.9678e6 - 4.6070e9 * inverse) * inverse) * inverse
            : 0.237040 + (0.24748e3 + (1.9018e6 - 2.0064e9 * inverse) * inverse) * inverse;
    xy[0] = x;
    xy[1] = -3.0 * x * x + 2.87 * x - 0.275;
}

} // namespace

const char* ValidateColorSettings(const ViewColorSettings& settings, const ViewFade& fade,
                                  const PostColorSettings& color) noexcept {
    if (!Inside(settings.colorMin, -MaxColorMapping, MaxColorMapping) ||
        !Inside(settings.colorMid, -MaxColorMapping, MaxColorMapping) ||
        !Inside(settings.colorMax, -MaxColorMapping, MaxColorMapping) ||
        !Within(settings.lutSize, MinColorLutSize, MaxColorLutSize) ||
        !Within(settings.innerLutSize, MinColorLutSize, MaxInnerColorLutSize) ||
        !Within(settings.lutShaper, 0, 1) ||
        !Within(settings.tonemappingMethod, -1, LastTonemappingMethod) ||
        !Within(settings.sdrInverseEotf, -1, 1) || !Within(settings.acesVersion, 1, 2) ||
        !(settings.acesSceneColorMultiplier > 0.0f) ||
        !(settings.acesSceneColorMultiplier <= MaxAcesSceneColorMultiplier) ||
        !Inside(settings.acesGamutCompression, 0.0f, 1.0f)) {
        return "color lookup table settings are out of range";
    }

    if (!AllFinite(fade.colorScale) || !AllFinite(fade.overlayColor)) {
        return "the view fade color is not finite";
    }

    if (static_cast<uint8>(color.temperatureMethod) > LastTemperatureMethod ||
        static_cast<uint8>(color.tonemappingMethod) > LastTonemappingMethod) {
        return "unknown white balance or tone mapping method";
    }

    if (!(color.whiteTemperature > 0.0f) || !math::IsFinite(color.whiteTemperature) ||
        !math::IsFinite(color.whiteTint)) {
        return "the white temperature is not positive or the white tint is not finite";
    }

    if (!AllFinite(color.global) || !AllFinite(color.shadows) || !AllFinite(color.midtones) ||
        !AllFinite(color.highlights) || !math::IsFinite(color.shadowsMax) ||
        !math::IsFinite(color.highlightsMin) || !math::IsFinite(color.highlightsMax)) {
        return "a color grading value is not finite";
    }

    if (color.gradingLutCount > PostColorSettings::MaxGradingLuts) {
        return "too many color grading lookup textures";
    }

    bool weights = color.neutralLutWeight >= 0.0f && math::IsFinite(color.neutralLutWeight);
    for (uint32 index = 0; index < color.gradingLutCount; ++index) {
        const float weight = color.gradingLuts[index].weight;
        weights = weights && weight >= 0.0f && math::IsFinite(weight);
    }

    return weights ? nullptr : "a color grading lookup texture weight is negative or not finite";
}

void ResolveColorSettings(const ViewDesc& desc, PostSettings& post) noexcept {
    if (desc.colorGrading && desc.colorSettings.grading) {
        return;
    }

    PostColorSettings color;
    if (desc.colorGrading) {
        for (uint32 index = 0; index < post.color.gradingLutCount; ++index) {
            color.gradingLuts[index] = post.color.gradingLuts[index];
        }

        color.gradingLutCount = post.color.gradingLutCount;
        color.neutralLutWeight = post.color.neutralLutWeight;
    }

    post.color = color;
    post.filmSlope = PostSettings::DefaultFilmSlope;
    post.filmToe = PostSettings::DefaultFilmToe;
    post.filmShoulder = PostSettings::DefaultFilmShoulder;
    post.filmBlackClip = PostSettings::DefaultFilmBlackClip;
    post.filmWhiteClip = PostSettings::DefaultFilmWhiteClip;
    post.blueCorrection = PostSettings::DefaultBlueCorrection;
    post.expandGamut = PostSettings::DefaultExpandGamut;
    post.toneCurveAmount = PostSettings::DefaultToneCurveAmount;
}

TonemappingMethod EffectiveTonemappingMethod(const PostColorSettings& color,
                                             const ViewColorSettings& settings) noexcept {
    return settings.tonemappingMethod >= 0
               ? static_cast<TonemappingMethod>(settings.tonemappingMethod)
               : color.tonemappingMethod;
}

bool UsesRec1886Display(const PostColorSettings& color,
                        const ViewColorSettings& settings) noexcept {
    return settings.sdrInverseEotf >= 0
               ? settings.sdrInverseEotf == 1
               : color.tonemappingMethod == TonemappingMethod::StandardAces;
}

bool HasWhiteBalance(const PostColorSettings& color) noexcept {
    return math::Abs(color.whiteTemperature - PostColorSettings::DefaultWhiteTemperature) >
               MinWhiteBalanceOffset ||
           math::Abs(color.whiteTint) > MinWhiteBalanceOffset;
}

ColorMatrix WhiteBalanceMatrix(const PostColorSettings& color) noexcept {
    if (!HasWhiteBalance(color)) {
        return ColorMatrix{};
    }

    const double kelvin = color.whiteTemperature;
    double locus[2];
    double shifted[2];
    UvToXy(PlanckianUv(kelvin), locus);
    UvToXy(IsothermalUv(kelvin, color.whiteTint), shifted);
    double white[2] = {locus[0], locus[1]};
    if (kelvin >= DaylightStart) {
        DaylightXy(kelvin, white);
    }

    white[0] += shifted[0] - locus[0];
    white[1] += shifted[1] - locus[1];
    const ColorMatrix adaptation = color.temperatureMethod == TemperatureMethod::WhiteBalance
                                       ? WhiteAdaptation(white, WhiteD65)
                                       : WhiteAdaptation(WhiteD65, white);
    const ColorMatrix toXyz = RgbToXyz(GamutChromaticities(ColorGamut::Srgb));
    return MultiplyColor(InverseColor(toXyz), MultiplyColor(adaptation, toXyz));
}

ColorPolynomial MappingPolynomial(const ViewColorSettings& settings) noexcept {
    ColorPolynomial out;
    out.c = settings.colorMin;
    out.b = 4.0f * settings.colorMid - 3.0f * settings.colorMin - settings.colorMax;
    out.a = settings.colorMax - settings.colorMin - out.b;
    return out;
}

ColorGradeFactors CombineColorGrades(const ColorGradeRange& range,
                                     const ColorGradeRange& global) noexcept {
    const auto product = [](const float (&a)[4], const float (&b)[4], uint32 channel) noexcept {
        return a[channel] * b[channel] * (a[3] * b[3]);
    };
    ColorGradeFactors out;
    for (uint32 channel = 0; channel < 3; ++channel) {
        out.saturation[channel] = product(range.saturation, global.saturation, channel);
        out.contrast[channel] = product(range.contrast, global.contrast, channel);
        out.inverseGamma[channel] =
            1.0f / math::Max(product(range.gamma, global.gamma, channel), MinGradeGamma);
        out.gain[channel] = product(range.gain, global.gain, channel);
        out.offset[channel] =
            range.offset[channel] + global.offset[channel] + (range.offset[3] + global.offset[3]);
    }

    return out;
}

bool HasColorGrades(const PostColorSettings& color) noexcept {
    const ColorGradeRange neutral;
    return !(color.global == neutral) || !(color.shadows == neutral) ||
           !(color.midtones == neutral) || !(color.highlights == neutral);
}

GradingLutSelection SelectGradingLuts(const PostColorSettings& color) noexcept {
    GradingLutSelection out;
    bool taken[PostColorSettings::MaxGradingLuts]{};
    float sum = color.neutralLutWeight;
    const uint32 count = math::Min(color.gradingLutCount, PostColorSettings::MaxGradingLuts);
    while (out.count < GradingLutSelection::MaxLuts) {
        uint32 best = count;
        for (uint32 index = 0; index < count; ++index) {
            // 같은 가중이면 뒤에 넣은 것이다(UE).
            if (!taken[index] && !color.gradingLuts[index].texture.IsNull() &&
                (best == count ||
                 color.gradingLuts[best].weight <= color.gradingLuts[index].weight)) {
                best = index;
            }
        }

        if (best == count || color.gradingLuts[best].weight < MinLutWeight) {
            break;
        }

        taken[best] = true;
        out.luts[out.count] = color.gradingLuts[best];
        ++out.count;
        sum += color.gradingLuts[best].weight;
    }

    if (sum <= MinLutWeightSum) {
        return GradingLutSelection{};
    }

    const float inverse = 1.0f / sum;
    out.neutralWeight = color.neutralLutWeight * inverse;
    for (uint32 index = 0; index < out.count; ++index) {
        out.luts[index].weight *= inverse;
    }

    return out;
}

} // namespace rocks::render
