// 볼륨 라이트맵 texel 디코딩(Docs/Design/Ignis 14.6.5절 — UE VolumetricLightmapShared.ush).
#include <StaticLighting/Volume/VolumeLightmapDecode.h>

namespace rocks {

namespace {

// SH basis 상수다(UE SHBasisFunction3 — 0.282095·0.488603·1.092548·0.315392·0.546274).
constexpr float VolumeShBand0 = 0.282095f;
constexpr float VolumeShBand1 = 0.488603f;
constexpr float VolumeShBand2Cross = 1.092548f;
constexpr float VolumeShBand2Zonal = 0.315392f;
constexpr float VolumeShBand2Difference = 0.546274f;

// L2 zonal·차 계수의 범위 배율이다(UE 4.0f × 0.315392f, 2.0f × 0.546274f).
constexpr float VolumeShZonalRange = 4.0f;
constexpr float VolumeShDifferenceRange = 2.0f;

// 층 하나의 계수 수(RGBA 채널 넷)다.
constexpr uint32 VolumeShCoefficientsPerLayer = 4;

// 색 채널 하나의 층 수다.
constexpr uint32 VolumeShLayersPerChannel = 2;

// 색 채널 수다.
constexpr uint32 VolumeShColorChannels = 3;

// UNORM 8 bit 표본의 최댓값이다.
constexpr float VolumeUnormMaximum = 255.0f;

// [0, 1] 표본을 [−1, 1]로 되돌리는 배율과 더하는 값이다(× 2 − 1).
constexpr float VolumeSignedUnpackScale = 2.0f;
constexpr float VolumeSignedUnpackOffset = -1.0f;

float VolumeUnorm(uint8 value) noexcept {
    return static_cast<float>(value) / VolumeUnormMaximum;
}

float VolumeSignedUnpack(float value) noexcept {
    return value * VolumeSignedUnpackScale + VolumeSignedUnpackOffset;
}

float VolumeColorChannel(const Vec3& color, uint32 channel) noexcept {
    return channel == 0 ? color.x : (channel == 1 ? color.y : color.z);
}

void VolumeSetColorChannel(Vec3& color, uint32 channel, float value) noexcept {
    if (channel == 0) {
        color.x = value;
    } else if (channel == 1) {
        color.y = value;
    } else {
        color.z = value;
    }
}

} // namespace

float VolumeLightmapShNormalizationScale(uint32 coefficient) noexcept {
    switch (coefficient) {
    case 1:
    case 2:
    case 3:
        return VolumeShBand0 / VolumeShBand1;
    case 4:
    case 5:
    case 7:
        return VolumeShBand0 / VolumeShBand2Cross;
    case 6:
        return VolumeShBand0 / (VolumeShZonalRange * VolumeShBand2Zonal);
    case 8:
        return VolumeShBand0 / (VolumeShDifferenceRange * VolumeShBand2Difference);
    default:
        return 1.0f;
    }
}

float VolumeLightmapShDenormalizationScale(uint32 coefficient) noexcept {
    switch (coefficient) {
    case 1:
    case 2:
    case 3:
        return VolumeShBand1 / VolumeShBand0;
    case 4:
    case 5:
    case 7:
        return VolumeShBand2Cross / VolumeShBand0;
    case 6:
        return VolumeShZonalRange * VolumeShBand2Zonal / VolumeShBand0;
    case 8:
        return VolumeShDifferenceRange * VolumeShBand2Difference / VolumeShBand0;
    default:
        return 1.0f;
    }
}

VolumeLightmapSample DecodeVolumeLightmapTexel(const VolumeLightmapTexel& texel) noexcept {
    VolumeLightmapFilteredTexel filtered;
    filtered.ambient = texel.ambient.ToVector();
    for (uint32 layer = 0; layer < VolumeLightmapShLayerCount; ++layer) {
        const Color& color = texel.shCoefficients[layer];
        filtered.shCoefficients[layer] = Vec4(VolumeUnorm(color.r), VolumeUnorm(color.g),
                                              VolumeUnorm(color.b), VolumeUnorm(color.a));
    }

    filtered.skyBentNormal =
        Vec3(VolumeUnorm(texel.skyBentNormal.r), VolumeUnorm(texel.skyBentNormal.g),
             VolumeUnorm(texel.skyBentNormal.b));
    filtered.directionalLightShadowing = VolumeUnorm(texel.directionalLightShadowing);
    return DecodeVolumeLightmapTexel(filtered);
}

VolumeLightmapSample DecodeVolumeLightmapTexel(const VolumeLightmapFilteredTexel& texel) noexcept {
    VolumeLightmapSample sample;
    const Vec3& ambient = texel.ambient;
    sample.shCoefficients[0] = ambient;
    for (uint32 channel = 0; channel < VolumeShColorChannels; ++channel) {
        const float channelAmbient = VolumeColorChannel(ambient, channel);
        for (uint32 layerIndex = 0; layerIndex < VolumeShLayersPerChannel; ++layerIndex) {
            const Vec4& layer =
                texel.shCoefficients[channel * VolumeShLayersPerChannel + layerIndex];
            const float values[VolumeShCoefficientsPerLayer] = {layer.x, layer.y, layer.z, layer.w};
            for (uint32 component = 0; component < VolumeShCoefficientsPerLayer; ++component) {
                const uint32 coefficient =
                    1 + layerIndex * VolumeShCoefficientsPerLayer + component;
                const float value = VolumeSignedUnpack(values[component]) * channelAmbient *
                                    VolumeLightmapShDenormalizationScale(coefficient);
                VolumeSetColorChannel(sample.shCoefficients[coefficient], channel, value);
            }
        }
    }

    sample.skyBentNormal =
        Vec3(VolumeSignedUnpack(texel.skyBentNormal.x), VolumeSignedUnpack(texel.skyBentNormal.y),
             VolumeSignedUnpack(texel.skyBentNormal.z));
    sample.directionalLightShadowing = texel.directionalLightShadowing;
    return sample;
}

} // namespace rocks
