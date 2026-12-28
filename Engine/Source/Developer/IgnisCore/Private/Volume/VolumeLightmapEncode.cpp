// 볼륨 라이트맵 벽돌 texel 인코딩(Docs/Design/Ignis 9.5·14.6.5절 — UE
// AdaptiveVolumetricLightmap.cpp:877–946).
#include <Core/Math/MathUtility.h>
#include <IgnisCore/Volume/VolumeLightmapEncode.h>
#include <Platform/PlatformMath.h>
#include <StaticLighting/Volume/VolumeLightmapDecode.h>

namespace rocks::ignis {

namespace {

// ambient 나누기의 0 방지 하한이다(UE .0001f).
constexpr float VolumeEncodeMinimumAmbient = 0.0001f;

// [−1, 1] 값을 [0, 1]로 옮기는 배율·더하기다(UE × .5f + .5f).
constexpr float VolumeEncodeHalf = 0.5f;

// byte 최댓값이다.
constexpr float VolumeEncodeByteMaximum = 255.0f;
constexpr uint8 VolumeEncodeFullByte = 255;

// 층 하나의 계수 수, 색 채널 하나의 층 수, 색 채널 수다.
constexpr uint32 VolumeEncodeCoefficientsPerLayer = 4;
constexpr uint32 VolumeEncodeLayersPerChannel = 2;
constexpr uint32 VolumeEncodeColorChannels = 3;

// UE FLinearColor::QuantizeRound의 채널 하나다((uint8)(0.5 + Clamp01NansTo0(v) × 255)).
uint8 VolumeQuantizeRound(float value) noexcept {
    const float clamped = value > 0.0f ? (value < 1.0f ? value : 1.0f) : 0.0f;
    return static_cast<uint8>(VolumeEncodeHalf + clamped * VolumeEncodeByteMaximum);
}

float VolumeEncodeChannel(const Vec3& value, uint32 channel) noexcept {
    return channel == 0 ? value.x : (channel == 1 ? value.y : value.z);
}

// UE RoundToInt(x × 255)를 [0, 255]로 자른 값이다(NaN은 0).
uint8 VolumeRoundByte(float value) noexcept {
    const float rounded =
        platform::PlatformMath::Floor(value * VolumeEncodeByteMaximum + VolumeEncodeHalf);
    if (!(rounded >= 0.0f)) {
        return 0;
    }

    return rounded >= VolumeEncodeByteMaximum ? VolumeEncodeFullByte : static_cast<uint8>(rounded);
}

} // namespace

VolumeLightmapTexel EncodeVolumeLightmapTexel(const VolumeLightmapSample& sample) noexcept {
    VolumeLightmapTexel texel;
    texel.ambient = Float3Packed::FromVector(sample.shCoefficients[0]);
    for (uint32 channel = 0; channel < VolumeEncodeColorChannels; ++channel) {
        const float invAmbient =
            1.0f / math::Max(VolumeEncodeChannel(sample.shCoefficients[0], channel),
                             VolumeEncodeMinimumAmbient);
        for (uint32 layerIndex = 0; layerIndex < VolumeEncodeLayersPerChannel; ++layerIndex) {
            uint8 values[VolumeEncodeCoefficientsPerLayer] = {};
            for (uint32 component = 0; component < VolumeEncodeCoefficientsPerLayer; ++component) {
                const uint32 coefficient =
                    1 + layerIndex * VolumeEncodeCoefficientsPerLayer + component;
                const float normalized =
                    VolumeEncodeChannel(sample.shCoefficients[coefficient], channel) *
                    VolumeLightmapShNormalizationScale(coefficient) * invAmbient;
                values[component] =
                    VolumeQuantizeRound(normalized * VolumeEncodeHalf + VolumeEncodeHalf);
            }

            texel.shCoefficients[channel * VolumeEncodeLayersPerChannel + layerIndex] =
                Color(values[0], values[1], values[2], values[3]);
        }
    }

    // UE FLinearColor(FVector3f)는 A = 1이라 alpha는 늘 255다.
    texel.skyBentNormal =
        Color(VolumeQuantizeRound(sample.skyBentNormal.x * VolumeEncodeHalf + VolumeEncodeHalf),
              VolumeQuantizeRound(sample.skyBentNormal.y * VolumeEncodeHalf + VolumeEncodeHalf),
              VolumeQuantizeRound(sample.skyBentNormal.z * VolumeEncodeHalf + VolumeEncodeHalf),
              VolumeEncodeFullByte);
    texel.directionalLightShadowing = VolumeRoundByte(sample.directionalLightShadowing);
    return texel;
}

VolumeLightmapTexel QuantizeVolumeLightmapTexel(const VolumeLightmapFilteredTexel& texel) noexcept {
    VolumeLightmapTexel out;
    out.ambient = Float3Packed::FromVector(texel.ambient);
    for (uint32 layer = 0; layer < VolumeLightmapShLayerCount; ++layer) {
        const Vec4& value = texel.shCoefficients[layer];
        out.shCoefficients[layer] =
            Color(VolumeQuantizeRound(value.x), VolumeQuantizeRound(value.y),
                  VolumeQuantizeRound(value.z), VolumeQuantizeRound(value.w));
    }

    out.skyBentNormal = Color(VolumeQuantizeRound(texel.skyBentNormal.x),
                              VolumeQuantizeRound(texel.skyBentNormal.y),
                              VolumeQuantizeRound(texel.skyBentNormal.z), VolumeEncodeFullByte);
    out.directionalLightShadowing = VolumeRoundByte(texel.directionalLightShadowing);
    return out;
}

} // namespace rocks::ignis
