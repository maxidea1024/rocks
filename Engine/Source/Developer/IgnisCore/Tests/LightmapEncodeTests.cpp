// 라이트맵 출력 인코딩 시험(Docs/Design/Ignis 9.1·9.3·9.4·14.6.5절): 굽기 값 변환이 시험 안에 직접
// 쓴 UE ConvertToLightSampleHelper 식과 같고, 고정 seed texel을 양자화해 StaticLighting 디코딩으로
// 되돌린 빛이 양자화 반 단계로 만든 구간 안에 들며, 범위·경계(빈 입력, 미배치 texel, 검은 texel,
// 어두운 texel 방향 약화, LQ add 하한, 크기 불일치)와 정적 그림자·하늘 가림 byte가 UE와 같다.
#include <Core/Math/Color.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/RandomStream.h>
#include <IgnisCore/Lightmap/LightmapEncode.h>
#include <Platform/Memory.h>
#include <Platform/PlatformMath.h>
#include <StaticLighting/Lightmap/LightmapDecode.h>
#include <TestSupport/Test.h>

namespace rocks::test::lightmap_encode_tests_file {

namespace {

// 의사 난수 seed와 texel 수다.
constexpr uint64 EncodeTestSeed = 0x16e1;
constexpr usize EncodeTestTexels = 64;

// UE 상수(시험 안에 따로 쓴다 — PI·방향 배율·0 방지 하한).
constexpr float TestPi = 3.1415926535897932f;
constexpr float TestDirectionScale = 0.325735f;
constexpr float TestMinimum = 0.0001f;

// byte 하나의 단계와 반 단계, HQ LogL 16 bit의 반 단계다.
constexpr float ByteStep = 1.0f / 255.0f;
constexpr float HalfByteStep = 0.5f / 255.0f;
constexpr float HalfWordStep = 0.5f / (255.0f * 255.0f);

// 같은 식을 다른 번역 단위에서 계산한 값의 허용 오차(상대·절대)다.
constexpr float RelativeSlack = 1.0e-5f;
constexpr float AbsoluteSlack = 1.0e-6f;

// 구간 폭의 상한(참값 대비)이다. 범위가 잘못 넓으면 구간 검사가 헛돌아 이것으로 막는다.
constexpr float MaximumRelativeWidth = 0.2f;

// 시험 texel 밝기 범위(L)다. LQ add 하한(0.01)이 걸리지 않도록 어두운 쪽을 띄운다.
constexpr float MinimumLuminance = 0.05f;
constexpr float MaximumLuminance = 20.0f;
// 매우 밝은 texel 범위다(13.2절 경계 입력 — LQ가 담는 상한 2^8 아래).
constexpr float BrightMinimumLuminance = 50.0f;
constexpr float BrightMaximumLuminance = 200.0f;

bool Near(float actual, float expected) noexcept {
    const float bound = math::Max(AbsoluteSlack, math::Abs(expected) * RelativeSlack);
    return math::Abs(actual - expected) <= bound;
}

bool NearVector(const Vec3& actual, const Vec3& expected) noexcept {
    return Near(actual.x, expected.x) && Near(actual.y, expected.y) && Near(actual.z, expected.z);
}

float Channel(const Vec3& value, uint32 channel) noexcept {
    return channel == 0 ? value.x : (channel == 1 ? value.y : value.z);
}

float VectorChannel(const Vec4& value, uint32 channel) noexcept {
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

float Luminance(const Vec3& rgb) noexcept {
    return LightmapLuminanceRed * rgb.x + LightmapLuminanceGreen * rgb.y +
           LightmapLuminanceBlue * rgb.z;
}

// 닫힌 구간이다.
struct Interval {
    float low;
    float high;

    bool Contains(float value) const noexcept {
        const float slack = math::Max(AbsoluteSlack, math::Abs(high) * RelativeSlack);
        return value >= low - slack && value <= high + slack;
    }
};

// 색 비율이 [0.7, 1.3]이고 밝기가 [minimum, maximum](로그 고르게)인 색이다.
Vec3 RandomColor(RandomStream& random, float minimum = MinimumLuminance,
                 float maximum = MaximumLuminance) noexcept {
    const Vec3 tint(random.NextFloatInRange(0.7f, 1.3f), random.NextFloatInRange(0.7f, 1.3f),
                    random.NextFloatInRange(0.7f, 1.3f));
    const float logMinimum = platform::PlatformMath::Log2(minimum);
    const float logMaximum = platform::PlatformMath::Log2(maximum);
    const float target =
        platform::PlatformMath::Pow(2.0f, random.NextFloatInRange(logMinimum, logMaximum));
    const float scale = target / Luminance(tint);
    return Vec3(tint.x * scale, tint.y * scale, tint.z * scale);
}

Vec3 RandomDirection(RandomStream& random) noexcept {
    return Vec3(random.NextFloatInRange(-0.1f, 0.1f), random.NextFloatInRange(-0.1f, 0.1f),
                random.NextFloatInRange(-0.1f, 0.1f));
}

ignis::LightmapTexelValue RandomTexel(RandomStream& random, float minimum = MinimumLuminance,
                                      float maximum = MaximumLuminance) noexcept {
    ignis::LightmapTexelValue texel;
    texel.coefficients[LightmapHqCoefficientIndex] = RandomColor(random, minimum, maximum);
    texel.coefficients[LightmapHqCoefficientIndex + 1] = RandomDirection(random);
    texel.coefficients[LightmapLqCoefficientIndex] = RandomColor(random, minimum, maximum);
    texel.coefficients[LightmapLqCoefficientIndex + 1] = RandomDirection(random);
    texel.skyOcclusion = Vec3(0.0f, 0.0f, random.NextFloatInRange(0.1f, 1.0f));
    texel.aoMaterialMask = random.NextFloatInRange(0.0f, 1.0f);
    texel.mapped = true;
    return texel;
}

// 시험 법선이다(축·대각·아래).
const Vec3 TestNormals[] = {Vec3(0.0f, 0.0f, 1.0f), Vec3(0.57735027f, 0.57735027f, 0.57735027f),
                            Vec3(-1.0f, 0.0f, 0.0f), Vec3(0.0f, -0.70710678f, -0.70710678f)};

// 방향 계수 d(양자화 오차 ±error)에서 max(0, d · N.yzx + 0.282095)의 구간이다.
Interval DirectionalityInterval(const Vec3& direction, const Vec3& error,
                                const Vec3& normal) noexcept {
    const float center = direction.x * normal.y + direction.y * normal.z + direction.z * normal.x +
                         LightmapShConstantTerm;
    const float spread = error.x * math::Abs(normal.y) + error.y * math::Abs(normal.z) +
                         error.z * math::Abs(normal.x);
    return Interval{math::Max(0.0f, center - spread), math::Max(0.0f, center + spread)};
}

// 방향 계수의 채널별 양자화 오차다(범위 폭 × 반 단계).
Vec3 DirectionError(const Vec4& scale) noexcept {
    return Vec3(scale.x * HalfByteStep, scale.y * HalfByteStep, scale.z * HalfByteStep);
}

// HQ 결과 diffuse 채널의 구간이다(색 = uvw × L, 방향 약화 dampen 반영).
Interval HqInterval(const ignis::LightmapTexelValue& texel,
                    const ignis::LightmapQuantization& range, const Vec3& normal,
                    uint32 channel) noexcept {
    const Vec3& rgb = texel.coefficients[LightmapHqCoefficientIndex];
    const float luminance = Luminance(rgb);
    const float uvw = Channel(rgb, channel) / luminance;
    // sqrt 부호화: s = sqrt(u) ± 반 단계 → u 오차 ≤ 2s·반 단계 + 반 단계² ≤ 한 단계 + 반 단계².
    const float uvwError = VectorChannel(range.scaleVectors[LightmapHqCoefficientIndex], channel) *
                           (ByteStep + HalfByteStep * HalfByteStep);
    const float logL = platform::PlatformMath::Log2(luminance + LightmapHqLogBlackPoint);
    const float logError = range.scaleVectors[LightmapHqCoefficientIndex].w * HalfWordStep;
    const float lowL = platform::PlatformMath::Pow(2.0f, logL - logError) - LightmapHqLogBlackPoint;
    const float highL =
        platform::PlatformMath::Pow(2.0f, logL + logError) - LightmapHqLogBlackPoint;
    const float dampen = math::Clamp(luminance * 100.0f, 0.0f, 1.0f);
    const Vec3& direction = texel.coefficients[LightmapHqCoefficientIndex + 1];
    const Interval directionality = DirectionalityInterval(
        Vec3(direction.x * dampen, direction.y * dampen, direction.z * dampen),
        DirectionError(range.scaleVectors[LightmapHqCoefficientIndex + 1]), normal);
    return Interval{math::Max(0.0f, uvw - uvwError) * math::Max(0.0f, lowL) * directionality.low,
                    (uvw + uvwError) * highL * directionality.high};
}

// LQ 결과 diffuse 채널의 구간이다(logRgb = LogL × uvw, 디코딩 L = 2^(16 LogL − 8) − 2^−8).
Interval LqInterval(const ignis::LightmapTexelValue& texel,
                    const ignis::LightmapQuantization& range, const Vec3& normal,
                    uint32 channel) noexcept {
    const Vec3& rgb = texel.coefficients[LightmapLqCoefficientIndex];
    const float luminance = Luminance(rgb);
    const float logL =
        platform::PlatformMath::Log2(luminance + LightmapLqLogBlackPoint) / LightmapLqLogScale +
        0.5f;
    const Vec4& scale = range.scaleVectors[LightmapLqCoefficientIndex];
    const float factors[3] = {LightmapLuminanceRed, LightmapLuminanceGreen, LightmapLuminanceBlue};
    float logLow = 0.0f;
    float logHigh = 0.0f;
    float channelLow = 0.0f;
    float channelHigh = 0.0f;
    for (uint32 index = 0; index < 3; ++index) {
        const float value = logL * Channel(rgb, index) / luminance;
        const float error = VectorChannel(scale, index) * HalfByteStep;
        logLow += factors[index] * (value - error);
        logHigh += factors[index] * (value + error);
        if (index == channel) {
            channelLow = value - error;
            channelHigh = value + error;
        }
    }

    const float lowL = platform::PlatformMath::Pow(2.0f, logLow * LightmapLqLogScale - 8.0f) -
                       LightmapLqLogBlackPoint;
    const float highL = platform::PlatformMath::Pow(2.0f, logHigh * LightmapLqLogScale - 8.0f) -
                        LightmapLqLogBlackPoint;
    const float dampen = math::Clamp(luminance * 100.0f, 0.0f, 1.0f);
    const Vec3& direction = texel.coefficients[LightmapLqCoefficientIndex + 1];
    const Interval directionality = DirectionalityInterval(
        Vec3(direction.x * dampen, direction.y * dampen, direction.z * dampen),
        DirectionError(range.scaleVectors[LightmapLqCoefficientIndex + 1]), normal);
    return Interval{channelLow * lowL * directionality.low / logHigh,
                    channelHigh * highL * directionality.high / logLow};
}

LightmapDecodeInput DecodeInput(const ignis::QuantizedLightmapTexel& texel,
                                const ignis::LightmapQuantization& range, uint32 firstCoefficient,
                                const Vec3& normal) noexcept {
    LightmapDecodeInput input;
    input.coefficient0 = texel.coefficients[firstCoefficient];
    input.coefficient1 = texel.coefficients[firstCoefficient + 1];
    for (uint32 index = 0; index < LightmapCoefficientPairSize; ++index) {
        input.scale[index] = range.scaleVectors[firstCoefficient + index];
        input.add[index] = range.addVectors[firstCoefficient + index];
    }

    input.worldNormal = normal;
    return input;
}

// 참값(색 × 방향성)이 구간에 들고, 디코딩 값도 들고, 구간이 참값 대비 좁은지 본다.
void CheckDecoded(const Interval& interval, float decoded, float truth) noexcept {
    CHECK(interval.Contains(truth));
    CHECK(interval.Contains(decoded));
    CHECK(interval.high - interval.low <= MaximumRelativeWidth * truth + AbsoluteSlack);
}

// UE 셰이더 전 처리(LQ add 하한)를 포함한 범위를 두 번 양자화해도 같은지 보는 비교다.
bool SameRange(const ignis::LightmapQuantization& left,
               const ignis::LightmapQuantization& right) noexcept {
    for (uint32 index = 0; index < LightmapCoefficientCount; ++index) {
        if (!(left.scaleVectors[index] == right.scaleVectors[index]) ||
            !(left.addVectors[index] == right.addVectors[index])) {
            return false;
        }
    }

    return true;
}

} // namespace

// UE ConvertToLightSampleHelper(LightmapData.cpp) 식을 손으로 계산한 값과 같다.
TEST(IgnisCore_ConvertLightmapTexelMatchesUe) {
    ignis::LightmapTexelInput input;
    // HQ: SHCorrection 0.5 → 보정 2, DirLuma = (1, 0.5, −0.25, 0) × 2.
    input.highQuality.shCorrection = 0.5f;
    input.highQuality.sh[0] = Vec3(TestPi, TestPi, TestPi);
    input.highQuality.sh[1] = Vec3(TestPi * 0.5f, TestPi * 0.5f, TestPi * 0.5f);
    input.highQuality.sh[2] = Vec3(-TestPi * 0.25f, -TestPi * 0.25f, -TestPi * 0.25f);
    input.highQuality.sh[3] = Vec3(0.0f, 0.0f, 0.0f);
    input.highQuality.incidentLighting = Vec3(0.25f, 0.5f, 1.0f);
    // LQ: SHCorrection 0 → 하한 1e−4, 색 채널마다 다른 SH(휘도 가중이 드러나게).
    input.lowQuality.shCorrection = 0.0f;
    input.lowQuality.sh[0] = Vec3(1.0e-5f, 2.0e-5f, 4.0e-5f);
    input.lowQuality.sh[1] = Vec3(0.0f, 1.0e-5f, 0.0f);
    input.lowQuality.sh[2] = Vec3(0.0f, 0.0f, 1.0e-5f);
    input.lowQuality.sh[3] = Vec3(-1.0e-5f, 0.0f, 0.0f);
    input.lowQuality.incidentLighting = Vec3(1.0f, 2.0f, 3.0f);
    input.skyOcclusion = Vec3(0.1f, 0.2f, 0.3f);
    input.aoMaterialMask = 0.75f;
    input.mapped = true;

    const ignis::LightmapTexelValue value = ignis::ConvertLightmapTexel(input);
    CHECK(NearVector(value.coefficients[0], Vec3(0.5f, 1.0f, 2.0f)));
    CHECK(NearVector(value.coefficients[1], Vec3(-TestDirectionScale * 1.0f / 2.0f,
                                                 TestDirectionScale * -0.5f / 2.0f, 0.0f)));

    // 손 계산: DirLuma_k = Lum(sh_k) × (1 / 1e−4) / π.
    const float correction = 1.0f / TestMinimum;
    const float luma0 = Luminance(input.lowQuality.sh[0]) * correction / TestPi;
    const float luma1 = Luminance(input.lowQuality.sh[1]) * correction / TestPi;
    const float luma2 = Luminance(input.lowQuality.sh[2]) * correction / TestPi;
    const float luma3 = Luminance(input.lowQuality.sh[3]) * correction / TestPi;
    CHECK(NearVector(value.coefficients[2], Vec3(luma0 * 1.0f, luma0 * 2.0f, luma0 * 3.0f)));
    CHECK(NearVector(value.coefficients[3],
                     Vec3(-TestDirectionScale * luma1 / luma0, TestDirectionScale * luma2 / luma0,
                          -TestDirectionScale * luma3 / luma0)));
    CHECK(value.skyOcclusion == input.skyOcclusion);
    CHECK(value.aoMaterialMask == 0.75f);
    CHECK(value.mapped);
}

// DirLuma[0]이 0이면 방향 나누기가 하한(1e−4)으로 막히고 색은 0이다.
TEST(IgnisCore_ConvertLightmapTexelGuardsZeroLuma) {
    ignis::LightmapTexelInput input;
    input.highQuality.shCorrection = 1.0f;
    input.highQuality.sh[1] = Vec3(TestPi * 1.0e-6f, TestPi * 1.0e-6f, TestPi * 1.0e-6f);
    input.highQuality.incidentLighting = Vec3(5.0f, 5.0f, 5.0f);
    const ignis::LightmapTexelValue value = ignis::ConvertLightmapTexel(input);
    CHECK(value.coefficients[0] == Vec3(0.0f, 0.0f, 0.0f));
    CHECK(Near(value.coefficients[1].x, -TestDirectionScale * 1.0e-6f / TestMinimum));
    CHECK(!value.mapped);
}

// 고정 seed texel을 양자화하고 디코딩한 빛이 반 단계 구간 안이다(HQ·LQ, 법선 넷).
namespace {

// 밝기 [minimum, maximum]의 덮인 texel들을 양자화·디코딩해 HQ·LQ가 양자화 구간 안인지 본다.
void CheckQuantizedRoundTrip(float minimum, float maximum) noexcept {
    RandomStream random(EncodeTestSeed);
    ignis::LightmapTexelValue texels[EncodeTestTexels];
    for (ignis::LightmapTexelValue& texel : texels) {
        texel = RandomTexel(random, minimum, maximum);
    }

    ignis::QuantizedLightmapTexel quantized[EncodeTestTexels];
    ignis::LightmapQuantization range;
    REQUIRE(ignis::QuantizeLightmap(
        Span<const ignis::LightmapTexelValue>(texels, EncodeTestTexels),
        Span<ignis::QuantizedLightmapTexel>(quantized, EncodeTestTexels), range));

    // 방향 쌍의 .w는 상수 항(scale 0, add 0.282095)이다.
    CHECK(range.scaleVectors[LightmapHqCoefficientIndex + 1].w == 0.0f);
    CHECK(range.addVectors[LightmapHqCoefficientIndex + 1].w == LightmapShConstantTerm);
    CHECK(range.scaleVectors[LightmapLqCoefficientIndex + 1].w == 0.0f);
    CHECK(range.addVectors[LightmapLqCoefficientIndex + 1].w == LightmapShConstantTerm);
    // 밝기 범위가 add 하한보다 위라 LQ add가 올라가지 않았다(구간 식의 전제).
    for (uint32 channel = 0; channel < 3; ++channel) {
        CHECK(VectorChannel(range.addVectors[LightmapLqCoefficientIndex], channel) > 0.01f);
    }

    for (usize index = 0; index < EncodeTestTexels; ++index) {
        const ignis::LightmapTexelValue& texel = texels[index];
        CHECK(quantized[index].coverage == 255);
        CHECK(quantized[index].coefficients[LightmapLqCoefficientIndex].a == 255);
        CHECK(quantized[index].coefficients[LightmapLqCoefficientIndex + 1].a == 255);
        for (const Vec3& normal : TestNormals) {
            const LightmapLighting hq = DecodeLightmapHq(
                DecodeInput(quantized[index], range, LightmapHqCoefficientIndex, normal));
            const LightmapLighting lq = DecodeLightmapLq(
                DecodeInput(quantized[index], range, LightmapLqCoefficientIndex, normal));
            const Vec3& hqRgb = texel.coefficients[LightmapHqCoefficientIndex];
            const Vec3& lqRgb = texel.coefficients[LightmapLqCoefficientIndex];
            const Vec3& hqDirection = texel.coefficients[LightmapHqCoefficientIndex + 1];
            const Vec3& lqDirection = texel.coefficients[LightmapLqCoefficientIndex + 1];
            const float hqTruth =
                math::Max(0.0f, hqDirection.x * normal.y + hqDirection.y * normal.z +
                                    hqDirection.z * normal.x + LightmapShConstantTerm);
            const float lqTruth =
                math::Max(0.0f, lqDirection.x * normal.y + lqDirection.y * normal.z +
                                    lqDirection.z * normal.x + LightmapShConstantTerm);
            for (uint32 channel = 0; channel < 3; ++channel) {
                CheckDecoded(HqInterval(texel, range, normal, channel),
                             Channel(hq.diffuse, channel), Channel(hqRgb, channel) * hqTruth);
                CheckDecoded(LqInterval(texel, range, normal, channel),
                             Channel(lq.diffuse, channel), Channel(lqRgb, channel) * lqTruth);
            }
        }
    }
}

} // namespace

TEST(IgnisCore_QuantizeLightmapRoundTripsThroughDecode) {
    CheckQuantizedRoundTrip(MinimumLuminance, MaximumLuminance);
}

// 매우 밝은 덮인 texel도 같은 구간 안이다(13.2절 경계 입력 — 리뷰 반영).
TEST(IgnisCore_QuantizeLightmapRoundTripsBrightTexels) {
    CheckQuantizedRoundTrip(BrightMinimumLuminance, BrightMaximumLuminance);
}

// 같은 입력은 같은 byte·범위다(결정적).
TEST(IgnisCore_QuantizeLightmapIsDeterministic) {
    RandomStream random(EncodeTestSeed + 1);
    ignis::LightmapTexelValue texels[EncodeTestTexels];
    for (ignis::LightmapTexelValue& texel : texels) {
        texel = RandomTexel(random);
    }

    ignis::QuantizedLightmapTexel first[EncodeTestTexels];
    ignis::QuantizedLightmapTexel second[EncodeTestTexels];
    ignis::LightmapQuantization firstRange;
    ignis::LightmapQuantization secondRange;
    const Span<const ignis::LightmapTexelValue> input(texels, EncodeTestTexels);
    REQUIRE(ignis::QuantizeLightmap(
        input, Span<ignis::QuantizedLightmapTexel>(first, EncodeTestTexels), firstRange));
    REQUIRE(ignis::QuantizeLightmap(
        input, Span<ignis::QuantizedLightmapTexel>(second, EncodeTestTexels), secondRange));
    CHECK(SameRange(firstRange, secondRange));
    for (usize index = 0; index < EncodeTestTexels; ++index) {
        for (uint32 coefficient = 0; coefficient < LightmapCoefficientCount; ++coefficient) {
            CHECK(first[index].coefficients[coefficient] ==
                  second[index].coefficients[coefficient]);
        }
    }
}

// 미배치 texel은 coverage 0이고 범위에 들지 않는다.
TEST(IgnisCore_QuantizeLightmapIgnoresUnmappedTexels) {
    RandomStream random(EncodeTestSeed + 2);
    ignis::LightmapTexelValue texels[3] = {RandomTexel(random), RandomTexel(random),
                                           RandomTexel(random)};
    ignis::QuantizedLightmapTexel quantized[3];
    ignis::LightmapQuantization mappedRange;
    REQUIRE(ignis::QuantizeLightmap(Span<const ignis::LightmapTexelValue>(texels, 2),
                                    Span<ignis::QuantizedLightmapTexel>(quantized, 2),
                                    mappedRange));

    // 세 번째는 아주 밝고 방향이 큰 미배치 texel이다.
    texels[2].mapped = false;
    texels[2].coefficients[LightmapHqCoefficientIndex] = Vec3(5000.0f, 5000.0f, 5000.0f);
    texels[2].coefficients[LightmapHqCoefficientIndex + 1] = Vec3(1.0f, -1.0f, 1.0f);
    ignis::LightmapQuantization allRange;
    REQUIRE(ignis::QuantizeLightmap(Span<const ignis::LightmapTexelValue>(texels, 3),
                                    Span<ignis::QuantizedLightmapTexel>(quantized, 3), allRange));
    CHECK(SameRange(mappedRange, allRange));
    CHECK(quantized[0].coverage == 255);
    CHECK(quantized[2].coverage == 0);
}

// 빈 입력·배치 texel 없음: 범위가 0 폭 하한(1e−5)이고 LQ add만 0.01로 오른다.
TEST(IgnisCore_QuantizeLightmapEmptyRange) {
    ignis::LightmapQuantization range;
    REQUIRE(ignis::QuantizeLightmap(Span<const ignis::LightmapTexelValue>(),
                                    Span<ignis::QuantizedLightmapTexel>(), range));
    for (uint32 coefficient = 0; coefficient < LightmapCoefficientCount; ++coefficient) {
        const bool direction = coefficient == LightmapHqCoefficientIndex + 1 ||
                               coefficient == LightmapLqCoefficientIndex + 1;
        for (uint32 channel = 0; channel < 4; ++channel) {
            const float scale = VectorChannel(range.scaleVectors[coefficient], channel);
            const float add = VectorChannel(range.addVectors[coefficient], channel);
            if (direction && channel == 3) {
                CHECK(scale == 0.0f);
                CHECK(add == LightmapShConstantTerm);
            } else if (coefficient == LightmapLqCoefficientIndex && channel < 3) {
                CHECK(Near(scale, 0.00001f));
                CHECK(add == 0.01f);
            } else {
                CHECK(Near(scale, 0.00001f));
                CHECK(add == 0.0f);
            }
        }
    }
}

TEST(IgnisCore_QuantizeLightmapRejectsSizeMismatch) {
    ignis::LightmapTexelValue texels[2];
    ignis::QuantizedLightmapTexel quantized[1];
    ignis::LightmapQuantization range;
    range.scaleVectors[0] = Vec4(7.0f, 7.0f, 7.0f, 7.0f);
    const Result<void> result =
        ignis::QuantizeLightmap(Span<const ignis::LightmapTexelValue>(texels, 2),
                                Span<ignis::QuantizedLightmapTexel>(quantized, 1), range);
    CHECK(!result);
    if (!result) {
        CHECK(result.Error() == ErrorCode::InvalidArgument);
    }

    // 실패하면 범위를 바꾸지 않는다.
    CHECK(range.scaleVectors[0] == Vec4(7.0f, 7.0f, 7.0f, 7.0f));
}

// 검은 texel(L < 1e−4)은 uvw 1로 두고 디코딩하면 거의 0이다.
TEST(IgnisCore_QuantizeLightmapBlackTexelDecodesToBlack) {
    RandomStream random(EncodeTestSeed + 3);
    ignis::LightmapTexelValue texels[2] = {RandomTexel(random), ignis::LightmapTexelValue{}};
    texels[1].mapped = true;
    ignis::QuantizedLightmapTexel quantized[2];
    ignis::LightmapQuantization range;
    REQUIRE(ignis::QuantizeLightmap(Span<const ignis::LightmapTexelValue>(texels, 2),
                                    Span<ignis::QuantizedLightmapTexel>(quantized, 2), range));
    for (const Vec3& normal : TestNormals) {
        const LightmapLighting hq =
            DecodeLightmapHq(DecodeInput(quantized[1], range, LightmapHqCoefficientIndex, normal));
        const LightmapLighting lq =
            DecodeLightmapLq(DecodeInput(quantized[1], range, LightmapLqCoefficientIndex, normal));
        CHECK(math::Abs(hq.diffuse.x) < 1.0e-3f);
        CHECK(math::Abs(hq.diffuse.y) < 1.0e-3f);
        CHECK(math::Abs(hq.diffuse.z) < 1.0e-3f);
        CHECK(math::Abs(lq.diffuse.x) < 1.0e-3f);
        CHECK(math::Abs(lq.diffuse.y) < 1.0e-3f);
        CHECK(math::Abs(lq.diffuse.z) < 1.0e-3f);
    }
}

// 어두운 texel(L < 0.01)은 방향이 Clamp(L × 100)만큼 약해진 채 범위에 든다.
TEST(IgnisCore_QuantizeLightmapDampensDarkDirection) {
    ignis::LightmapTexelValue texels[2];
    texels[0].mapped = true;
    texels[0].coefficients[LightmapHqCoefficientIndex] = Vec3(0.001f, 0.001f, 0.001f);
    texels[0].coefficients[LightmapHqCoefficientIndex + 1] = Vec3(0.3f, -0.2f, 0.0f);
    texels[1].mapped = true;
    texels[1].coefficients[LightmapHqCoefficientIndex] = Vec3(1.0f, 1.0f, 1.0f);
    ignis::QuantizedLightmapTexel quantized[2];
    ignis::LightmapQuantization range;
    REQUIRE(ignis::QuantizeLightmap(Span<const ignis::LightmapTexelValue>(texels, 2),
                                    Span<ignis::QuantizedLightmapTexel>(quantized, 2), range));
    // L = 0.001 → dampen 0.1: x 범위 [0, 0.03], y 범위 [−0.02, 0].
    const Vec4& scale = range.scaleVectors[LightmapHqCoefficientIndex + 1];
    const Vec4& add = range.addVectors[LightmapHqCoefficientIndex + 1];
    CHECK(Near(scale.x, 0.03f));
    CHECK(Near(add.x, 0.0f));
    CHECK(Near(scale.y, 0.02f));
    CHECK(Near(add.y, -0.02f));
}

// 채널 하나가 0인 색(순수 빨강)은 LQ add가 0.01로 오른다(UE 셰이더 0 나누기 방지).
TEST(IgnisCore_QuantizeLightmapRaisesLqAdd) {
    ignis::LightmapTexelValue texels[1];
    texels[0].mapped = true;
    texels[0].coefficients[LightmapLqCoefficientIndex] = Vec3(1.0f, 0.0f, 0.0f);
    ignis::QuantizedLightmapTexel quantized[1];
    ignis::LightmapQuantization range;
    REQUIRE(ignis::QuantizeLightmap(Span<const ignis::LightmapTexelValue>(texels, 1),
                                    Span<ignis::QuantizedLightmapTexel>(quantized, 1), range));
    const Vec4& add = range.addVectors[LightmapLqCoefficientIndex];
    CHECK(add.x > 0.01f);
    CHECK(add.y == 0.01f);
    CHECK(add.z == 0.01f);
}

// ao 재질 mask는 sqrt 후 반올림 byte다(UE QuantizeLightSamples).
TEST(IgnisCore_QuantizeLightmapAoMaskAndSky) {
    ignis::LightmapTexelValue texels[3];
    const float masks[3] = {0.0f, 0.25f, 1.0f};
    const uint8 expected[3] = {0, 128, 255};
    for (uint32 index = 0; index < 3; ++index) {
        texels[index].mapped = true;
        texels[index].aoMaterialMask = masks[index];
        texels[index].skyOcclusion = Vec3(0.0f, 0.0f, 0.25f * static_cast<float>(index + 1));
    }

    ignis::QuantizedLightmapTexel quantized[3];
    ignis::LightmapQuantization range;
    REQUIRE(ignis::QuantizeLightmap(Span<const ignis::LightmapTexelValue>(texels, 3),
                                    Span<ignis::QuantizedLightmapTexel>(quantized, 3), range));
    for (uint32 index = 0; index < 3; ++index) {
        CHECK(quantized[index].aoMaterialMask == expected[index]);
        CHECK(quantized[index].skyOcclusion ==
              ignis::EncodeSkyOcclusion(texels[index].skyOcclusion));
    }
}

// UE 정적 그림자 양자화: Trunc(x × 255)를 [0, 255]로 자른다(NaN은 0).
TEST(IgnisCore_QuantizeStaticShadow) {
    CHECK(ignis::QuantizeStaticShadow(0.0f) == 0);
    CHECK(ignis::QuantizeStaticShadow(1.0f) == 255);
    CHECK(ignis::QuantizeStaticShadow(0.5f) == 127);
    CHECK(ignis::QuantizeStaticShadow(0.999f) == 254);
    CHECK(ignis::QuantizeStaticShadow(1.5f) == 255);
    CHECK(ignis::QuantizeStaticShadow(-0.2f) == 0);
    CHECK(ignis::QuantizeStaticShadow(platform::BitCast<float>(0x7fc00000u)) == 0);
}

// UE 하늘 가림 부호화: safe normal × 0.5 + 0.5, alpha = sqrt(길이)다.
TEST(IgnisCore_EncodeSkyOcclusionMatchesUe) {
    CHECK(ignis::EncodeSkyOcclusion(Vec3(0.0f, 0.0f, 0.25f)) == Color(128, 128, 255, 128));
    CHECK(ignis::EncodeSkyOcclusion(Vec3(1.0f, 0.0f, 0.0f)) == Color(255, 128, 128, 255));
    // 길이 0은 방향 0(byte 128)이고 가림 0이다.
    CHECK(ignis::EncodeSkyOcclusion(Vec3(0.0f, 0.0f, 0.0f)) == Color(128, 128, 128, 0));
    CHECK(ignis::EncodeSkyOcclusion(Vec3(0.0f, -1.0f, 0.0f)) == Color(128, 0, 128, 255));
}

// 부호화·디코딩 왕복: 방향은 한 단계, 가림(alpha²)은 한 단계 + 반 단계² 안이다.
TEST(IgnisCore_EncodeSkyOcclusionRoundTripsThroughDecode) {
    RandomStream random(EncodeTestSeed + 4);
    for (uint32 sample = 0; sample < 256; ++sample) {
        const Vec3 direction(random.NextFloatInRange(-1.0f, 1.0f),
                             random.NextFloatInRange(-1.0f, 1.0f),
                             random.NextFloatInRange(-1.0f, 1.0f));
        const float squared =
            direction.x * direction.x + direction.y * direction.y + direction.z * direction.z;
        if (squared < 0.01f) {
            continue;
        }

        const float inverse = 1.0f / platform::PlatformMath::Sqrt(squared);
        const Vec3 unit(direction.x * inverse, direction.y * inverse, direction.z * inverse);
        const float length = random.NextFloatInRange(0.05f, 1.0f);
        const SkyOcclusionSample decoded = DecodeSkyOcclusion(
            ignis::EncodeSkyOcclusion(Vec3(unit.x * length, unit.y * length, unit.z * length)));
        const float directionBound = ByteStep + RelativeSlack;
        CHECK(math::Abs(decoded.bentNormal.x - unit.x) <= directionBound);
        CHECK(math::Abs(decoded.bentNormal.y - unit.y) <= directionBound);
        CHECK(math::Abs(decoded.bentNormal.z - unit.z) <= directionBound);
        CHECK(math::Abs(decoded.occlusion - length) <=
              ByteStep + HalfByteStep * HalfByteStep + AbsoluteSlack);
    }
}

} // namespace rocks::test::lightmap_encode_tests_file
