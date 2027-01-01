// 라이트맵·정적 그림자·하늘 가림 인코딩(Docs/Design/Ignis 9.1·9.3·9.4·14.6.5절 — UE Lightmass
// LightingSystem.cpp·LightmapData.cpp).
#include <Core/Math/MathUtility.h>
#include <DeterministicMath/DeterministicMath.h>
#include <IgnisCore/Lightmap/LightmapEncode.h>
#include <IgnisCore/Lightmap/LightmapQuantizer.h>
#include <Platform/PlatformMath.h>

namespace rocks::ignis {

namespace {

// UE PI(3.1415926535897932f)다.
constexpr float LightmapEncodePi = 3.1415926535897932f;

// SHCorrection·DirLuma[0]·L의 0 방지 하한이다(UE 0.0001f·1e-4f).
constexpr float LightmapEncodeMinimum = 0.0001f;

// 방향 계수를 상수 항 0.282095 기준으로 맞추는 배율이다(UE 0.325735f).
constexpr float LightmapDirectionScale = 0.325735f;

// 양자화 범위 최소·최대의 처음 값이다(UE 10000.0f·−10000.0f).
constexpr float LightmapRangeStart = 10000.0f;

// 범위 폭의 0 방지 하한이다(UE DELTA = 0.00001f).
constexpr float LightmapRangeDelta = 0.00001f;

// 어두운 texel의 방향성을 약하게 하는 배율이다(UE Clamp(L × 100, 0, 1)).
constexpr float LightmapDampenScale = 100.0f;

// LQ add의 하한이다(UE 1e-2f — 셰이더 0 나누기 방지).
constexpr float LightmapLqMinimumAdd = 0.01f;

// LogL의 지수 절반 배율이다(UE −0.5f × LogScale, LogL / SimpleLogScale + 0.5f).
constexpr float LightmapHalf = 0.5f;

// byte 최댓값과 반올림 더하기다.
constexpr float LightmapByteMaximum = 255.0f;
constexpr uint8 LightmapFullByte = 255;

// 하늘 bent normal의 safe normal 하한이다(UE GetSafeNormal SMALL_NUMBER — 제곱 길이 1e-8).
constexpr float LightmapSafeNormalSquaredMinimum = 1.e-8f;

// 색 채널 수다.
constexpr uint32 LightmapColorChannels = 3;

struct LightmapLuvw {
    float l;
    float uvw[LightmapColorChannels];
};

float LightmapChannel(const Vec3& value, uint32 channel) noexcept {
    return channel == 0 ? value.x : (channel == 1 ? value.y : value.z);
}

float LightmapVectorChannel(const Vec4& value, uint32 channel) noexcept {
    switch (channel) {
    case 0:
        return value.x;
    case 1:
        return value.y;
    case 2:
        return value.z;
    default:
        return value.w;
    }
}

void LightmapSetVectorChannel(Vec4& value, uint32 channel, float component) noexcept {
    switch (channel) {
    case 0:
        value.x = component;
        break;
    case 1:
        value.y = component;
        break;
    case 2:
        value.z = component;
        break;
    default:
        value.w = component;
        break;
    }
}

// UE RoundToInt(x × 255)를 [0, 255]로 자른 값이다(RoundToInt = floor(x + 0.5)). NaN은 0이다.
uint8 LightmapRoundByte(float value) noexcept {
    const float rounded = platform::PlatformMath::Floor(value * LightmapByteMaximum + LightmapHalf);
    if (!(rounded >= 0.0f)) {
        return 0;
    }

    return rounded >= LightmapByteMaximum ? LightmapFullByte : static_cast<uint8>(rounded);
}

// UE GetLUVW다(음수 채널은 0, L < 1e−4면 UVW = 1).
LightmapLuvw LightmapGetLuvw(const Vec3& rgb) noexcept {
    const float red = math::Max(0.0f, rgb.x);
    const float green = math::Max(0.0f, rgb.y);
    const float blue = math::Max(0.0f, rgb.z);

    LightmapLuvw result;
    result.l =
        LightmapLuminanceRed * red + LightmapLuminanceGreen * green + LightmapLuminanceBlue * blue;
    if (result.l < LightmapEncodeMinimum) {
        result.uvw[0] = 1.0f;
        result.uvw[1] = 1.0f;
        result.uvw[2] = 1.0f;
    } else {
        result.uvw[0] = red / result.l;
        result.uvw[1] = green / result.l;
        result.uvw[2] = blue / result.l;
    }

    return result;
}

// 결과가 굽기 checksum에 들어가므로 모든 기계에서 같은 bit를 내는 식을 쓴다(Docs/Design/Ignis
// 14.15.3절). 제곱근은 IEEE가 정확한 반올림을 정하므로 그대로 쓴다.
float LightmapLog2(float value) noexcept {
    return static_cast<float>(deterministic::Log2(static_cast<double>(value)));
}

float LightmapBlackPoint(float logScale) noexcept {
    return static_cast<float>(deterministic::Exp2(static_cast<double>(-LightmapHalf * logScale)));
}

// HQ·LQ LogL이다(UE log2(L + 2^−5.75), log2(L + 2^−8) / 16 + 0.5).
float LightmapHqLogL(float luminance) noexcept {
    const float blackPoint = LightmapBlackPoint(LightmapHqLogScale);
    return LightmapLog2(luminance + blackPoint);
}

float LightmapLqLogL(float luminance) noexcept {
    const float blackPoint = LightmapBlackPoint(LightmapLqLogScale);
    return LightmapLog2(luminance + blackPoint) / LightmapLqLogScale + LightmapHalf;
}

// UE ConvertToLightSampleHelper다(계수 둘 — 색, 방향).
void LightmapConvertPair(const GatheredLightmapSample& gathered, Vec3& color,
                         Vec3& direction) noexcept {
    const float correction = 1.0f / math::Max(LightmapEncodeMinimum, gathered.shCorrection);
    float dirLuma[GatheredLightmapShCoefficientCount] = {};
    for (uint32 index = 0; index < GatheredLightmapShCoefficientCount; ++index) {
        dirLuma[index] = LightmapLuminanceRed * gathered.sh[index].x;
        dirLuma[index] += LightmapLuminanceGreen * gathered.sh[index].y;
        dirLuma[index] += LightmapLuminanceBlue * gathered.sh[index].z;
        dirLuma[index] *= correction / LightmapEncodePi;
    }

    const float dirScale = 1.0f / math::Max(LightmapEncodeMinimum, dirLuma[0]);
    const float colorScale = dirLuma[0];
    color = Vec3(colorScale * gathered.incidentLighting.x, colorScale * gathered.incidentLighting.y,
                 colorScale * gathered.incidentLighting.z);
    direction = Vec3(-LightmapDirectionScale * dirLuma[1] * dirScale,
                     LightmapDirectionScale * dirLuma[2] * dirScale,
                     -LightmapDirectionScale * dirLuma[3] * dirScale);
}

void LightmapIncludeTexel(const LightmapTexelValue& texel, LightmapTexelRange& range) noexcept {
    const auto include = [&](uint32 coefficient, uint32 channel, float value) noexcept {
        range.minimum[coefficient][channel] = math::Min(range.minimum[coefficient][channel], value);
        range.maximum[coefficient][channel] = math::Max(range.maximum[coefficient][channel], value);
    };

    const LightmapLuvw hq = LightmapGetLuvw(texel.coefficients[LightmapHqCoefficientIndex]);
    const float hqLogL = LightmapHqLogL(hq.l);
    for (uint32 channel = 0; channel < LightmapColorChannels; ++channel) {
        include(LightmapHqCoefficientIndex, channel, hq.uvw[channel]);
    }

    include(LightmapHqCoefficientIndex, LightmapColorChannels, hqLogL);
    const float hqDampen = math::Clamp(hq.l * LightmapDampenScale, 0.0f, 1.0f);
    for (uint32 channel = 0; channel < LightmapColorChannels; ++channel) {
        include(LightmapHqCoefficientIndex + 1, channel,
                hqDampen *
                    LightmapChannel(texel.coefficients[LightmapHqCoefficientIndex + 1], channel));
    }

    const LightmapLuvw lq = LightmapGetLuvw(texel.coefficients[LightmapLqCoefficientIndex]);
    const float lqLogL = LightmapLqLogL(lq.l);
    for (uint32 channel = 0; channel < LightmapColorChannels; ++channel) {
        include(LightmapLqCoefficientIndex, channel, lqLogL * lq.uvw[channel]);
    }

    const float lqDampen = math::Clamp(lq.l * LightmapDampenScale, 0.0f, 1.0f);
    for (uint32 channel = 0; channel < LightmapColorChannels; ++channel) {
        include(LightmapLqCoefficientIndex + 1, channel,
                lqDampen *
                    LightmapChannel(texel.coefficients[LightmapLqCoefficientIndex + 1], channel));
    }
}

QuantizedLightmapTexel LightmapQuantizeTexel(const LightmapTexelValue& texel,
                                             const Vec4 (&multiply)[LightmapCoefficientCount],
                                             const Vec4 (&add)[LightmapCoefficientCount]) noexcept {
    QuantizedLightmapTexel result;
    result.coverage = texel.mapped ? LightmapFullByte : 0;
    result.skyOcclusion = EncodeSkyOcclusion(texel.skyOcclusion);
    result.aoMaterialMask = LightmapRoundByte(platform::PlatformMath::Sqrt(texel.aoMaterialMask));

    const LightmapLuvw hq = LightmapGetLuvw(texel.coefficients[LightmapHqCoefficientIndex]);
    const Vec4& hqMultiply = multiply[LightmapHqCoefficientIndex];
    const Vec4& hqAdd = add[LightmapHqCoefficientIndex];
    const float u = hq.uvw[0] * hqMultiply.x + hqAdd.x;
    const float v = hq.uvw[1] * hqMultiply.y + hqAdd.y;
    const float w = hq.uvw[2] * hqMultiply.z + hqAdd.z;
    const float logL = LightmapHqLogL(hq.l) * hqMultiply.w + hqAdd.w;
    const float residual =
        logL * LightmapByteMaximum -
        platform::PlatformMath::Floor(logL * LightmapByteMaximum + LightmapHalf) + LightmapHalf;
    result.coefficients[LightmapHqCoefficientIndex] =
        Color(LightmapRoundByte(platform::PlatformMath::Sqrt(u)),
              LightmapRoundByte(platform::PlatformMath::Sqrt(v)),
              LightmapRoundByte(platform::PlatformMath::Sqrt(w)), LightmapRoundByte(logL));

    const Vec3& hqDirection = texel.coefficients[LightmapHqCoefficientIndex + 1];
    const Vec4& hqDirectionMultiply = multiply[LightmapHqCoefficientIndex + 1];
    const Vec4& hqDirectionAdd = add[LightmapHqCoefficientIndex + 1];
    result.coefficients[LightmapHqCoefficientIndex + 1] =
        Color(LightmapRoundByte(hqDirection.x * hqDirectionMultiply.x + hqDirectionAdd.x),
              LightmapRoundByte(hqDirection.y * hqDirectionMultiply.y + hqDirectionAdd.y),
              LightmapRoundByte(hqDirection.z * hqDirectionMultiply.z + hqDirectionAdd.z),
              LightmapRoundByte(residual));

    const LightmapLuvw lq = LightmapGetLuvw(texel.coefficients[LightmapLqCoefficientIndex]);
    const float lqLogL = LightmapLqLogL(lq.l);
    const Vec4& lqMultiply = multiply[LightmapLqCoefficientIndex];
    const Vec4& lqAdd = add[LightmapLqCoefficientIndex];
    result.coefficients[LightmapLqCoefficientIndex] =
        Color(LightmapRoundByte(lqLogL * lq.uvw[0] * lqMultiply.x + lqAdd.x),
              LightmapRoundByte(lqLogL * lq.uvw[1] * lqMultiply.y + lqAdd.y),
              LightmapRoundByte(lqLogL * lq.uvw[2] * lqMultiply.z + lqAdd.z), LightmapFullByte);

    const Vec3& lqDirection = texel.coefficients[LightmapLqCoefficientIndex + 1];
    const Vec4& lqDirectionMultiply = multiply[LightmapLqCoefficientIndex + 1];
    const Vec4& lqDirectionAdd = add[LightmapLqCoefficientIndex + 1];
    result.coefficients[LightmapLqCoefficientIndex + 1] =
        Color(LightmapRoundByte(lqDirection.x * lqDirectionMultiply.x + lqDirectionAdd.x),
              LightmapRoundByte(lqDirection.y * lqDirectionMultiply.y + lqDirectionAdd.y),
              LightmapRoundByte(lqDirection.z * lqDirectionMultiply.z + lqDirectionAdd.z),
              LightmapFullByte);
    return result;
}

} // namespace

LightmapTexelValue ConvertLightmapTexel(const LightmapTexelInput& input) noexcept {
    LightmapTexelValue result;
    LightmapConvertPair(input.highQuality, result.coefficients[LightmapHqCoefficientIndex],
                        result.coefficients[LightmapHqCoefficientIndex + 1]);
    LightmapConvertPair(input.lowQuality, result.coefficients[LightmapLqCoefficientIndex],
                        result.coefficients[LightmapLqCoefficientIndex + 1]);
    result.skyOcclusion = input.skyOcclusion;
    result.aoMaterialMask = input.aoMaterialMask;
    result.mapped = input.mapped;
    return result;
}

LightmapTexelRange::LightmapTexelRange() noexcept {
    for (uint32 coefficient = 0; coefficient < LightmapCoefficientCount; ++coefficient) {
        for (uint32 channel = 0; channel < LightmapCoefficientCount; ++channel) {
            minimum[coefficient][channel] = LightmapRangeStart;
            maximum[coefficient][channel] = -LightmapRangeStart;
        }
    }
}

void LightmapTexelRange::Include(const LightmapTexelValue& texel) noexcept {
    if (texel.mapped) {
        LightmapIncludeTexel(texel, *this);
    }
}

void LightmapTexelRange::Merge(const LightmapTexelRange& other) noexcept {
    for (uint32 coefficient = 0; coefficient < LightmapCoefficientCount; ++coefficient) {
        for (uint32 channel = 0; channel < LightmapCoefficientCount; ++channel) {
            minimum[coefficient][channel] =
                math::Min(minimum[coefficient][channel], other.minimum[coefficient][channel]);
            maximum[coefficient][channel] =
                math::Max(maximum[coefficient][channel], other.maximum[coefficient][channel]);
        }
    }
}

LightmapQuantizer::LightmapQuantizer(const LightmapTexelRange& range) noexcept {
    for (uint32 coefficient = 0; coefficient < LightmapCoefficientCount; ++coefficient) {
        for (uint32 channel = 0; channel < LightmapCoefficientCount; ++channel) {
            float minimum = range.minimum[coefficient][channel];
            float maximum = range.maximum[coefficient][channel];
            if (minimum > maximum) {
                minimum = 0.0f;
                maximum = 0.0f;
            }

            const float width = math::Max(maximum - minimum, LightmapRangeDelta);
            const float scale = 1.0f / width;
            const float offset = -minimum / width;
            LightmapSetVectorChannel(multiply_[coefficient], channel, scale);
            LightmapSetVectorChannel(add_[coefficient], channel, offset);
            LightmapSetVectorChannel(restore_.scaleVectors[coefficient], channel, 1.0f / scale);
            LightmapSetVectorChannel(restore_.addVectors[coefficient], channel, -offset / scale);
        }
    }

    for (uint32 channel = 0; channel < LightmapColorChannels; ++channel) {
        Vec4& lqAdd = restore_.addVectors[LightmapLqCoefficientIndex];
        LightmapSetVectorChannel(
            lqAdd, channel, math::Max(LightmapVectorChannel(lqAdd, channel), LightmapLqMinimumAdd));
    }

    restore_.scaleVectors[LightmapHqCoefficientIndex + 1].w = 0.0f;
    restore_.addVectors[LightmapHqCoefficientIndex + 1].w = LightmapShConstantTerm;
    restore_.scaleVectors[LightmapLqCoefficientIndex + 1].w = 0.0f;
    restore_.addVectors[LightmapLqCoefficientIndex + 1].w = LightmapShConstantTerm;
}

QuantizedLightmapTexel LightmapQuantizer::Quantize(const LightmapTexelValue& texel) const noexcept {
    return LightmapQuantizeTexel(texel, multiply_, add_);
}

Result<void> QuantizeLightmap(Span<const LightmapTexelValue> texels,
                              Span<QuantizedLightmapTexel> out,
                              LightmapQuantization& range) noexcept {
    if (out.Size() != texels.Size()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    LightmapTexelRange bounds;
    for (const LightmapTexelValue& texel : texels) {
        bounds.Include(texel);
    }

    const LightmapQuantizer quantizer(bounds);
    for (usize index = 0; index < texels.Size(); ++index) {
        out[index] = quantizer.Quantize(texels[index]);
    }

    range = quantizer.Restore();
    return Result<void>::Success();
}

LightmapPreviewTexel EncodeLightmapPreviewTexel(const LightmapTexelValue& texel) noexcept {
    const LightmapLuvw hq = LightmapGetLuvw(texel.coefficients[LightmapHqCoefficientIndex]);
    const Vec3& direction = texel.coefficients[LightmapHqCoefficientIndex + 1];
    LightmapPreviewTexel result;
    result.color =
        Vec4(platform::PlatformMath::Sqrt(hq.uvw[0]), platform::PlatformMath::Sqrt(hq.uvw[1]),
             platform::PlatformMath::Sqrt(hq.uvw[2]), LightmapHqLogL(hq.l));
    // 셰이더는 (w − 0.5) ÷ 255를 LogL에 더한다.
    result.direction = Vec4(direction.x, direction.y, direction.z, LightmapHalf);
    return result;
}

LightmapQuantization LightmapPreviewQuantization() noexcept {
    LightmapQuantization result;
    result.scaleVectors[LightmapHqCoefficientIndex] = Vec4(1.0f, 1.0f, 1.0f, 1.0f);
    result.scaleVectors[LightmapHqCoefficientIndex + 1] = Vec4(1.0f, 1.0f, 1.0f, 0.0f);
    result.addVectors[LightmapHqCoefficientIndex + 1] =
        Vec4(0.0f, 0.0f, 0.0f, LightmapShConstantTerm);
    return result;
}

uint8 QuantizeStaticShadow(float normalized) noexcept {
    const float truncated = platform::PlatformMath::Trunc(normalized * LightmapByteMaximum);
    if (!(truncated >= 0.0f)) {
        return 0;
    }

    return truncated >= LightmapByteMaximum ? LightmapFullByte : static_cast<uint8>(truncated);
}

Color EncodeSkyOcclusion(const Vec3& skyOcclusion) noexcept {
    const float squared = skyOcclusion.x * skyOcclusion.x + skyOcclusion.y * skyOcclusion.y +
                          skyOcclusion.z * skyOcclusion.z;
    const float length = platform::PlatformMath::Sqrt(squared);
    Vec3 direction;
    if (squared == 1.0f) {
        direction = skyOcclusion;
    } else if (squared >= LightmapSafeNormalSquaredMinimum) {
        const float inverse = 1.0f / length;
        direction =
            Vec3(skyOcclusion.x * inverse, skyOcclusion.y * inverse, skyOcclusion.z * inverse);
    }

    return Color(LightmapRoundByte(direction.x * LightmapHalf + LightmapHalf),
                 LightmapRoundByte(direction.y * LightmapHalf + LightmapHalf),
                 LightmapRoundByte(direction.z * LightmapHalf + LightmapHalf),
                 LightmapRoundByte(platform::PlatformMath::Sqrt(length)));
}

} // namespace rocks::ignis
