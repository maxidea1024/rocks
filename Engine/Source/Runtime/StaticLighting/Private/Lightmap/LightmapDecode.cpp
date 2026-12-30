// 라이트맵·정적 그림자·하늘 가림 CPU 디코딩(Docs/Design/Ignis 14.6.5절 — UE LightmapCommon.ush).
#include <Core/Math/MathUtility.h>
#include <Platform/PlatformMath.h>
#include <StaticLighting/Lightmap/LightmapDecode.h>

namespace rocks {

namespace {

// UNORM 8 bit 표본의 최댓값이다.
constexpr float LightmapUnormMaximum = 255.0f;

// HQ LogL 잔차 되돌리기다(UE LogL += t1.w × (1 / 255) − (0.5 / 255)).
constexpr float LightmapResidualHalfStep = 0.5f;

// LQ LogL → L의 지수 bias다(UE exp2(LogL × 16 − 8) — 8 = 16 / 2).
constexpr float LightmapLqExponentBias = 8.0f;

// LQ 색 나누기의 0 방지 하한이다(UE max(0.00001f, LogL)).
constexpr float LightmapLqMinimumLogL = 0.00001f;

// LQ 적재 규칙의 add 하한이다(UE LightMap.cpp:3219 — 0.01).
constexpr float LightmapLqMinimumAdd = 0.01f;

// 정적 그림자 거리 bias의 배율과 더하는 값이다(UE −.5f × inv + .5f).
constexpr float StaticShadowBiasScale = -0.5f;
constexpr float StaticShadowBiasOffset = 0.5f;

// [0, 1] 표본을 [−1, 1]로 되돌리는 배율과 더하는 값이다(× 2 − 1).
constexpr float SignedUnpackScale = 2.0f;
constexpr float SignedUnpackOffset = -1.0f;

float LightmapExp2(float value) noexcept {
    return platform::PlatformMath::Pow(2.0f, value);
}

Vec4 LightmapMultiplyAdd(const Vec4& value, const Vec4& scale, const Vec4& add) noexcept {
    return Vec4(value.x * scale.x + add.x, value.y * scale.y + add.y, value.z * scale.z + add.z,
                value.w * scale.w + add.w);
}

// max(0, dot(SH, (N.yzx, 1)))다(UE Directionality).
float LightmapDirectionality(const Vec4& sh, const Vec3& normal) noexcept {
    const float dot = sh.x * normal.y + sh.y * normal.z + sh.z * normal.x + sh.w;
    return math::Max(0.0f, dot);
}

float LightmapLegacyLuminance(float red, float green, float blue) noexcept {
    return red * LightmapLuminanceRed + green * LightmapLuminanceGreen +
           blue * LightmapLuminanceBlue;
}

} // namespace

Vec4 UnormTexel(Color texel) noexcept {
    return Vec4(static_cast<float>(texel.r) / LightmapUnormMaximum,
                static_cast<float>(texel.g) / LightmapUnormMaximum,
                static_cast<float>(texel.b) / LightmapUnormMaximum,
                static_cast<float>(texel.a) / LightmapUnormMaximum);
}

void NormalizeLightmapScaleAdd(LightmapInstanceEntry& entry) noexcept {
    Vec4& scale = entry.scaleVectors[LightmapLqCoefficientIndex];
    Vec4& add = entry.addVectors[LightmapLqCoefficientIndex];
    scale.x = math::Max(0.0f, scale.x);
    scale.y = math::Max(0.0f, scale.y);
    scale.z = math::Max(0.0f, scale.z);
    add.x = math::Max(LightmapLqMinimumAdd, add.x);
    add.y = math::Max(LightmapLqMinimumAdd, add.y);
    add.z = math::Max(LightmapLqMinimumAdd, add.z);
}

void SelectLightmapScaleAdd(const LightmapInstanceEntry& entry, uint32 firstCoefficient,
                            LightmapDecodeInput& input) noexcept {
    if (firstCoefficient != LightmapHqCoefficientIndex &&
        firstCoefficient != LightmapLqCoefficientIndex) {
        return;
    }

    for (uint32 index = 0; index < LightmapCoefficientPairSize; ++index) {
        input.scale[index] = entry.scaleVectors[firstCoefficient + index];
        input.add[index] = entry.addVectors[firstCoefficient + index];
    }
}

LightmapLighting DecodeLightmapHq(const LightmapDecodeInput& input) noexcept {
    const Vec4 lightmap0 = UnormTexel(input.coefficient0);
    const Vec4 lightmap1 = UnormTexel(input.coefficient1);

    float logL = lightmap0.w;
    logL += lightmap1.w * (1.0f / LightmapUnormMaximum) -
            (LightmapResidualHalfStep / LightmapUnormMaximum);
    logL = logL * input.scale[0].w + input.add[0].w;

    const Vec3 uvw(lightmap0.x * lightmap0.x * input.scale[0].x + input.add[0].x,
                   lightmap0.y * lightmap0.y * input.scale[0].y + input.add[0].y,
                   lightmap0.z * lightmap0.z * input.scale[0].z + input.add[0].z);
    const float luminance = LightmapExp2(logL) - LightmapHqLogBlackPoint;

    LightmapLighting result;
    float directionality = LightmapNonDirectionalFactor;
    float backfaceDirectionality = LightmapNonDirectionalFactor;
    if (input.directional) {
        const Vec4 sh = LightmapMultiplyAdd(lightmap1, input.scale[1], input.add[1]);
        directionality = LightmapDirectionality(sh, input.worldNormal);
        backfaceDirectionality = LightmapDirectionality(sh, -input.worldNormal);
    }

    if (input.evaluateBackface) {
        result.subsurface = uvw * (luminance * backfaceDirectionality);
    }

    result.diffuse = uvw * (luminance * directionality);
    return result;
}

LightmapLighting DecodeLightmapLq(const LightmapDecodeInput& input) noexcept {
    const Vec4 lightmap0 = UnormTexel(input.coefficient0);
    const Vec4 lightmap1 = UnormTexel(input.coefficient1);

    const Vec3 logRgb(lightmap0.x * input.scale[0].x + input.add[0].x,
                      lightmap0.y * input.scale[0].y + input.add[0].y,
                      lightmap0.z * input.scale[0].z + input.add[0].z);
    const float logL = LightmapLegacyLuminance(logRgb.x, logRgb.y, logRgb.z);
    const float luminance =
        LightmapExp2(logL * LightmapLqLogScale - LightmapLqExponentBias) - LightmapLqLogBlackPoint;

    LightmapLighting result;
    float directionality = LightmapNonDirectionalFactor;
    float backfaceDirectionality = LightmapNonDirectionalFactor;
    if (input.directional) {
        const Vec4 sh = LightmapMultiplyAdd(lightmap1, input.scale[1], input.add[1]);
        directionality = LightmapDirectionality(sh, input.worldNormal);
        backfaceDirectionality = LightmapDirectionality(sh, -input.worldNormal);
    }

    if (input.evaluateBackface) {
        // UE는 뒷면 쪽만 LogL 하한 없이 나눈다(LightmapCommon.ush:110·120).
        result.subsurface = logRgb * (luminance * backfaceDirectionality / logL);
    }

    result.diffuse = logRgb * (luminance * directionality / math::Max(LightmapLqMinimumLogL, logL));
    return result;
}

Vec4 DecodeStaticShadow(const Vec4& sampledDistance, const Vec4& invUniformPenumbraSize,
                        uint8 channelMask) noexcept {
    const float distances[StaticShadowChannelCount] = {sampledDistance.x, sampledDistance.y,
                                                       sampledDistance.z, sampledDistance.w};
    const float inverses[StaticShadowChannelCount] = {
        invUniformPenumbraSize.x, invUniformPenumbraSize.y, invUniformPenumbraSize.z,
        invUniformPenumbraSize.w};
    float factors[StaticShadowChannelCount] = {};
    for (uint32 channel = 0; channel < StaticShadowChannelCount; ++channel) {
        const float bias = StaticShadowBiasScale * inverses[channel] + StaticShadowBiasOffset;
        const float factor = math::Clamp(distances[channel] * inverses[channel] + bias, 0.0f, 1.0f);
        const float mask = (channelMask & (1u << channel)) != 0 ? 1.0f : 0.0f;
        factors[channel] = mask * factor * factor;
    }

    return Vec4(factors[0], factors[1], factors[2], factors[3]);
}

SkyOcclusionSample DecodeSkyOcclusion(Color texel) noexcept {
    const Vec4 value = UnormTexel(texel);
    SkyOcclusionSample result;
    result.bentNormal = Vec3(value.x * SignedUnpackScale + SignedUnpackOffset,
                             value.y * SignedUnpackScale + SignedUnpackOffset,
                             value.z * SignedUnpackScale + SignedUnpackOffset);
    result.occlusion = value.w * value.w;
    return result;
}

} // namespace rocks
