// 라이트맵·정적 그림자·하늘 가림·볼륨 라이트맵 CPU 디코딩 시험(Docs/Design/Ignis 13.2·14.6.5절):
// 고정 seed 의사 난수 texel·상수에서 디코딩 결과가 시험 안에 직접 쓴 UE 셰이더 식
// (LightmapCommon.ush·VolumetricLightmapShared.ush)과 같고, 적재 규칙·쌍 고르기·경계 값이 UE와
// 같다.
#include <Core/Math/Color.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/RandomStream.h>
#include <Platform/PlatformMath.h>
#include <StaticLighting/Lightmap/LightmapDecode.h>
#include <StaticLighting/Volume/VolumeLightmapDecode.h>
#include <TestSupport/Test.h>

namespace rocks::test::lightmap_decode_tests_file {

namespace {

// 의사 난수 seed와 표본 수다.
constexpr uint64 DecodeTestSeed = 0x16a1;
constexpr uint32 DecodeTestSamples = 512;

// 같은 식을 다른 번역 단위에서 계산한 값의 비교 허용 오차(상대)다(FMA 축약 차이까지).
constexpr float DecodeRelativeTolerance = 1.0e-5f;
constexpr float DecodeAbsoluteTolerance = 1.0e-6f;

bool Near(float actual, float expected) noexcept {
    const float bound =
        math::Max(DecodeAbsoluteTolerance, math::Abs(expected) * DecodeRelativeTolerance);
    return math::Abs(actual - expected) <= bound;
}

bool NearVector(const Vec3& actual, const Vec3& expected) noexcept {
    return Near(actual.x, expected.x) && Near(actual.y, expected.y) && Near(actual.z, expected.z);
}

Color RandomColor(RandomStream& random) noexcept {
    return Color(static_cast<uint8>(random.NextUInt32Below(256)),
                 static_cast<uint8>(random.NextUInt32Below(256)),
                 static_cast<uint8>(random.NextUInt32Below(256)),
                 static_cast<uint8>(random.NextUInt32Below(256)));
}

Vec4 RandomVector(RandomStream& random, float minimum, float maximum) noexcept {
    return Vec4(
        random.NextFloatInRange(minimum, maximum), random.NextFloatInRange(minimum, maximum),
        random.NextFloatInRange(minimum, maximum), random.NextFloatInRange(minimum, maximum));
}

Vec3 RandomUnit(RandomStream& random) noexcept {
    for (;;) {
        const Vec3 value(random.NextFloatInRange(-1.0f, 1.0f), random.NextFloatInRange(-1.0f, 1.0f),
                         random.NextFloatInRange(-1.0f, 1.0f));
        const float squared = value.x * value.x + value.y * value.y + value.z * value.z;
        if (squared > 0.01f && squared <= 1.0f) {
            const float inverse = 1.0f / platform::PlatformMath::Sqrt(squared);
            return Vec3(value.x * inverse, value.y * inverse, value.z * inverse);
        }
    }
}

// UE LightmapCommon.ush를 시험 안에 그대로 쓴 기준이다(half4 표본 = byte / 255).
struct ReferenceLighting {
    Vec3 diffuse;
    Vec3 subsurface;
};

float Byte(uint8 value) noexcept {
    return static_cast<float>(value) / 255.0f;
}

ReferenceLighting ReferenceHq(const LightmapDecodeInput& input) noexcept {
    const float t0[4] = {Byte(input.coefficient0.r), Byte(input.coefficient0.g),
                         Byte(input.coefficient0.b), Byte(input.coefficient0.a)};
    const float t1[4] = {Byte(input.coefficient1.r), Byte(input.coefficient1.g),
                         Byte(input.coefficient1.b), Byte(input.coefficient1.a)};
    float logL = t0[3];
    logL += t1[3] * (1.0f / 255) - (0.5f / 255);
    logL = logL * input.scale[0].w + input.add[0].w;
    const float uvw[3] = {t0[0] * t0[0] * input.scale[0].x + input.add[0].x,
                          t0[1] * t0[1] * input.scale[0].y + input.add[0].y,
                          t0[2] * t0[2] * input.scale[0].z + input.add[0].z};
    const float l = platform::PlatformMath::Pow(2.0f, logL) - 0.01858136f;
    const Vec3& n = input.worldNormal;
    float directionality = 0.6f;
    float backface = 0.6f;
    if (input.directional) {
        const float sh[4] = {
            t1[0] * input.scale[1].x + input.add[1].x, t1[1] * input.scale[1].y + input.add[1].y,
            t1[2] * input.scale[1].z + input.add[1].z, t1[3] * input.scale[1].w + input.add[1].w};
        directionality = math::Max(0.0f, sh[0] * n.y + sh[1] * n.z + sh[2] * n.x + sh[3]);
        backface = math::Max(0.0f, sh[0] * -n.y + sh[1] * -n.z + sh[2] * -n.x + sh[3]);
    }

    ReferenceLighting result;
    const float luma = l * directionality;
    result.diffuse = Vec3(luma * uvw[0], luma * uvw[1], luma * uvw[2]);
    if (input.evaluateBackface) {
        result.subsurface =
            Vec3(l * backface * uvw[0], l * backface * uvw[1], l * backface * uvw[2]);
    }

    return result;
}

ReferenceLighting ReferenceLq(const LightmapDecodeInput& input) noexcept {
    const float t0[4] = {Byte(input.coefficient0.r), Byte(input.coefficient0.g),
                         Byte(input.coefficient0.b), Byte(input.coefficient0.a)};
    const float t1[4] = {Byte(input.coefficient1.r), Byte(input.coefficient1.g),
                         Byte(input.coefficient1.b), Byte(input.coefficient1.a)};
    const float logRgb[3] = {t0[0] * input.scale[0].x + input.add[0].x,
                             t0[1] * input.scale[0].y + input.add[0].y,
                             t0[2] * input.scale[0].z + input.add[0].z};
    // 결정 IGD26: Lightmass 인코딩 계수(UE r.LegacyLuminanceFactors = 1과 같은 식).
    const float logL = logRgb[0] * 0.3f + logRgb[1] * 0.59f + logRgb[2] * 0.11f;
    const float l = platform::PlatformMath::Pow(2.0f, logL * 16 - 8) - 0.00390625f;
    const Vec3& n = input.worldNormal;
    float directionality = 0.6f;
    float backface = 0.6f;
    if (input.directional) {
        const float sh[4] = {
            t1[0] * input.scale[1].x + input.add[1].x, t1[1] * input.scale[1].y + input.add[1].y,
            t1[2] * input.scale[1].z + input.add[1].z, t1[3] * input.scale[1].w + input.add[1].w};
        directionality = math::Max(0.0f, sh[0] * n.y + sh[1] * n.z + sh[2] * n.x + sh[3]);
        backface = math::Max(0.0f, sh[0] * -n.y + sh[1] * -n.z + sh[2] * -n.x + sh[3]);
    }

    ReferenceLighting result;
    const float factor = l * directionality / math::Max(0.00001f, logL);
    result.diffuse = Vec3(logRgb[0] * factor, logRgb[1] * factor, logRgb[2] * factor);
    if (input.evaluateBackface) {
        const float backfaceFactor = l * backface / logL;
        result.subsurface = Vec3(logRgb[0] * backfaceFactor, logRgb[1] * backfaceFactor,
                                 logRgb[2] * backfaceFactor);
    }

    return result;
}

LightmapDecodeInput RandomInput(RandomStream& random, bool lowQuality) noexcept {
    LightmapDecodeInput input;
    input.coefficient0 = RandomColor(random);
    input.coefficient1 = RandomColor(random);
    if (lowQuality) {
        // LQ 적재 뒤 상수 범위(scale ≥ 0, add ≥ 0.01)와 방향 상수 항 0.282095다.
        input.scale[0] = RandomVector(random, 0.0f, 1.0f);
        input.add[0] = RandomVector(random, 0.01f, 0.5f);
    } else {
        input.scale[0] = RandomVector(random, 0.0f, 4.0f);
        input.add[0] = RandomVector(random, -0.5f, 2.0f);
        input.scale[0].w = random.NextFloatInRange(0.1f, 16.0f);
        input.add[0].w = random.NextFloatInRange(-6.0f, 2.0f);
    }

    input.scale[1] = RandomVector(random, 0.0f, 2.0f);
    input.add[1] = RandomVector(random, -1.0f, 0.0f);
    input.scale[1].w = 0.0f;
    input.add[1].w = LightmapShConstantTerm;
    input.worldNormal = RandomUnit(random);
    input.directional = random.NextBool();
    input.evaluateBackface = random.NextBool();
    return input;
}

// UE VolumetricLightmapShared.ush 기준이다(계수 0 = ambient, 1–8 = (t × 2 − 1) × ambient ×
// 역정규화).
VolumeLightmapSample ReferenceVolume(const VolumeLightmapTexel& texel) noexcept {
    const float denormalization0[4] = {0.488603f / 0.282095f, 0.488603f / 0.282095f,
                                       0.488603f / 0.282095f, 1.092548f / 0.282095f};
    const float denormalization1[4] = {1.092548f / 0.282095f, 4.0f * 0.315392f / 0.282095f,
                                       1.092548f / 0.282095f, 2.0f * 0.546274f / 0.282095f};
    const Vec3 ambient = texel.ambient.ToVector();
    const float ambients[3] = {ambient.x, ambient.y, ambient.z};
    float coefficients[9][3] = {};
    for (uint32 channel = 0; channel < 3; ++channel) {
        coefficients[0][channel] = ambients[channel];
        const Color& first = texel.shCoefficients[channel * 2];
        const Color& second = texel.shCoefficients[channel * 2 + 1];
        const float v0[4] = {Byte(first.r) * 2 - 1, Byte(first.g) * 2 - 1, Byte(first.b) * 2 - 1,
                             Byte(first.a) * 2 - 1};
        const float v1[4] = {Byte(second.r) * 2 - 1, Byte(second.g) * 2 - 1, Byte(second.b) * 2 - 1,
                             Byte(second.a) * 2 - 1};
        for (uint32 index = 0; index < 4; ++index) {
            coefficients[1 + index][channel] =
                v0[index] * ambients[channel] * denormalization0[index];
            coefficients[5 + index][channel] =
                v1[index] * ambients[channel] * denormalization1[index];
        }
    }

    VolumeLightmapSample sample;
    for (uint32 index = 0; index < 9; ++index) {
        sample.shCoefficients[index] =
            Vec3(coefficients[index][0], coefficients[index][1], coefficients[index][2]);
    }

    sample.skyBentNormal =
        Vec3(Byte(texel.skyBentNormal.r) * 2 - 1, Byte(texel.skyBentNormal.g) * 2 - 1,
             Byte(texel.skyBentNormal.b) * 2 - 1);
    sample.directionalLightShadowing = Byte(texel.directionalLightShadowing);
    return sample;
}

} // namespace

TEST(StaticLighting_DecodeLightmapHqMatchesUeShader) {
    RandomStream random(DecodeTestSeed);
    for (uint32 sample = 0; sample < DecodeTestSamples; ++sample) {
        const LightmapDecodeInput input = RandomInput(random, false);
        const LightmapLighting actual = DecodeLightmapHq(input);
        const ReferenceLighting expected = ReferenceHq(input);
        CHECK(NearVector(actual.diffuse, expected.diffuse));
        CHECK(NearVector(actual.subsurface, expected.subsurface));
    }
}

TEST(StaticLighting_DecodeLightmapLqMatchesUeShader) {
    RandomStream random(DecodeTestSeed + 1);
    for (uint32 sample = 0; sample < DecodeTestSamples; ++sample) {
        const LightmapDecodeInput input = RandomInput(random, true);
        const LightmapLighting actual = DecodeLightmapLq(input);
        const ReferenceLighting expected = ReferenceLq(input);
        CHECK(NearVector(actual.diffuse, expected.diffuse));
        CHECK(NearVector(actual.subsurface, expected.subsurface));
    }
}

// 방향성을 끄면 방향 texel·SH 상수와 무관하게 상수 0.6이고, 뒷면을 끄면 subsurface는 0이다.
TEST(StaticLighting_DecodeLightmapNonDirectionalAndBackface) {
    LightmapDecodeInput input;
    input.coefficient0 = Color(200, 100, 50, 180);
    input.coefficient1 = Color(10, 240, 30, 128);
    input.scale[0] = Vec4(1.0f, 1.0f, 1.0f, 8.0f);
    input.add[0] = Vec4(0.0f, 0.0f, 0.0f, -4.0f);
    input.scale[1] = Vec4(2.0f, 2.0f, 2.0f, 0.0f);
    input.add[1] = Vec4(-1.0f, -1.0f, -1.0f, LightmapShConstantTerm);
    input.directional = false;
    const LightmapLighting first = DecodeLightmapHq(input);
    input.coefficient1 = Color(250, 3, 99, 7);
    const LightmapLighting second = DecodeLightmapHq(input);
    // 잔차(coefficient1.a)만 LogL에 들어간다 — 방향 texel의 rgb는 쓰지 않는다.
    input.coefficient1.a = 128;
    const LightmapLighting third = DecodeLightmapHq(input);
    CHECK(!NearVector(first.diffuse, second.diffuse));
    CHECK(NearVector(first.diffuse, third.diffuse));
    CHECK(first.subsurface == Vec3());

    input.evaluateBackface = true;
    const LightmapLighting backface = DecodeLightmapHq(input);
    // 비방향이면 앞·뒤 방향성이 모두 0.6이라 둘이 같다.
    CHECK(NearVector(backface.subsurface, backface.diffuse));
}

// 적재 규칙(UE LightMap.cpp:3214–3221)은 LQ 색 쌍의 xyz만 고치고 두 번 불러도 같다.
TEST(StaticLighting_NormalizeLightmapScaleAddFollowsUeLoad) {
    SystemAllocator allocator;
    LightmapInstanceEntry entry(allocator);
    for (uint32 index = 0; index < LightmapCoefficientCount; ++index) {
        entry.scaleVectors[index] = Vec4(-1.0f, 0.5f, -0.25f, -2.0f);
        entry.addVectors[index] = Vec4(0.001f, 0.5f, -3.0f, -4.0f);
    }

    NormalizeLightmapScaleAdd(entry);
    CHECK(entry.scaleVectors[LightmapLqCoefficientIndex] == Vec4(0.0f, 0.5f, 0.0f, -2.0f));
    CHECK(entry.addVectors[LightmapLqCoefficientIndex] == Vec4(0.01f, 0.5f, 0.01f, -4.0f));
    const uint32 untouched[] = {0u, 1u, 3u};
    for (uint32 index : untouched) {
        CHECK(entry.scaleVectors[index] == Vec4(-1.0f, 0.5f, -0.25f, -2.0f));
        CHECK(entry.addVectors[index] == Vec4(0.001f, 0.5f, -3.0f, -4.0f));
    }

    NormalizeLightmapScaleAdd(entry);
    CHECK(entry.addVectors[LightmapLqCoefficientIndex] == Vec4(0.01f, 0.5f, 0.01f, -4.0f));

    LightmapDecodeInput input;
    SelectLightmapScaleAdd(entry, LightmapLqCoefficientIndex, input);
    CHECK(input.scale[0] == entry.scaleVectors[2] && input.scale[1] == entry.scaleVectors[3]);
    CHECK(input.add[0] == entry.addVectors[2] && input.add[1] == entry.addVectors[3]);
    SelectLightmapScaleAdd(entry, LightmapHqCoefficientIndex, input);
    CHECK(input.scale[0] == entry.scaleVectors[0] && input.add[1] == entry.addVectors[1]);
    // 쌍 시작이 아닌 번호는 무시한다.
    const Vec4 before = input.scale[0];
    SelectLightmapScaleAdd(entry, 1, input);
    CHECK(input.scale[0] == before);
}

// 정적 그림자: bias = −0.5 × inv + 0.5, saturate, 제곱, 채널 mask(UE GetPrecomputedShadowMasks).
TEST(StaticLighting_DecodeStaticShadow) {
    // 반그림자 폭 0.05(UE 옛 기본 — inv 20)에서 거리 0.5는 경계(인자 0.5 → 0.25)다.
    const Vec4 inverse(20.0f, 20.0f, 1.0f, 20.0f);
    const Vec4 shadow = DecodeStaticShadow(Vec4(0.5f, 1.0f, 0.75f, 0.0f), inverse, 0x0f);
    CHECK(Near(shadow.x, 0.25f));
    CHECK(Near(shadow.y, 1.0f));
    CHECK(Near(shadow.z, 0.75f * 0.75f));
    CHECK(Near(shadow.w, 0.0f));
    // 거리 0.51은 0.5 + 0.2 = 0.7 → 0.49다.
    CHECK(Near(DecodeStaticShadow(Vec4(0.51f, 0.0f, 0.0f, 0.0f), inverse, 0x01).x, 0.49f));
    // mask 밖 채널은 0이고 상위 bit는 보지 않는다.
    const Vec4 masked = DecodeStaticShadow(Vec4(1.0f, 1.0f, 1.0f, 1.0f), inverse, 0xf5);
    CHECK(masked == Vec4(1.0f, 0.0f, 1.0f, 0.0f));
    CHECK(UnormTexel(Color(0, 51, 255, 128)) == Vec4(0.0f, 51.0f / 255.0f, 1.0f, 128.0f / 255.0f));
}

TEST(StaticLighting_DecodeSkyOcclusion) {
    const SkyOcclusionSample sample = DecodeSkyOcclusion(Color(255, 0, 128, 255));
    CHECK(Near(sample.bentNormal.x, 1.0f));
    CHECK(Near(sample.bentNormal.y, -1.0f));
    CHECK(Near(sample.bentNormal.z, 128.0f / 255.0f * 2.0f - 1.0f));
    CHECK(Near(sample.occlusion, 1.0f));
    const SkyOcclusionSample half = DecodeSkyOcclusion(Color(128, 128, 255, 128));
    CHECK(Near(half.occlusion, (128.0f / 255.0f) * (128.0f / 255.0f)));
}

TEST(StaticLighting_DecodeVolumeLightmapTexelMatchesUeShader) {
    RandomStream random(DecodeTestSeed + 2);
    for (uint32 sample = 0; sample < DecodeTestSamples; ++sample) {
        VolumeLightmapTexel texel;
        texel.ambient = Float3Packed::FromVector(Vec3(random.NextFloatInRange(0.0f, 8.0f),
                                                      random.NextFloatInRange(0.0f, 8.0f),
                                                      random.NextFloatInRange(0.0f, 8.0f)));
        for (Color& layer : texel.shCoefficients) {
            layer = RandomColor(random);
        }

        texel.skyBentNormal = RandomColor(random);
        texel.directionalLightShadowing = static_cast<uint8>(random.NextUInt32Below(256));
        const VolumeLightmapSample actual = DecodeVolumeLightmapTexel(texel);
        const VolumeLightmapSample expected = ReferenceVolume(texel);
        for (uint32 index = 0; index < VolumeLightmapShCoefficientCount; ++index) {
            CHECK(NearVector(actual.shCoefficients[index], expected.shCoefficients[index]));
        }

        CHECK(NearVector(actual.skyBentNormal, expected.skyBentNormal));
        CHECK(Near(actual.directionalLightShadowing, expected.directionalLightShadowing));
    }
}

// 정규화·역정규화 배율은 서로 역수이고 계수 0·범위 밖은 1이다.
TEST(StaticLighting_VolumeShNormalizationScalesAreInverse) {
    for (uint32 coefficient = 1; coefficient < VolumeLightmapShCoefficientCount; ++coefficient) {
        CHECK(Near(VolumeLightmapShNormalizationScale(coefficient) *
                       VolumeLightmapShDenormalizationScale(coefficient),
                   1.0f));
    }

    CHECK(Near(VolumeLightmapShNormalizationScale(1), 0.282095f / 0.488603f));
    CHECK(Near(VolumeLightmapShNormalizationScale(6), 0.282095f / (4.0f * 0.315392f)));
    CHECK(Near(VolumeLightmapShNormalizationScale(8), 0.282095f / (2.0f * 0.546274f)));
    CHECK(VolumeLightmapShNormalizationScale(0) == 1.0f);
    CHECK(VolumeLightmapShDenormalizationScale(9) == 1.0f);
}

} // namespace rocks::test::lightmap_decode_tests_file
