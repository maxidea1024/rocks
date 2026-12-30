// 볼륨 라이트맵 벽돌 texel 인코딩 시험(Docs/Design/Ignis 9.5·14.6.5절 — UE
// AdaptiveVolumetricLightmap.cpp:877–946): 고정 seed 표본을 부호화하고 StaticLighting 디코딩으로
// 되돌린 값이 양자화 한계(ambient는 R11G11B10 가수, SH는 byte 한 단계 × ambient × 역정규화, 하늘
// 방향은 byte 한 단계, 그림자는 반 단계) 안이고, byte 배치·경계(ambient 0의 나누기 하한, 범위 밖
// 값의 자름, 하늘 alpha 255)가 UE와 같다.
#include <Core/Math/Color.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/RandomStream.h>
#include <IgnisCore/Volume/VolumeLightmapEncode.h>
#include <StaticLighting/Volume/VolumeLightmapDecode.h>
#include <TestSupport/Test.h>

namespace rocks::test::volume_lightmap_encode_tests_file {

namespace {

// 의사 난수 seed와 표본 수다.
constexpr uint64 VolumeEncodeTestSeed = 0x16e5;
constexpr uint32 VolumeEncodeTestSamples = 256;

// byte 하나의 단계와 반 단계다.
constexpr float VolumeByteStep = 1.0f / 255.0f;
constexpr float VolumeHalfByteStep = 0.5f / 255.0f;

// R11G11B10 ambient의 상대 오차 한계다(가장 짧은 10 bit 채널 가수 5 bit — 자름이어도 2^−5).
constexpr float AmbientRelativeError = 1.0f / 32.0f;

// 같은 식을 다른 번역 단위에서 계산한 값의 허용 오차다.
constexpr float VolumeSlack = 1.0e-5f;

// 정규화한 SH 값의 크기 상한이다(±1 자름이 걸리지 않게).
constexpr float MaximumNormalized = 0.9f;

float VolumeChannel(const Vec3& value, uint32 channel) noexcept {
    return channel == 0 ? value.x : (channel == 1 ? value.y : value.z);
}

void SetVolumeChannel(Vec3& value, uint32 channel, float component) noexcept {
    if (channel == 0) {
        value.x = component;
    } else if (channel == 1) {
        value.y = component;
    } else {
        value.z = component;
    }
}

// 양의 ambient와, 정규화 값이 ±MaximumNormalized 안인 SH 계수, 단위 하늘 방향, 그림자 표본이다.
VolumeLightmapSample RandomVolumeSample(RandomStream& random) noexcept {
    VolumeLightmapSample sample;
    sample.shCoefficients[0] =
        Vec3(random.NextFloatInRange(0.01f, 8.0f), random.NextFloatInRange(0.01f, 8.0f),
             random.NextFloatInRange(0.01f, 8.0f));
    for (uint32 coefficient = 1; coefficient < VolumeLightmapShCoefficientCount; ++coefficient) {
        for (uint32 channel = 0; channel < 3; ++channel) {
            const float ambient = VolumeChannel(sample.shCoefficients[0], channel);
            const float normalized = random.NextFloatInRange(-MaximumNormalized, MaximumNormalized);
            SetVolumeChannel(sample.shCoefficients[coefficient], channel,
                             normalized * ambient /
                                 VolumeLightmapShNormalizationScale(coefficient));
        }
    }

    sample.skyBentNormal =
        Vec3(random.NextFloatInRange(-1.0f, 1.0f), random.NextFloatInRange(-1.0f, 1.0f),
             random.NextFloatInRange(-1.0f, 1.0f));
    sample.directionalLightShadowing = random.NextFloatInRange(0.0f, 1.0f);
    return sample;
}

} // namespace

TEST(IgnisCore_EncodeVolumeLightmapTexelRoundTripsThroughDecode) {
    RandomStream random(VolumeEncodeTestSeed);
    for (uint32 sampleIndex = 0; sampleIndex < VolumeEncodeTestSamples; ++sampleIndex) {
        const VolumeLightmapSample sample = RandomVolumeSample(random);
        const VolumeLightmapTexel texel = ignis::EncodeVolumeLightmapTexel(sample);
        const VolumeLightmapSample decoded = DecodeVolumeLightmapTexel(texel);
        CHECK(texel.ambient == Float3Packed::FromVector(sample.shCoefficients[0]));
        for (uint32 channel = 0; channel < 3; ++channel) {
            const float ambient = VolumeChannel(sample.shCoefficients[0], channel);
            const float decodedAmbient = VolumeChannel(decoded.shCoefficients[0], channel);
            CHECK(math::Abs(decodedAmbient - ambient) <= ambient * AmbientRelativeError);
            for (uint32 coefficient = 1; coefficient < VolumeLightmapShCoefficientCount;
                 ++coefficient) {
                // 디코딩 = q × 역정규화 × 디코딩 ambient, 부호화 = n = c × 정규화 / ambient이고
                // |q − n| ≤ 한 단계라 오차 ≤ 역정규화 × (디코딩 ambient × 한 단계 + |n| × ambient
                // 오차)다.
                const float value = VolumeChannel(sample.shCoefficients[coefficient], channel);
                const float denormalization = VolumeLightmapShDenormalizationScale(coefficient);
                const float normalized =
                    value * VolumeLightmapShNormalizationScale(coefficient) / ambient;
                const float bound =
                    denormalization * (decodedAmbient * VolumeByteStep +
                                       math::Abs(normalized) * math::Abs(decodedAmbient - ambient));
                const float actual = VolumeChannel(decoded.shCoefficients[coefficient], channel);
                CHECK(math::Abs(actual - value) <= bound + VolumeSlack * (1.0f + math::Abs(value)));
            }
        }

        CHECK(texel.skyBentNormal.a == 255);
        CHECK(math::Abs(decoded.skyBentNormal.x - sample.skyBentNormal.x) <=
              VolumeByteStep + VolumeSlack);
        CHECK(math::Abs(decoded.skyBentNormal.y - sample.skyBentNormal.y) <=
              VolumeByteStep + VolumeSlack);
        CHECK(math::Abs(decoded.skyBentNormal.z - sample.skyBentNormal.z) <=
              VolumeByteStep + VolumeSlack);
        CHECK(math::Abs(decoded.directionalLightShadowing - sample.directionalLightShadowing) <=
              VolumeHalfByteStep + VolumeSlack);
    }
}

// byte 배치: 채널 c의 계수 1–4는 층 2c, 5–8은 층 2c + 1의 RGBA다(UE SHCoefficients0·1 R/G/B).
TEST(IgnisCore_EncodeVolumeLightmapTexelLayerLayout) {
    VolumeLightmapSample sample;
    sample.shCoefficients[0] = Vec3(1.0f, 1.0f, 1.0f);
    // 계수 k의 채널 c만 양(정규화 값 0.5)이고 나머지는 0이다 — byte 191 하나만 서고 나머지는 128.
    for (uint32 coefficient = 1; coefficient < VolumeLightmapShCoefficientCount; ++coefficient) {
        for (uint32 channel = 0; channel < 3; ++channel) {
            VolumeLightmapSample probe = sample;
            SetVolumeChannel(probe.shCoefficients[coefficient], channel,
                             0.5f / VolumeLightmapShNormalizationScale(coefficient));
            const VolumeLightmapTexel texel = ignis::EncodeVolumeLightmapTexel(probe);
            const uint32 layer = channel * 2 + (coefficient - 1) / 4;
            const uint32 component = (coefficient - 1) % 4;
            for (uint32 index = 0; index < VolumeLightmapShLayerCount; ++index) {
                const Color& value = texel.shCoefficients[index];
                const uint8 bytes[4] = {value.r, value.g, value.b, value.a};
                for (uint32 slot = 0; slot < 4; ++slot) {
                    const bool target = index == layer && slot == component;
                    CHECK(bytes[slot] == (target ? 191 : 128));
                }
            }
        }
    }
}

// ambient 0은 나누기 하한(1e−4)으로 막혀 정규화 값이 ±1로 잘린다. 하늘·그림자 범위 밖도 자른다.
TEST(IgnisCore_EncodeVolumeLightmapTexelClampsOutOfRange) {
    VolumeLightmapSample sample;
    sample.shCoefficients[0] = Vec3(0.0f, 0.0f, 0.0f);
    sample.shCoefficients[1] = Vec3(1.0f, -1.0f, 0.0f);
    sample.skyBentNormal = Vec3(2.0f, -2.0f, 0.0f);
    sample.directionalLightShadowing = 1.5f;
    const VolumeLightmapTexel texel = ignis::EncodeVolumeLightmapTexel(sample);
    CHECK(texel.ambient.bits == 0u);
    CHECK(texel.shCoefficients[0].r == 255);
    CHECK(texel.shCoefficients[2].r == 0);
    CHECK(texel.shCoefficients[4].r == 128);
    CHECK(texel.skyBentNormal == Color(255, 0, 128, 255));
    CHECK(texel.directionalLightShadowing == 255);

    sample.directionalLightShadowing = -0.5f;
    CHECK(ignis::EncodeVolumeLightmapTexel(sample).directionalLightShadowing == 0);
}

} // namespace rocks::test::volume_lightmap_encode_tests_file
