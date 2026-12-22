#include <Renderer/PostLens.h>

#include <Core/Math/MathUtility.h>
#include <Platform/PlatformMath.h>
#include <RenderData/PostSettings.h>
#include <RenderData/ViewDesc.h>

// 렌즈·필름 효과의 설정 규칙과 내장 텍스처다(Docs/Design/Renderer 51.7절 PP4).
namespace rocks::render {

namespace {

// 색수차 식의 상수다(UE PostProcessTonemap.cpp): 빨강·초록·파랑의 파장(nm)과 파장 차이에 곱하는
// 값이다. 파랑이 제자리다.
constexpr float RedWavelength = 611.3f;
constexpr float GreenWavelength = 549.1f;
constexpr float BlueWavelength = 464.3f;
constexpr float WavelengthScale = 0.007f;
constexpr float PercentToFraction = 0.01f;
// 이보다 화면 끝에 가까운 시작 거리는 배율이 0이다(나누는 값이 0이 된다).
constexpr float MaxFringeStart = 1.0f - 1.0e-4f;

// sRGB 작업 공간의 휘도 가중이다(셰이더 PostLuminanceWeights와 같다).
constexpr float LuminanceWeights[3] = {0.2126390059f, 0.7151686788f, 0.0721923154f};

// 내장 grain의 난수(고정 seed)와 이웃 1-2-1 흐리기의 가중 합이다.
constexpr uint32 GrainSeed = 0x9E3779B9u;
constexpr uint32 GrainChannels = 3;
constexpr uint32 GrainKernelSum = 16;
constexpr uint32 GrainKernel[3] = {1, 2, 1};

// 이보다 작은 값의 lens flare는 끈다(UE SMALL_NUMBER, FLinearColor::IsAlmostBlack의 제곱 값).
constexpr float MinFlareSetting = 1.0e-8f;
constexpr float MinFlareTintSquared = 1.0e-5f;
// 내장 보케의 가운데 밝기와, 테두리가 밝아지기 시작하고 끝나는 반지름, 가장자리가 사라지기 시작하는
// 반지름이다(원의 반지름이 1).
constexpr float BokehCenter = 0.7f;
constexpr float BokehRimStart = 0.65f;
constexpr float BokehRimEnd = 0.9f;
constexpr float BokehEdgeStart = 0.93f;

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

// 유한하고 음수가 아닌가다.
bool AllPositive(Span<const float> values) noexcept {
    for (const float value : values) {
        if (!(value >= 0.0f) || !math::IsFinite(value)) {
            return false;
        }
    }

    return true;
}

float SmoothRamp(float start, float end, float value) noexcept {
    const float t = math::Clamp((value - start) / (end - start), 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

// 정수 세 개를 고르게 섞은 난수다.
uint32 GrainHash(uint32 x, uint32 y, uint32 channel) noexcept {
    uint32 value = GrainSeed ^ (x + y * static_cast<uint32>(BuiltinFilmGrainSize) +
                                channel * static_cast<uint32>(BuiltinFilmGrainSize) *
                                    static_cast<uint32>(BuiltinFilmGrainSize));
    value = (value ^ (value >> 16)) * 0x7FEB352Du;
    value = (value ^ (value >> 15)) * 0x846CA68Bu;
    return value ^ (value >> 16);
}

} // namespace

const char* ValidateLensSettings(const ViewLensSettings& settings,
                                 const PostLensSettings& lens) noexcept {
    if (!Within(settings.fringeQuality, 0, MaxFringeQuality) ||
        !Inside(settings.fringeMax, -1.0f, MaxFringePercent) ||
        !Within(settings.filmGrainSequenceLength, 1, MaxFilmGrainSequenceLength) ||
        !Within(settings.lensFlareQuality, 0, MaxLensFlareQuality) ||
        !Inside(settings.distortionLutPercentage, MinDistortionLutPercentage,
                MaxDistortionLutPercentage) ||
        !Inside(settings.distortionAffectsScreenPercentage, 0.0f, 1.0f) ||
        !Inside(settings.paniniDistance, 0.0f, MaxPaniniDistance) ||
        !Inside(settings.paniniVerticalCompression, -MaxPaniniVerticalCompression,
                MaxPaniniVerticalCompression) ||
        !Inside(settings.paniniScreenFit, 0.0f, 1.0f)) {
        return "lens quality settings are out of range";
    }

    if (static_cast<uint8>(lens.vignetteType) > LastVignetteType) {
        return "unknown vignette type";
    }

    const float positive[] = {lens.fringeIntensity,
                              lens.fringeStartOffset,
                              lens.bloomDirtMaskIntensity,
                              lens.vignetteSize[0],
                              lens.vignetteSize[1],
                              lens.vignetteSoftness,
                              lens.filmGrainIntensity,
                              lens.filmGrainIntensityShadows,
                              lens.filmGrainIntensityMidtones,
                              lens.filmGrainIntensityHighlights,
                              lens.filmGrainShadowsMax,
                              lens.filmGrainHighlightsMin,
                              lens.filmGrainHighlightsMax,
                              lens.filmGrainScale[0],
                              lens.filmGrainScale[1],
                              lens.lensFlareIntensity,
                              lens.lensFlareBokehSize,
                              lens.lensFlareThreshold};
    if (!AllPositive(positive) || !AllPositive(lens.sceneColorTint)) {
        return "a lens effect intensity, size or threshold is negative or not finite";
    }

    bool finite = AllFinite(lens.bloomDirtMaskTint) && AllFinite(lens.vignetteCenter) &&
                  AllFinite(lens.vignetteColor) && AllFinite(lens.lensFlareTint);
    for (const LensFlareTint& flare : lens.lensFlareTints) {
        finite = finite && AllFinite(flare.color) && math::IsFinite(flare.position);
    }

    return finite ? nullptr : "a lens effect color or position is not finite";
}

void ResolveLensSettings(const ViewDesc& desc, bool postProcessing, PostSettings& post) noexcept {
    const ViewLensSettings& settings = desc.lensSettings;
    PostLensSettings& lens = post.lens;
    if (!postProcessing) {
        for (float& channel : lens.sceneColorTint) {
            channel = 1.0f;
        }
    }

    if (!postProcessing || !desc.vignette) {
        post.vignetteIntensity = 0.0f;
    }

    if (!postProcessing || !desc.sceneColorFringe || settings.fringeQuality <= 0) {
        lens.fringeIntensity = 0.0f;
    } else if (settings.fringeMax >= 0.0f) {
        lens.fringeIntensity = math::Min(lens.fringeIntensity, settings.fringeMax);
    }

    if (!postProcessing || !desc.filmGrain || !settings.filmGrain) {
        lens.filmGrainIntensity = 0.0f;
    }

    if (!postProcessing || !desc.lensFlares || settings.lensFlareQuality <= 0) {
        lens.lensFlareIntensity = 0.0f;
    }
}

float SceneColorTintLuminance(const PostLensSettings& lens) noexcept {
    return lens.sceneColorTint[0] * LuminanceWeights[0] +
           lens.sceneColorTint[1] * LuminanceWeights[1] +
           lens.sceneColorTint[2] * LuminanceWeights[2];
}

FringeScales ComputeFringeScales(const PostLensSettings& lens) noexcept {
    FringeScales scales;
    if (!(lens.fringeIntensity > MinFringeIntensity) || lens.fringeStartOffset >= MaxFringeStart) {
        return scales;
    }

    const float scale = lens.fringeIntensity * PercentToFraction * WavelengthScale /
                        (1.0f - lens.fringeStartOffset);
    scales.red = scale * (RedWavelength - BlueWavelength);
    scales.green = scale * (GreenWavelength - BlueWavelength);
    return scales;
}

uint32 NearestMip(double texelsPerPixel, uint32 mips) noexcept {
    if (mips <= 1 || !(texelsPerPixel > 1.0)) {
        return 0;
    }

    const double mip = math::Floor(platform::PlatformMath::Log2(texelsPerPixel) + 0.5);
    return static_cast<uint32>(math::Min(mip, static_cast<double>(mips - 1)));
}

uint32 NearestScreenMip(IntVec2 texture, uint32 mips, IntVec2 screen) noexcept {
    if (mips <= 1 || texture.x <= 0 || texture.y <= 0 || screen.x <= 0 || screen.y <= 0) {
        return 0;
    }

    return NearestMip(math::Max(static_cast<double>(texture.x) / static_cast<double>(screen.x),
                                static_cast<double>(texture.y) / static_cast<double>(screen.y)),
                      mips);
}

bool MakeBuiltinFilmGrain(Span<uint8> out) noexcept {
    if (out.Size() < BuiltinFilmGrainBytes) {
        return false;
    }

    constexpr uint32 Side = static_cast<uint32>(BuiltinFilmGrainSize);
    for (uint32 y = 0; y < Side; ++y) {
        for (uint32 x = 0; x < Side; ++x) {
            const usize texel = (static_cast<usize>(y) * Side + x) * 4;
            for (uint32 channel = 0; channel < GrainChannels; ++channel) {
                // 이웃과 섞어 알갱이가 texel 하나보다 조금 크다. 가장자리는 반대쪽과 이어진다.
                uint32 sum = 0;
                for (uint32 row = 0; row < 3; ++row) {
                    for (uint32 column = 0; column < 3; ++column) {
                        const uint32 value = GrainHash((x + column + Side - 1) % Side,
                                                       (y + row + Side - 1) % Side, channel) &
                                             0xFFu;
                        sum += value * GrainKernel[row] * GrainKernel[column];
                    }
                }

                out[texel + channel] =
                    static_cast<uint8>((sum + GrainKernelSum / 2) / GrainKernelSum);
            }

            out[texel + 3] = 255;
        }
    }

    return true;
}

bool LensFlareEnabled(const PostSettings& post, const ViewLensSettings& settings) noexcept {
    const PostLensSettings& lens = post.lens;
    bool tinted = false;
    for (const float channel : lens.lensFlareTint) {
        tinted = tinted || channel * channel >= MinFlareTintSquared;
    }

    return settings.lensFlareQuality > 0 && tinted && lens.lensFlareIntensity > MinFlareSetting &&
           lens.lensFlareBokehSize > MinFlareSetting && post.bloomIntensity > 0.0f;
}

bool MakeBuiltinLensFlareBokeh(Span<uint8> out) noexcept {
    if (out.Size() < BuiltinBokehBytes) {
        return false;
    }

    const float half = static_cast<float>(BuiltinBokehSize) * 0.5f;
    usize offset = 0;
    for (int32 y = 0; y < BuiltinBokehSize; ++y) {
        for (int32 x = 0; x < BuiltinBokehSize; ++x) {
            const float dx = (static_cast<float>(x) + 0.5f) / half - 1.0f;
            const float dy = (static_cast<float>(y) + 0.5f) / half - 1.0f;
            const float radius = platform::PlatformMath::Sqrt(dx * dx + dy * dy);
            const float inside = 1.0f - SmoothRamp(BokehEdgeStart, 1.0f, radius);
            const float level =
                math::Lerp(BokehCenter, 1.0f, SmoothRamp(BokehRimStart, BokehRimEnd, radius)) *
                inside;
            const uint8 value = static_cast<uint8>(level * 255.0f + 0.5f);
            out[offset] = value;
            out[offset + 1] = value;
            out[offset + 2] = value;
            out[offset + 3] = 255;
            offset += 4;
        }
    }

    // 밉마다 앞 밉의 texel 넷을 평균한다.
    usize source = 0;
    for (usize side = static_cast<usize>(BuiltinBokehSize) / 2; side > 0; side /= 2) {
        const usize sourceRow = side * 2 * 4;
        const usize target = offset;
        for (usize y = 0; y < side; ++y) {
            for (usize x = 0; x < side; ++x) {
                const usize texel = source + y * 2 * sourceRow + x * 2 * 4;
                for (usize channel = 0; channel < 4; ++channel) {
                    const uint32 sum = static_cast<uint32>(out[texel + channel]) +
                                       out[texel + 4 + channel] + out[texel + sourceRow + channel] +
                                       out[texel + sourceRow + 4 + channel];
                    out[offset] = static_cast<uint8>((sum + 2) / 4);
                    ++offset;
                }
            }
        }

        source = target;
    }

    return true;
}

} // namespace rocks::render
