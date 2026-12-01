#include "TextureBuildSteps.h"
#include "TextureUeMath.h"

#include <Base/NumericLimits.h>

#include <math.h>

// 텍스처 빌드의 색 보정·chroma key·Bokeh·알파 판정이다(Docs/Design/AssetSystem 12.18 TP2b — UE
// 5.8 TextureCompressorModule.cpp 2656–3131, Color.cpp LinearRGBToHSV·HSVToLinearRGB 383–443,
// ImageParallelFor.cpp 평균·min·max를 같은 식과 연산 순서로 옮겼다). 비교는 UE FMath 식(Min =
// a < b ? a : b, Max = b < a ? a : b, Clamp = Max(Min(x, hi), lo))이다.
namespace rocks::texture_build_detail {

namespace build_adjust {

namespace {

// UE KINDA_SMALL_NUMBER·SMALL_NUMBER다.
constexpr float KindaSmallNumber = 1.e-4f;
constexpr float SmallNumber = 1.e-8f;
// 색조 한 바퀴와 한 칸(6분할)이다(UE Color.cpp 383–443).
constexpr float HueTurn = 360.0f;
constexpr float HueSector = 60.0f;
constexpr float HueGreen = 120.0f;
constexpr float HueBlue = 240.0f;
constexpr uint32 HueSectors = 6;
// 옛 경로 vibrance 지수(UE SatRaisePow)와 vibrance 절반 배율이다.
constexpr float VibrancePower = 5.0f;
constexpr float VibranceHalf = 0.5f;
// Bokeh 목표 평균 휘도와 나눗셈 하한이다(UE ComputeBokehAlpha LumGoal·0.001).
constexpr float BokehLuminanceGoal = 0.25f;
constexpr float BokehLuminanceMinimum = 0.001f;
constexpr float OneThird = 1.0f / 3.0f;
// 8비트 알파 문턱이다(UE DetermineAlphaChannelTransparency FloatNonOpaqueAlpha).
constexpr float NonOpaqueAlpha = 254.5f / 255.0f;
// UE ComputeChannelLinearMinMax_Generic이 행으로 나누지 않고 한 줄로 접는 화소 수 상한이다.
constexpr usize TinyImagePixels = 32;

// HSV 6분할 swizzle이다(UE HSVToLinearRGB RGBSwizzle).
constexpr uint8 HueSwizzle[HueSectors][3] = {
    {0, 3, 1}, {2, 0, 1}, {1, 0, 3}, {1, 2, 0}, {3, 1, 0}, {0, 1, 2},
};

bool NearlyEqual(float a, float b) noexcept {
    return fabsf(a - b) <= KindaSmallNumber;
}

// UE FLinearColor::Equals(엄격 <).
bool ColorEquals(const float* a, const float* b, float tolerance) noexcept {
    return fabsf(a[Red] - b[Red]) < tolerance && fabsf(a[Green] - b[Green]) < tolerance &&
           fabsf(a[Blue] - b[Blue]) < tolerance && fabsf(a[Alpha] - b[Alpha]) < tolerance;
}

// UE FLinearColor::LinearRGBToHSV(R = H, G = S, B = V, A = A).
void LinearRgbToHsv(const float* color, float* hsv) noexcept {
    const float red = color[Red];
    const float green = color[Green];
    const float blue = color[Blue];
    const float minimum = UeMinFloat(UeMinFloat(red, green), blue);
    const float maximum = UeMaxFloat(UeMaxFloat(red, green), blue);
    const float range = maximum - minimum;
    hsv[Alpha] = color[Alpha];
    if (maximum <= 0.0f) {
        hsv[Red] = 0.0f;
        hsv[Green] = 0.0f;
        hsv[Blue] = 0.0f;
        return;
    }

    // FMath::Fmod(x, 360)은 |360| > SMALL_NUMBER라 fmodf다.
    float hue = 0.0f;
    if (maximum == minimum) {
        hue = 0.0f;
    } else if (maximum == red) {
        hue = fmodf((((green - blue) / range) * HueSector) + HueTurn, HueTurn);
    } else if (maximum == green) {
        hue = (((blue - red) / range) * HueSector) + HueGreen;
    } else if (maximum == blue) {
        hue = (((red - green) / range) * HueSector) + HueBlue;
    }

    hsv[Red] = hue;
    hsv[Green] = maximum == 0.0f ? 0.0f : range / maximum;
    hsv[Blue] = maximum;
}

// UE FLinearColor::HSVToLinearRGB. 색조가 NaN이면(Inf·NaN 입력 — UE는 정의되지 않은 정수 변환)
// swizzle 0번이다(12.18 TP2b — 결정적 규칙).
void HsvToLinearRgb(const float* hsv, float* color) noexcept {
    float hue = fmodf(hsv[Red], HueTurn);
    if (hue < 0.0f) {
        hue += HueTurn;
    }

    const float saturation = UeClampFloat(hsv[Green], 0.0f, 1.0f);
    const float value = hsv[Blue];
    const float sector = hue / HueSector;
    // 유한한 색조는 [0, 360]이라 sector는 [0, 6]이다.
    const uint32 whole = sector >= 0.0f && sector <= static_cast<float>(HueSectors)
                             ? static_cast<uint32>(sector)
                             : 0;
    const float fraction = sector - static_cast<float>(whole);
    const float values[4] = {
        value,
        value * (1.0f - saturation),
        value * (1.0f - (fraction * saturation)),
        value * (1.0f - ((1.0f - fraction) * saturation)),
    };
    const uint8* swizzle = HueSwizzle[whole % HueSectors];
    color[Red] = values[swizzle[0]];
    color[Green] = values[swizzle[1]];
    color[Blue] = values[swizzle[2]];
    color[Alpha] = hsv[Alpha];
}

// 경로가 공유하는 켜짐 조건과 접은 색조·키 색이다(UE AdjustColorsNew·Old 머리).
struct Prepared {
    bool brightnessCurve = false;
    bool vibrance = false;
    bool rgbCurve = false;
    bool saturation = false;
    bool value = false;
    float hue = 0.0f;
    float key[Channels] = {};
    float keyThreshold = 0.0f;
};

Prepared Prepare(const AdjustParams& params) noexcept {
    Prepared out;
    out.brightnessCurve =
        !NearlyEqual(params.brightnessCurve, 1.0f) && params.brightnessCurve != 0.0f;
    out.vibrance = !(fabsf(params.vibrance) <= KindaSmallNumber);
    out.rgbCurve = !NearlyEqual(params.rgbCurve, 1.0f) && params.rgbCurve != 0.0f;
    out.saturation = params.saturation != 1.0f || out.vibrance;
    out.value = params.brightness != 1.0f || out.brightnessCurve;
    // 색조를 [0, 360]으로 접는다(fmodf는 정확한 연산).
    float hue = params.hue;
    if (hue != 0.0f && (hue < 0.0f || hue > HueTurn)) {
        hue = fmodf(hue, HueTurn);
        if (hue < 0.0f) {
            hue += HueTurn;
        }
    }

    out.hue = hue;
    // 키 색은 FLinearColor(FColor) — sRGB 표와 알파 v × (1/255)다(텍스처 sRGB 설정과 무관).
    const Color key = params.chromaKeyColor;
    out.key[Red] = UeSrgbToLinearTable[key.r];
    out.key[Green] = UeSrgbToLinearTable[key.g];
    out.key[Blue] = UeSrgbToLinearTable[key.b];
    out.key[Alpha] = UeUnorm8ToFloat(key.a);
    out.keyThreshold = params.chromaKeyThreshold + SmallNumber;
    return out;
}

// UE AdjustColorsOld(TCM 2672–2811).
void AdjustOld(const AdjustParams& params, const Prepared& prepared, float* texel) noexcept {
    float original[Channels] = {texel[Red], texel[Green], texel[Blue], texel[Alpha]};
    // 키와 같으면 투명으로 바꾼 뒤 나머지 보정을 계속한다(UE 옛 동작).
    if (params.chromaKey && ColorEquals(original, prepared.key, prepared.keyThreshold)) {
        original[Red] = 0.0f;
        original[Green] = 0.0f;
        original[Blue] = 0.0f;
        original[Alpha] = 0.0f;
    }

    float hsv[Channels];
    LinearRgbToHsv(original, hsv);
    const float originalLuminance = hsv[Blue];
    if (prepared.value) {
        hsv[Blue] *= params.brightness;
        if (prepared.brightnessCurve) {
            hsv[Blue] = UePow(hsv[Blue], params.brightnessCurve);
        }

        if (!params.hdrSource) {
            hsv[Blue] = UeClampFloat(hsv[Blue], 0.0f, 1.0f);
        }
    }

    if (prepared.saturation) {
        if (prepared.vibrance) {
            const float raised = UePow(1.0f - hsv[Green], VibrancePower);
            const float clamped = UeClampFloat(params.vibrance, 0.0f, 1.0f);
            const float half = clamped * VibranceHalf;
            const float product = half * raised;
            hsv[Green] += product;
        }

        hsv[Green] *= params.saturation;
        hsv[Green] = UeClampFloat(hsv[Green], 0.0f, 1.0f);
    }

    if (prepared.hue != 0.0f) {
        hsv[Red] += prepared.hue;
        if (hsv[Red] >= HueTurn) {
            hsv[Red] -= HueTurn;
        }
    }

    float color[Channels];
    HsvToLinearRgb(hsv, color);
    if (prepared.rgbCurve) {
        color[Red] = UePow(color[Red], params.rgbCurve);
        color[Green] = UePow(color[Green], params.rgbCurve);
        color[Blue] = UePow(color[Blue], params.rgbCurve);
    }

    if (params.hdrSource) {
        const float limit = originalLuminance > 1.0f ? originalLuminance : 1.0f;
        color[Red] = UeClampFloat(color[Red], 0.0f, limit);
        color[Green] = UeClampFloat(color[Green], 0.0f, limit);
        color[Blue] = UeClampFloat(color[Blue], 0.0f, limit);
    }

    texel[Red] = color[Red];
    texel[Green] = color[Green];
    texel[Blue] = color[Blue];
    texel[Alpha] = UeLerpFloat(params.minAlpha, params.maxAlpha, original[Alpha]);
}

// UE AdjustColorsNew(TCM 2814–2957).
void AdjustNew(const AdjustParams& params, const Prepared& prepared, float* texel) noexcept {
    if (params.chromaKey && ColorEquals(texel, prepared.key, prepared.keyThreshold)) {
        texel[Red] = 0.0f;
        texel[Green] = 0.0f;
        texel[Blue] = 0.0f;
        texel[Alpha] = 0.0f;
        return;
    }

    float original[Channels] = {texel[Red], texel[Green], texel[Blue], texel[Alpha]};
    for (usize channel = Red; channel <= Blue; ++channel) {
        original[channel] = params.hdrSource ? UeMaxFloat(original[channel], 0.0f)
                                             : UeClampFloat(original[channel], 0.0f, 1.0f);
    }

    float hsv[Channels];
    LinearRgbToHsv(original, hsv);
    if (prepared.value) {
        hsv[Blue] *= params.brightness;
        if (prepared.brightnessCurve) {
            hsv[Blue] = UePow(hsv[Blue], params.brightnessCurve);
        }

        if (!params.hdrSource) {
            hsv[Blue] = UeClampFloat(hsv[Blue], 0.0f, 1.0f);
        }
    }

    if (prepared.saturation) {
        if (prepared.vibrance) {
            // 곱 다섯 번(UE와 같은 순서 — ((((x · x) · x) · x) · x)).
            const float inverse = 1.0f - hsv[Green];
            const float raised = inverse * inverse * inverse * inverse * inverse;
            const float clamped = UeClampFloat(params.vibrance, 0.0f, 1.0f);
            const float half = clamped * VibranceHalf;
            const float product = half * raised;
            hsv[Green] += product;
        }

        hsv[Green] *= params.saturation;
    }

    hsv[Red] += prepared.hue;
    float color[Channels];
    HsvToLinearRgb(hsv, color);
    if (prepared.rgbCurve) {
        color[Red] = UePow(color[Red], params.rgbCurve);
        color[Green] = UePow(color[Green], params.rgbCurve);
        color[Blue] = UePow(color[Blue], params.rgbCurve);
    }

    texel[Red] = color[Red];
    texel[Green] = color[Green];
    texel[Blue] = color[Blue];
    texel[Alpha] =
        UeLerpFloat(params.minAlpha, params.maxAlpha, UeClampFloat(original[Alpha], 0.0f, 1.0f));
}

struct AdjustJob {
    const AdjustParams* params;
    Prepared prepared;
    float* texels;
    usize width;
};

void AdjustRows(void* context, uint64 begin, uint64 end) noexcept {
    const AdjustJob& job = *static_cast<const AdjustJob*>(context);
    float* first = job.texels + begin * job.width * Channels;
    const usize count = static_cast<usize>(end - begin) * job.width;
    for (usize index = 0; index < count; ++index) {
        float* texel = first + index * Channels;
        if (job.params->useNewMipFilter) {
            AdjustNew(*job.params, job.prepared, texel);
        } else {
            AdjustOld(*job.params, job.prepared, texel);
        }
    }
}

struct BokehJob {
    float* texels;
    usize width;
    float* sums;
    float scale;
};

// 행마다 0부터 원소 순서로 더한다(UE SumColors — 벡터 덧셈은 칸마다 같은 float 합).
void SumRows(void* context, uint64 begin, uint64 end) noexcept {
    const BokehJob& job = *static_cast<const BokehJob*>(context);
    for (uint64 row = begin; row < end; ++row) {
        const float* texel = job.texels + row * job.width * Channels;
        float sum[Channels] = {0.0f, 0.0f, 0.0f, 0.0f};
        for (usize x = 0; x < job.width; ++x) {
            for (usize channel = 0; channel < Channels; ++channel) {
                sum[channel] += texel[x * Channels + channel];
            }
        }

        for (usize channel = 0; channel < Channels; ++channel) {
            job.sums[row * Channels + channel] = sum[channel];
        }
    }
}

// 배율을 곱하고 A = Clamp((R + G + B) · (1/3), 0, 1)이다(UE ComputeBokehAlpha 화소 단계).
void ScaleRows(void* context, uint64 begin, uint64 end) noexcept {
    const BokehJob& job = *static_cast<const BokehJob*>(context);
    float* first = job.texels + begin * job.width * Channels;
    const usize count = static_cast<usize>(end - begin) * job.width;
    for (usize index = 0; index < count; ++index) {
        float* texel = first + index * Channels;
        texel[Red] *= job.scale;
        texel[Green] *= job.scale;
        texel[Blue] *= job.scale;
        texel[Alpha] *= job.scale;
        const float luminance = (texel[Red] + texel[Green] + texel[Blue]) * OneThird;
        texel[Alpha] = UeClampFloat(luminance, 0.0f, 1.0f);
    }
}

// SSE minps·maxps다(둘 중 NaN이면 둘째 값).
void FoldMinMax(float& minimum, float& maximum, float value) noexcept {
    minimum = minimum < value ? minimum : value;
    maximum = maximum > value ? maximum : value;
}

} // namespace

AdjustParams AdjustParamsFor(const TextureBuildSettings& settings) noexcept {
    AdjustParams out;
    out.brightness = settings.adjustBrightness;
    out.brightnessCurve = settings.adjustBrightnessCurve;
    out.vibrance = settings.adjustVibrance;
    out.saturation = settings.adjustSaturation;
    out.rgbCurve = settings.adjustRGBCurve;
    out.hue = settings.adjustHue;
    out.minAlpha = settings.adjustMinAlpha;
    out.maxAlpha = settings.adjustMaxAlpha;
    out.chromaKey = settings.chromaKey;
    out.chromaKeyThreshold = settings.chromaKeyThreshold;
    out.chromaKeyColor = settings.chromaKeyColor;
    out.hdrSource = settings.format == TextureSourceFormat::RGBA16F ||
                    settings.format == TextureSourceFormat::RGBA32F ||
                    settings.format == TextureSourceFormat::R16F ||
                    settings.format == TextureSourceFormat::R32F;
    out.useNewMipFilter = settings.useNewMipFilter;
    return out;
}

bool NeedAdjustColors(const AdjustParams& params) noexcept {
    return !NearlyEqual(params.brightness, 1.0f) || !NearlyEqual(params.brightnessCurve, 1.0f) ||
           !NearlyEqual(params.saturation, 1.0f) || !NearlyEqual(params.vibrance, 0.0f) ||
           !NearlyEqual(params.rgbCurve, 1.0f) || !NearlyEqual(params.hue, 0.0f) ||
           !NearlyEqual(params.minAlpha, 0.0f) || !NearlyEqual(params.maxAlpha, 1.0f) ||
           params.chromaKey;
}

void AdjustColors(const AdjustParams& params, float* texels, usize count) noexcept {
    // count개를 한 행으로 본다.
    AdjustJob job{&params, Prepare(params), texels, count};
    AdjustRows(&job, 0, 1);
}

Result<void> AdjustLevel(const AdjustParams& params, Level& level,
                         const TextureBuildExecution& execution) noexcept {
    if (!NeedAdjustColors(params)) {
        return Result<void>::Success();
    }

    // (평면, 행) 단위 batch다(texel마다 독립 — UE ImageParallelFor).
    AdjustJob job{&params, Prepare(params), level.texels.Data(), level.width};
    const build_mips::RowPlan plan =
        build_mips::PlanRows(uint64{level.layers} * level.depth * level.height, level.width);
    return build_mips::RunRows(execution, plan, &job, &AdjustRows);
}

Result<void> ComputeBokehAlpha(Allocator& allocator, Level& level,
                               const TextureBuildExecution& execution) noexcept {
    // 행(높이 × depth × layer — UE 높이 × slice)마다 합한 뒤 행 합을 행 순서로 더하고 1/화소 수를
    // 곱한다(UE ComputeImageLinearAverage — 분할과 무관한 순서).
    const uint64 rows = uint64{level.layers} * level.depth * level.height;
    Array<float> sums(allocator);
    if (auto sized = sums.TryResize(static_cast<usize>(rows) * Channels); !sized) {
        return sized;
    }

    BokehJob job{level.texels.Data(), level.width, sums.Data(), 1.0f};
    const build_mips::RowPlan plan = build_mips::PlanRows(rows, level.width);
    if (auto summed = build_mips::RunRows(execution, plan, &job, &SumRows); !summed) {
        return summed;
    }

    float average[Channels] = {0.0f, 0.0f, 0.0f, 0.0f};
    for (uint64 row = 0; row < rows; ++row) {
        for (usize channel = 0; channel < Channels; ++channel) {
            average[channel] += sums[static_cast<usize>(row) * Channels + channel];
        }
    }

    const uint64 pixels = rows * level.width;
    const float inverse = 1.0f / static_cast<float>(pixels);
    for (float& channel : average) {
        channel *= inverse;
    }

    // 평균 휘도를 0.25로 맞춘다(배율 (1, 1, 1, 1) × 목표 / max(휘도, 0.001)).
    const float luminance = (average[Red] + average[Green] + average[Blue]) * OneThird;
    job.scale = BokehLuminanceGoal / UeMaxFloat(luminance, BokehLuminanceMinimum);
    return build_mips::RunRows(execution, plan, &job, &ScaleRows);
}

AlphaRange SourceAlphaRange(const Level& level) noexcept {
    const usize pixels = level.texels.Size() / Channels;
    float minimum = 0.0f;
    float maximum = 0.0f;
    if (pixels != 0 && pixels <= TinyImagePixels) {
        // 작은 그림은 전체를 한 줄로 접는다(첫 값은 첫 texel — 그 texel도 다시 접는다).
        minimum = level.texels[Alpha];
        maximum = minimum;
        for (usize index = 0; index < pixels; ++index) {
            FoldMinMax(minimum, maximum, level.texels[index * Channels + Alpha]);
        }
    } else if (pixels != 0) {
        // 행마다 접고 행 결과를 행 0부터 다시 접는다.
        const usize width = level.width;
        const usize rows = pixels / width;
        float netMinimum = 0.0f;
        float netMaximum = 0.0f;
        for (usize row = 0; row < rows; ++row) {
            const float* alpha = level.texels.Data() + row * width * Channels + Alpha;
            float rowMinimum = alpha[0];
            float rowMaximum = rowMinimum;
            for (usize x = 0; x < width; ++x) {
                FoldMinMax(rowMinimum, rowMaximum, alpha[x * Channels]);
            }

            if (row == 0) {
                netMinimum = rowMinimum;
                netMaximum = rowMaximum;
            }

            netMinimum = netMinimum < rowMinimum ? netMinimum : rowMinimum;
            netMaximum = netMaximum > rowMaximum ? netMaximum : rowMaximum;
        }

        minimum = netMinimum;
        maximum = netMaximum;
    }

    // 층 접기(UE Texture.cpp 4919–4950 — 시작 값 FLT_MAX·−FLT_MAX와 FMath::Min·Max).
    AlphaRange out;
    out.minimum = UeMinFloat(minimum, NumericLimits<float>::Max());
    out.maximum = UeMaxFloat(maximum, NumericLimits<float>::Lowest());
    return out;
}

bool AlphaTransparent(const AdjustParams& params, bool bokeh, AlphaRange range) noexcept {
    // chroma key·Bokeh는 알파가 있다고 본다(UE TCM 3029–3048).
    if (params.chromaKey || bokeh) {
        return true;
    }

    // 보정이 알파에 하는 일은 Lerp(MinAlpha, MaxAlpha, A)뿐이다(RGB·HSV와 무관 — TCM 2808·2950).
    float first = range.minimum;
    float second = range.maximum;
    if (NeedAdjustColors(params)) {
        if (params.useNewMipFilter) {
            first = UeLerpFloat(params.minAlpha, params.maxAlpha, UeClampFloat(first, 0.0f, 1.0f));
            second =
                UeLerpFloat(params.minAlpha, params.maxAlpha, UeClampFloat(second, 0.0f, 1.0f));
        } else {
            first = UeLerpFloat(params.minAlpha, params.maxAlpha, first);
            second = UeLerpFloat(params.minAlpha, params.maxAlpha, second);
        }
    }

    return UeMinFloat(first, second) <= NonOpaqueAlpha;
}

void ApplyYCoCgBlockScale(Level& level) noexcept {
    // UE 상수(float 식 그대로).
    constexpr float Center = 128.f / 255.f;
    constexpr float QuarterRange = 32.f / 255.f;
    constexpr float HalfRange = 64.f / 255.f;
    constexpr uint32 Block = 4;
    const uint32 blocksX = level.width / Block;
    const uint32 blocksY = level.height / Block;
    const uint32 planes = level.layers * level.depth;
    for (uint32 plane = 0; plane < planes; ++plane) {
        const uint32 layer = plane / level.depth;
        const uint32 z = plane % level.depth;
        for (uint32 by = 0; by < blocksY; ++by) {
            for (uint32 bx = 0; bx < blocksX; ++bx) {
                float maxComponent = 0.f;
                for (uint32 y = 0; y < Block; ++y) {
                    const float* color = level.At(layer, z, by * Block + y, bx * Block);
                    for (uint32 x = 0; x < Block; ++x, color += Channels) {
                        maxComponent = UeMaxFloat(fabsf(color[Red] - Center), maxComponent);
                        maxComponent = UeMaxFloat(fabsf(color[Green] - Center), maxComponent);
                    }
                }

                const float scale = maxComponent < QuarterRange ? 4.f
                                    : maxComponent < HalfRange  ? 2.f
                                                                : 1.f;
                const float outB = (scale - 1.f) * 8.f / 255.f;
                for (uint32 y = 0; y < Block; ++y) {
                    float* color = level.At(layer, z, by * Block + y, bx * Block);
                    for (uint32 x = 0; x < Block; ++x, color += Channels) {
                        color[Red] = (color[Red] - Center) * scale + Center;
                        color[Green] = (color[Green] - Center) * scale + Center;
                        color[Blue] = outB;
                    }
                }
            }
        }
    }
}

} // namespace build_adjust

} // namespace rocks::texture_build_detail
