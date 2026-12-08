#include <Renderer/AmbientOcclusion.h>

#include <Core/Math/MathUtility.h>
#include <Platform/PlatformMath.h>
#include <Renderer/RenderView.h>

// 화면 AO 계획·상수·CPU 참조다(Docs/Design/Renderer 30.4절 RS7c). 픽셀 식은 GPU 셰이더
// /Engine/Private/AmbientOcclusion/AmbientOcclusionCommon.rsh와 같은 순서로 float 계산한다.
namespace rocks::render {

namespace {

// 6점·3점 표본 집합(UE PAOS:118–143)이다.
constexpr Vec2 SmallSampleOffsets[AmbientOcclusionSmallSampleCount] = {
    Vec2(0.0f * 0.43f, -1.0f * 0.43f), Vec2(0.58f * 0.7f, 0.814f * 0.7f), Vec2(-0.58f, 0.814f)};
constexpr Vec2 LargeSampleOffsets[AmbientOcclusionLargeSampleCount] = {
    Vec2(0.000f, 0.200f),   Vec2(0.325f, 0.101f),  Vec2(0.272f, -0.396f),
    Vec2(-0.385f, -0.488f), Vec2(-0.711f, 0.274f), Vec2(0.060f, 0.900f)};
// 셰이더 품질마다 단계 수와 quad blur(UE PAOS:52–77)다.
constexpr uint32 QualitySteps[AmbientOcclusionShaderQualityCount] = {1, 1, 2, 3, 3};
constexpr bool QualityQuadBlur[AmbientOcclusionShaderQualityCount] = {false, true, true, false,
                                                                      false};
// final upsample 4점(UE AO_UPSAMPLE_QUALITY 0)·step 9점(1) offset이다.
constexpr Vec2 FinalUpsampleOffsets[AmbientOcclusionFinalUpsampleTaps] = {
    Vec2(-0.5f, 0.5f), Vec2(0.5f, 0.5f), Vec2(-0.5f, -0.5f), Vec2(0.5f, -0.5f)};
constexpr Vec2 StepUpsampleOffsets[AmbientOcclusionStepUpsampleTaps] = {
    Vec2(-1.0f, -1.0f), Vec2(0.0f, -1.0f), Vec2(1.0f, -1.0f), Vec2(-1.0f, 0.0f), Vec2(0.0f, 0.0f),
    Vec2(1.0f, 0.0f),   Vec2(-1.0f, 1.0f), Vec2(0.0f, 1.0f),  Vec2(1.0f, 1.0f)};
// setup tap 넷(UE MainSetupPS — 뒤 셋은 view 끝으로 자른다)이다.
constexpr Vec2 SetupTapOffsets[4] = {Vec2(-0.5f, -0.5f), Vec2(0.5f, -0.5f), Vec2(-0.5f, 0.5f),
                                     Vec2(0.5f, 0.5f)};
// 2×2 quad 한 변이다.
constexpr int32 QuadSide = 2;

int32 AoDivideRoundUp(int32 value, int32 divisor) noexcept {
    return (value + divisor - 1) / divisor;
}

float AoSaturate(float value) noexcept {
    // NaN은 0이다(HLSL saturate와 같다).
    return value > 0.0f ? (value < 1.0f ? value : 1.0f) : 0.0f;
}

float LerpHlsl(float a, float b, float t) noexcept {
    return a + t * (b - a);
}

float Dot3(const float (&a)[3], const float (&b)[3]) noexcept {
    return a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
}

float FetchImage(const AmbientOcclusionImage& image, int32 x, int32 y, uint32 channel) noexcept {
    const usize index =
        (static_cast<usize>(y) * static_cast<usize>(image.size.x) + static_cast<usize>(x)) *
            image.channels +
        channel;
    return image.texels[index];
}

int32 ClampTexel(int32 texel, int32 size) noexcept {
    return texel < 0 ? 0 : (texel >= size ? size - 1 : texel);
}

// 한 축 point 표본 texel(clamp)이다. 경계에 가까우면 uncertain을 세운다. 정확히 정수인 좌표(2:1
// 축소의 dyadic 값처럼 반올림 없는 식 — GPU add·mul도 정확 반올림이라 같은 값)와 경계 양쪽이
// clamp로 같은 texel이 되는 좌표는 확실하다.
int32 PointCoordinate(float uv, int32 size, bool& uncertain) noexcept {
    const float coordinate = uv * static_cast<float>(size);
    const float floored = platform::PlatformMath::Floor(coordinate);
    const float fraction = coordinate - floored;
    const int32 texel = static_cast<int32>(floored);
    const bool nearLower = fraction != 0.0f && fraction < AmbientOcclusionTieTolerance;
    const bool nearUpper = fraction > 1.0f - AmbientOcclusionTieTolerance;
    if (nearLower || nearUpper) {
        const int32 lower = nearLower ? texel - 1 : texel;
        if (ClampTexel(lower, size) != ClampTexel(lower + 1, size)) {
            uncertain = true;
        }
    }

    return ClampTexel(texel, size);
}

IntVec2 PointTexel(Vec2 uv, IntVec2 size, bool& uncertain) noexcept {
    return IntVec2(PointCoordinate(uv.x, size.x, uncertain),
                   PointCoordinate(uv.y, size.y, uncertain));
}

// point·clamp 표본(채널 하나)이다.
float SamplePoint(const AmbientOcclusionImage& image, Vec2 uv, uint32 channel,
                  bool& uncertain) noexcept {
    const IntVec2 texel = PointTexel(uv, image.size, uncertain);
    return FetchImage(image, texel.x, texel.y, channel);
}

// HZB point 표본(mip은 가까운 정수 — UE SF_Point)이다.
float SampleHzb(Span<const AmbientOcclusionImage> hzb, Vec2 uv, float lod,
                bool& uncertain) noexcept {
    const float shifted = lod + 0.5f;
    const int32 count = static_cast<int32>(hzb.Size());
    for (int32 boundary = 1; boundary < count; ++boundary) {
        if (math::Abs(shifted - static_cast<float>(boundary)) < AmbientOcclusionTieTolerance) {
            uncertain = true;
        }
    }

    int32 level = static_cast<int32>(platform::PlatformMath::Floor(shifted));
    level = level < 0 ? 0 : (level >= count ? count - 1 : level);
    return SamplePoint(hzb[static_cast<usize>(level)], uv, 0, uncertain);
}

// 법선(world) → view 법선(정규화)이다.
void ViewNormal(const AmbientOcclusionReferenceInputs& inputs, const float (&world)[3],
                float (&out)[3]) noexcept {
    for (int32 column = 0; column < 3; ++column) {
        out[column] = world[0] * inputs.translatedWorldToView[0][column] +
                      world[1] * inputs.translatedWorldToView[1][column] +
                      world[2] * inputs.translatedWorldToView[2][column];
    }

    const float inverse = 1.0f / platform::PlatformMath::Sqrt(Dot3(out, out));
    for (float& value : out) {
        value *= inverse;
    }
}

// quad blur에 쓰는 픽셀 값(UE CenterPixel — AO, 깊이, view 법선 xy)이다.
struct CenterPixel {
    float value[4] = {};
    bool uncertain = false;
};

// UE WedgeWithNormal(OPTIMIZATION_O1)의 (왼쪽, 오른쪽)이다.
Vec2 WedgeWithNormal(const AmbientOcclusionReferenceInputs& inputs,
                     const AmbientOcclusionPassParameters& parameters, Vec2 center,
                     Vec2 localRandom, const float (&invFovFix)[3], const float (&viewPosition)[3],
                     const float (&scaledNormal)[3], float mipLevel, bool& uncertain) noexcept {
    const Vec2 positions[2] = {Vec2(center.x + localRandom.x, center.y + localRandom.y),
                               Vec2(center.x - localRandom.x, center.y - localRandom.y)};
    float result[2] = {};
    for (int32 side = 0; side < 2; ++side) {
        const Vec2 hzbUv(positions[side].x * parameters.hzbScale.x + parameters.hzbBias.x,
                         positions[side].y * parameters.hzbScale.y + parameters.hzbBias.y);
        const float deviceZ = SampleHzb(inputs.hzb, hzbUv, mipLevel, uncertain);
        const float depth = ConvertFromDeviceZ(deviceZ, inputs.invDeviceZToWorldZ);
        const float delta[3] = {(positions[side].x * depth - viewPosition[0]) * invFovFix[0],
                                (positions[side].y * depth - viewPosition[1]) * invFovFix[1],
                                (depth - viewPosition[2]) * invFovFix[2]};
        result[side] = AoSaturate(Dot3(delta, scaledNormal) / Dot3(delta, delta));
    }

    return Vec2(result[0], result[1]);
}

// UE ComputeUpsampleContribution의 R이다.
float UpsampleContribution(const AmbientOcclusionPassParameters& parameters,
                           const AmbientOcclusionPassImages& images, float sceneDepth, Vec2 uv,
                           const float (&centerNormal)[3], bool& uncertain) noexcept {
    const IntVec2 size = images.downsampledAo.size;
    const Vec2 inverse(1.0f / static_cast<float>(size.x), 1.0f / static_cast<float>(size.y));
    const Vec2 uvMin((static_cast<float>(parameters.downsampledMin.x) + 0.5f) * inverse.x,
                     (static_cast<float>(parameters.downsampledMin.y) + 0.5f) * inverse.y);
    const Vec2 uvMax((static_cast<float>(parameters.downsampledMax.x) - 0.5f) * inverse.x,
                     (static_cast<float>(parameters.downsampledMax.y) - 0.5f) * inverse.y);
    const Span<const Vec2> offsets = parameters.setupAsInput
                                         ? Span<const Vec2>(StepUpsampleOffsets)
                                         : Span<const Vec2>(FinalUpsampleOffsets);
    float weightSum = AmbientOcclusionWeightEpsilon;
    float accumulated = AmbientOcclusionWeightEpsilon;
    for (const Vec2& offset : offsets) {
        Vec2 sample(uv.x + offset.x * inverse.x, uv.y + offset.y * inverse.y);
        sample.x = sample.x < uvMin.x ? uvMin.x : (sample.x > uvMax.x ? uvMax.x : sample.x);
        sample.y = sample.y < uvMin.y ? uvMin.y : (sample.y > uvMax.y ? uvMax.y : sample.y);
        const float ao = SamplePoint(images.downsampledAo, sample, 0, uncertain);
        const IntVec2 normalTexel = PointTexel(sample, images.normals.size, uncertain);
        const float sampleDepth = FetchImage(images.normals, normalTexel.x, normalTexel.y, 3) *
                                  AmbientOcclusionDepthScale;
        float weight = AoSaturate(1.0f - math::Abs(sampleDepth - sceneDepth) *
                                             AmbientOcclusionUpsampleDepthTweak);
        const float normal[3] = {
            FetchImage(images.normals, normalTexel.x, normalTexel.y, 0) * 2.0f - 1.0f,
            FetchImage(images.normals, normalTexel.x, normalTexel.y, 1) * 2.0f - 1.0f,
            FetchImage(images.normals, normalTexel.x, normalTexel.y, 2) * 2.0f - 1.0f};
        weight *= AoSaturate(Dot3(normal, centerNormal));
        accumulated += ao * weight;
        weightSum += weight;
    }

    return accumulated / weightSum;
}

// step·final 픽셀 하나(blur 앞)다(UE MainPSandCS).
CenterPixel ComputeCenterPixel(const AmbientOcclusionReferenceInputs& inputs,
                               const AmbientOcclusionPassParameters& parameters,
                               const AmbientOcclusionPassImages& images, IntVec2 pixel) noexcept {
    CenterPixel result;
    bool& uncertain = result.uncertain;
    const Vec2 uv((static_cast<float>(pixel.x) + 0.5f) * parameters.extentInverse.x,
                  (static_cast<float>(pixel.y) + 0.5f) * parameters.extentInverse.y);
    const Vec2 screenPos((static_cast<float>(pixel.x - parameters.rectMin.x) + 0.5f) /
                                 static_cast<float>(parameters.rectSize.x) * 2.0f -
                             1.0f,
                         1.0f - (static_cast<float>(pixel.y - parameters.rectMin.y) + 0.5f) /
                                    static_cast<float>(parameters.rectSize.y) * 2.0f);
    const float fovFix[3] = {parameters.invTanHalfFov, parameters.ratio * parameters.invTanHalfFov,
                             1.0f};
    const float invFovFix[3] = {1.0f / fovFix[0], 1.0f / fovFix[1], 1.0f / fovFix[2]};

    float sceneDepth = 0.0f;
    float worldNormal[3] = {};
    if (parameters.setupAsInput) {
        sceneDepth = SamplePoint(images.setup, uv, 3, uncertain) * AmbientOcclusionDepthScale;
        const Vec2 wrapped(uv.x - platform::PlatformMath::Floor(uv.x),
                           uv.y - platform::PlatformMath::Floor(uv.y));
        const IntVec2 texel = PointTexel(wrapped, images.setup.size, uncertain);
        for (uint32 axis = 0; axis < 3; ++axis) {
            worldNormal[axis] = FetchImage(images.setup, texel.x, texel.y, axis) * 2.0f - 1.0f;
        }
    } else {
        sceneDepth = ConvertFromDeviceZ(SamplePoint(inputs.sceneDepth, uv, 0, uncertain),
                                        inputs.invDeviceZToWorldZ);
        if (parameters.normalFromDepth) {
            ReconstructAmbientOcclusionNormal(inputs, pixel, worldNormal);
        } else {
            const IntVec2 texel = PointTexel(uv, inputs.gbufferA.size, uncertain);
            for (uint32 axis = 0; axis < 3; ++axis) {
                worldNormal[axis] =
                    FetchImage(inputs.gbufferA, texel.x, texel.y, axis) * 2.0f - 1.0f;
            }
        }
    }

    float viewNormal[3] = {};
    ViewNormal(inputs, worldNormal, viewNormal);
    float viewPosition[3] = {screenPos.x * sceneDepth, screenPos.y * sceneDepth, sceneDepth};
    const float radius =
        parameters.radius * LerpHlsl(sceneDepth, 1.0f, parameters.scaleRadiusInWorldSpace);
    const float biasScale = parameters.bias * sceneDepth * parameters.scaleToFullRes;
    for (int32 axis = 0; axis < 3; ++axis) {
        viewPosition[axis] += biasScale * (viewNormal[axis] * fovFix[axis]);
    }

    float weights[2] = {AmbientOcclusionWeightEpsilon, AmbientOcclusionWeightEpsilon};
    const Vec2 randomUv(parameters.temporalOffset.x + uv.x * parameters.uvToRandom.x,
                        parameters.temporalOffset.y + uv.y * parameters.uvToRandom.y);
    const float randomCoordinate[2] = {randomUv.x * static_cast<float>(inputs.random.size.x),
                                       randomUv.y * static_cast<float>(inputs.random.size.y)};
    int32 randomTexel[2] = {};
    for (int32 axis = 0; axis < 2; ++axis) {
        const float floored = platform::PlatformMath::Floor(randomCoordinate[axis]);
        const float fraction = randomCoordinate[axis] - floored;
        if (fraction < AmbientOcclusionTieTolerance ||
            fraction > 1.0f - AmbientOcclusionTieTolerance) {
            uncertain = true;
        }

        const int32 mask = (axis == 0 ? inputs.random.size.x : inputs.random.size.y) - 1;
        randomTexel[axis] = static_cast<int32>(floored) & mask;
    }

    const Vec2 randomVec(
        (FetchImage(inputs.random, randomTexel[0], randomTexel[1], 0) * 2.0f - 1.0f) * radius,
        (FetchImage(inputs.random, randomTexel[0], randomTexel[1], 1) * 2.0f - 1.0f) * radius);
    const float inverseZ = 1.0f / viewPosition[2];
    const Vec2 fovFixXY(fovFix[0] * inverseZ, fovFix[1] * inverseZ);
    const float randomBase[4] = {randomVec.x * fovFixXY.x, randomVec.y * fovFixXY.y,
                                 -randomVec.y * fovFixXY.x, randomVec.x * fovFixXY.y};
    const Vec2 screenSpacePos(viewPosition[0] / viewPosition[2], viewPosition[1] / viewPosition[2]);
    const float normalScale =
        AmbientOcclusionNormalScale * LerpHlsl(sceneDepth, AmbientOcclusionWorldSpaceNormalDepth,
                                               parameters.scaleRadiusInWorldSpace);
    const float scaledNormal[3] = {viewNormal[0] * normalScale, viewNormal[1] * normalScale,
                                   viewNormal[2] * normalScale};

    const AmbientOcclusionFeatures features =
        AmbientOcclusionQualityFeatures(parameters.shaderQuality, parameters.setupAsInput);
    const Span<const Vec2> offsets = AmbientOcclusionSampleOffsets(features.sampleCount);
    for (uint32 sample = 0; sample < features.sampleCount; ++sample) {
        const Vec2 unrotated = offsets[sample];
        const Vec2 localRandom(unrotated.x * randomBase[0] + unrotated.y * randomBase[2],
                               unrotated.x * randomBase[1] + unrotated.y * randomBase[3]);
        float accumulator[3] = {};
        for (uint32 step = 0; step < features.steps; ++step) {
            const float scale = static_cast<float>(step + 1) / static_cast<float>(features.steps);
            const float samplePos =
                (static_cast<float>(sample) + 0.5f) / static_cast<float>(features.sampleCount);
            const float mipLevel =
                platform::PlatformMath::Log2(AmbientOcclusionMipLevelFactor * scale * samplePos);
            const Vec2 wedge =
                WedgeWithNormal(inputs, parameters, screenSpacePos,
                                Vec2(scale * localRandom.x, scale * localRandom.y), invFovFix,
                                viewPosition, scaledNormal, mipLevel, uncertain);
            // lerp(acc, (max(acc.xy, s.xy), 1), 1)이다(O1 가중은 1).
            const float target[3] = {accumulator[0] > wedge.x ? accumulator[0] : wedge.x,
                                     accumulator[1] > wedge.y ? accumulator[1] : wedge.y, 1.0f};
            for (int32 axis = 0; axis < 3; ++axis) {
                accumulator[axis] = LerpHlsl(accumulator[axis], target[axis], 1.0f);
            }
        }

        const float left = 1.0f - accumulator[0];
        const float right = 1.0f - accumulator[1];
        weights[0] += left * left * accumulator[2];
        weights[1] += accumulator[2];
        weights[0] += right * right * accumulator[2];
        weights[1] += accumulator[2];
    }

    float ao = weights[0] / weights[1];
    if (parameters.upsample) {
        const float filtered =
            UpsampleContribution(parameters, images, sceneDepth, uv, worldNormal, uncertain);
        ao = LerpHlsl(ao, filtered, parameters.lerpFactor);
    }

    if (!parameters.setupAsInput) {
        ao = LerpHlsl(ao, 1.0f, AoSaturate(sceneDepth * parameters.fadeMul + parameters.fadeAdd));
        ao = 1.0f - (1.0f - platform::PlatformMath::Pow(math::Abs(ao), parameters.power)) *
                        parameters.intensity;
    }

    float blurNormal[3] = {viewNormal[0], viewNormal[1], viewNormal[2]};
    const float blurInverse = 1.0f / platform::PlatformMath::Sqrt(Dot3(blurNormal, blurNormal));
    result.value[0] = ao;
    result.value[1] = sceneDepth;
    result.value[2] = blurNormal[0] * blurInverse;
    result.value[3] = blurNormal[1] * blurInverse;
    return result;
}

// UE TakeSmallerAbsDelta다.
float TakeSmallerAbsDelta(float left, float mid, float right) noexcept {
    const float a = mid - left;
    const float b = right - mid;
    return math::Abs(a) < math::Abs(b) ? a : b;
}

// UE SvPositionToTranslatedWorld다(View 상수로 — 30.4절 RS7c2).
void SvPositionToTranslatedWorld(const AmbientOcclusionReferenceInputs& inputs, float svX,
                                 float svY, float deviceZ, float (&out)[3]) noexcept {
    const float ndcX = ((svX - inputs.viewRectMin.x) * inputs.invRenderSize.x) * 2.0f - 1.0f;
    const float ndcY = ((svY - inputs.viewRectMin.y) * inputs.invRenderSize.y) * -2.0f + 1.0f;
    const float (&m)[4][4] = inputs.clipToTranslatedWorld;
    float h[4] = {};
    for (int32 column = 0; column < 4; ++column) {
        h[column] =
            ndcX * m[0][column] + ndcY * m[1][column] + deviceZ * m[2][column] + m[3][column];
    }

    for (int32 axis = 0; axis < 3; ++axis) {
        out[axis] = h[axis] / h[3];
    }
}

// UE ReconstructNormal(xy)이다.
void ReconstructNormal(float x, float y, float (&out)[3]) noexcept {
    out[0] = x;
    out[1] = y;
    out[2] = platform::PlatformMath::Sqrt(1.0f - (x * x + y * y));
}

} // namespace

bool IsAmbientOcclusionEnabled(const PostSettings& post) noexcept {
    return post.ambientOcclusionIntensity > 0.0f &&
           post.ambientOcclusionRadius >= AmbientOcclusionMinRadius &&
           post.ambientOcclusionLevels != 0;
}

AmbientOcclusionConfig ComputeAmbientOcclusionConfig(const PostSettings& post) noexcept {
    const float quality = post.ambientOcclusionQuality < AmbientOcclusionMaxQuality
                              ? post.ambientOcclusionQuality
                              : AmbientOcclusionMaxQuality;
    AmbientOcclusionConfig config;
    config.levels = 1 + (quality > AmbientOcclusionLevelThresholds[0] ? 1 : 0) +
                    (quality > AmbientOcclusionLevelThresholds[1] ? 1 : 0);
    if (post.ambientOcclusionLevels >= 0) {
        config.levels = post.ambientOcclusionLevels;
    }

    config.levels =
        config.levels < AmbientOcclusionMaxLevels ? config.levels : AmbientOcclusionMaxLevels;
    for (const float threshold : AmbientOcclusionShaderQualityThresholds) {
        config.shaderQuality += quality > threshold ? 1u : 0u;
    }

    return config;
}

AmbientOcclusionFeatures AmbientOcclusionQualityFeatures(uint32 shaderQuality,
                                                         bool setupAsInput) noexcept {
    const uint32 quality = shaderQuality < AmbientOcclusionShaderQualityCount
                               ? shaderQuality
                               : AmbientOcclusionShaderQualityCount - 1;
    AmbientOcclusionFeatures features;
    features.sampleCount = (setupAsInput || quality == AmbientOcclusionShaderQualityCount - 1)
                               ? AmbientOcclusionLargeSampleCount
                               : AmbientOcclusionSmallSampleCount;
    features.steps = QualitySteps[quality];
    features.quadBlur = QualityQuadBlur[quality];
    return features;
}

Span<const Vec2> AmbientOcclusionSampleOffsets(uint32 sampleCount) noexcept {
    if (sampleCount == AmbientOcclusionSmallSampleCount) {
        return Span<const Vec2>(SmallSampleOffsets);
    }

    if (sampleCount == AmbientOcclusionLargeSampleCount) {
        return Span<const Vec2>(LargeSampleOffsets);
    }

    return Span<const Vec2>();
}

AmbientOcclusionViewport DownscaleAmbientOcclusionViewport(const AmbientOcclusionViewport& viewport,
                                                           int32 divisor) noexcept {
    AmbientOcclusionViewport result;
    result.extent = IntVec2(AoDivideRoundUp(viewport.extent.x, divisor),
                            AoDivideRoundUp(viewport.extent.y, divisor));
    result.extent.x = result.extent.x > 1 ? result.extent.x : 1;
    result.extent.y = result.extent.y > 1 ? result.extent.y : 1;
    result.rectMin = IntVec2(viewport.rectMin.x / divisor, viewport.rectMin.y / divisor);
    result.rectMax = IntVec2(AoDivideRoundUp(viewport.rectMax.x, divisor),
                             AoDivideRoundUp(viewport.rectMax.y, divisor));
    return result;
}

void ReconstructAmbientOcclusionNormal(const AmbientOcclusionReferenceInputs& inputs, IntVec2 pixel,
                                       float (&out)[3]) noexcept {
    const IntVec2 size = inputs.sceneDepth.size;
    const auto depthAt = [&](int32 dx, int32 dy) noexcept {
        return FetchImage(inputs.sceneDepth, ClampTexel(pixel.x + dx, size.x),
                          ClampTexel(pixel.y + dy, size.y), 0);
    };
    const float deviceZ = depthAt(0, 0);
    const float ddx = TakeSmallerAbsDelta(depthAt(-1, 0), deviceZ, depthAt(1, 0));
    const float ddy = TakeSmallerAbsDelta(depthAt(0, -1), deviceZ, depthAt(0, 1));
    const float svX = static_cast<float>(pixel.x) + 0.5f;
    const float svY = static_cast<float>(pixel.y) + 0.5f;
    float mid[3] = {};
    float right[3] = {};
    float down[3] = {};
    SvPositionToTranslatedWorld(inputs, svX, svY, deviceZ, mid);
    SvPositionToTranslatedWorld(inputs, svX + 1.0f, svY, deviceZ + ddx, right);
    SvPositionToTranslatedWorld(inputs, svX, svY + 1.0f, deviceZ + ddy, down);
    for (int32 axis = 0; axis < 3; ++axis) {
        right[axis] -= mid[axis];
        down[axis] -= mid[axis];
    }

    out[0] = right[1] * down[2] - right[2] * down[1];
    out[1] = right[2] * down[0] - right[0] * down[2];
    out[2] = right[0] * down[1] - right[1] * down[0];
}

bool PlanAmbientOcclusion(const PostSettings& post, IntVec2 bufferSize, IntVec2 viewRectMin,
                          IntVec2 renderSize, RenderPath path, AmbientOcclusionPlan& out) noexcept {
    out = AmbientOcclusionPlan{};
    if (!IsAmbientOcclusionEnabled(post) || bufferSize.x <= 0 || bufferSize.y <= 0 ||
        renderSize.x <= 0 || renderSize.y <= 0) {
        return false;
    }

    out.config = ComputeAmbientOcclusionConfig(post);
    if (path == RenderPath::ForwardPlus) {
        // UE forward는 1 level만이다(PAO:251–258 — CVar < 0이면 1).
        const int32 levels = post.ambientOcclusionLevels < 0
                                 ? AmbientOcclusionForwardAutomaticLevels
                                 : post.ambientOcclusionLevels;
        out.config.levels =
            levels < AmbientOcclusionForwardMaxLevels ? levels : AmbientOcclusionForwardMaxLevels;
        out.normalFromDepth = true;
    }

    if (out.config.levels <= 0) {
        return false;
    }

    out.scene.extent = bufferSize;
    out.scene.rectMin = viewRectMin;
    out.scene.rectMax = IntVec2(viewRectMin.x + renderSize.x, viewRectMin.y + renderSize.y);
    constexpr int32 SetupDivisor = 2;
    if (out.config.levels >= 2) {
        out.setup[0] = DownscaleAmbientOcclusionViewport(out.scene, SetupDivisor);
    }

    if (out.config.levels >= 3) {
        out.setup[1] = DownscaleAmbientOcclusionViewport(out.setup[0], SetupDivisor);
    }

    out.depthBounds = out.config.levels == 1;
    return true;
}

AmbientOcclusionSetupParameters ComputeAmbientOcclusionSetupParameters(
    const PostSettings& post, const AmbientOcclusionViewport& input,
    const AmbientOcclusionViewport& output, const AmbientOcclusionViewport& scene) noexcept {
    AmbientOcclusionSetupParameters parameters;
    parameters.inputRectMin = input.rectMin;
    parameters.inputRectSize =
        IntVec2(input.rectMax.x - input.rectMin.x, input.rectMax.y - input.rectMin.y);
    parameters.outputRectMin = output.rectMin;
    parameters.outputRectSize =
        IntVec2(output.rectMax.x - output.rectMin.x, output.rectMax.y - output.rectMin.y);
    parameters.inputExtentInverse =
        Vec2(1.0f / static_cast<float>(input.extent.x), 1.0f / static_cast<float>(input.extent.y));
    parameters.thresholdInverse =
        post.ambientOcclusionMipThreshold *
        (static_cast<float>(output.extent.x) / static_cast<float>(scene.extent.x));
    parameters.bufferUvMax =
        Vec2((static_cast<float>(scene.rectMax.x) - 0.5f) / static_cast<float>(scene.extent.x),
             (static_cast<float>(scene.rectMax.y) - 0.5f) / static_cast<float>(scene.extent.y));
    parameters.ratio = Vec2(static_cast<float>(parameters.inputRectSize.x) /
                                static_cast<float>(parameters.outputRectSize.x),
                            static_cast<float>(parameters.inputRectSize.y) /
                                static_cast<float>(parameters.outputRectSize.y));
    return parameters;
}

AmbientOcclusionPassParameters ComputeAmbientOcclusionPassParameters(
    const PostSettings& post, const AmbientOcclusionViewInputs& view, uint32 shaderQuality,
    const AmbientOcclusionViewport& viewport, const AmbientOcclusionViewport& scene,
    const AmbientOcclusionViewport* downsampled, bool setupAsInput, bool depthBounds,
    bool normalFromDepth) noexcept {
    AmbientOcclusionPassParameters parameters;
    // 입력과 출력이 같아 RandomizationSize = 64 × 입력 ÷ 출력 = 64다.
    const IntVec2 randomizationSize(
        AmbientOcclusionRandomSize * viewport.extent.x / viewport.extent.x,
        AmbientOcclusionRandomSize * viewport.extent.y / viewport.extent.y);
    parameters.uvToRandom =
        Vec2(static_cast<float>(viewport.extent.x) / static_cast<float>(randomizationSize.x),
             static_cast<float>(viewport.extent.y) / static_cast<float>(randomizationSize.y));
    const uint32 scaleToFullRes =
        static_cast<uint32>(scene.extent.x) / static_cast<uint32>(viewport.extent.x);
    float radius = post.ambientOcclusionRadius;
    float scaleRadiusInWorldSpace = 1.0f;
    if (!post.ambientOcclusionRadiusInWorldSpace) {
        radius /= AmbientOcclusionScreenRadiusUnits;
        scaleRadiusInWorldSpace = 0.0f;
    }

    const float mipExponent = platform::PlatformMath::Log2(static_cast<float>(scaleToFullRes));
    radius *= platform::PlatformMath::Pow(post.ambientOcclusionMipScale, mipExponent) /
              AmbientOcclusionRadiusMipAdjust;
    parameters.power = post.ambientOcclusionPower;
    parameters.bias = post.ambientOcclusionBias / AmbientOcclusionBiasUnits;
    parameters.intensity = post.ambientOcclusionIntensity;
    const float fadeRadius =
        post.ambientOcclusionFadeRadius > 1.0f ? post.ambientOcclusionFadeRadius : 1.0f;
    const float invFadeRadius = 1.0f / fadeRadius;
    parameters.fadeMul = invFadeRadius;
    parameters.fadeAdd = -(post.ambientOcclusionFadeDistance - fadeRadius) * invFadeRadius;
    parameters.radius = radius;
    parameters.ratio =
        static_cast<float>(view.unscaledSize.x) / static_cast<float>(view.unscaledSize.y);
    parameters.scaleToFullRes = static_cast<float>(scaleToFullRes);
    parameters.scaleRadiusInWorldSpace = scaleRadiusInWorldSpace;
    parameters.lerpFactor = downsampled != nullptr ? post.ambientOcclusionMipBlend : 0.0f;
    const double temporalIndex =
        static_cast<double>(view.temporalSampleIndex % AmbientOcclusionTemporalPeriod);
    parameters.temporalOffset = Vec2(
        static_cast<float>(temporalIndex * static_cast<double>(AmbientOcclusionTemporalStep[0]) /
                           static_cast<double>(static_cast<float>(randomizationSize.x))),
        static_cast<float>(temporalIndex * static_cast<double>(AmbientOcclusionTemporalStep[1]) /
                           static_cast<double>(static_cast<float>(randomizationSize.x))));
    parameters.invTanHalfFov = static_cast<float>(view.invTanHalfFov);

    // UE DepthFar = min(1, Far.z / Far.w), Far = (0, 0, FadeDistance, 1)·투영(float로 옮긴 뒤).
    const double fade = static_cast<double>(post.ambientOcclusionFadeDistance);
    const float farZ =
        static_cast<float>(fade * view.viewToClip.At(2, 2) + view.viewToClip.At(3, 2));
    const float farW =
        static_cast<float>(fade * view.viewToClip.At(2, 3) + view.viewToClip.At(3, 3));
    const float depthFar = farZ / farW;
    parameters.depthFar = depthFar < 1.0f ? depthFar : 1.0f;

    const Vec2 hzbFactor(
        static_cast<float>(view.renderSize.x) / static_cast<float>(2 * view.hzbSize.x),
        static_cast<float>(view.renderSize.y) / static_cast<float>(2 * view.hzbSize.y));
    parameters.hzbScale = Vec2(0.5f * hzbFactor.x, -0.5f * hzbFactor.y);
    parameters.hzbBias = Vec2(0.5f * hzbFactor.x, 0.5f * hzbFactor.y);
    parameters.rectMin = viewport.rectMin;
    parameters.rectSize =
        IntVec2(viewport.rectMax.x - viewport.rectMin.x, viewport.rectMax.y - viewport.rectMin.y);
    parameters.extentInverse = Vec2(1.0f / static_cast<float>(viewport.extent.x),
                                    1.0f / static_cast<float>(viewport.extent.y));
    if (downsampled != nullptr) {
        parameters.downsampledMin = downsampled->rectMin;
        parameters.downsampledMax = downsampled->rectMax;
    }

    parameters.shaderQuality = shaderQuality < AmbientOcclusionShaderQualityCount
                                   ? shaderQuality
                                   : AmbientOcclusionShaderQualityCount - 1;
    parameters.setupAsInput = setupAsInput;
    parameters.upsample = downsampled != nullptr;
    parameters.depthBounds = depthBounds;
    parameters.normalFromDepth = normalFromDepth;
    return parameters;
}

void ComputeAmbientOcclusionRandomBases(uint8 (&out)[AmbientOcclusionRandomBaseCount][2]) noexcept {
    for (uint32 position = 0; position < AmbientOcclusionRandomBaseCount; ++position) {
        const float w = static_cast<float>(AmbientOcclusionRandomReorder[position]);
        const float ww = w / AmbientOcclusionRandomAngleDivisor * math::Pi<float>;
        const float length =
            1.0f -
            (platform::PlatformMath::Sin(AmbientOcclusionRandomLengthFrequency * w) * 0.5f + 0.5f) *
                AmbientOcclusionRandomLengthScale;
        const float s = platform::PlatformMath::Sin(ww) * length;
        const float c = platform::PlatformMath::Cos(ww) * length;
        // UE Quantize8SignedByte: (x × 0.5 + 0.5) × 255 + 0.5 버림이다.
        out[position][0] =
            static_cast<uint8>(static_cast<int32>((c * 0.5f + 0.5f) * 255.0f + 0.5f));
        out[position][1] =
            static_cast<uint8>(static_cast<int32>((s * 0.5f + 0.5f) * 255.0f + 0.5f));
    }
}

bool FillAmbientOcclusionRandomTexture(Span<uint8> out) noexcept {
    constexpr usize TexelCount =
        static_cast<usize>(AmbientOcclusionRandomSize) * AmbientOcclusionRandomSize;
    if (out.Size() < TexelCount * AmbientOcclusionRandomTexelBytes) {
        return false;
    }

    uint8 bases[AmbientOcclusionRandomBaseCount][2] = {};
    ComputeAmbientOcclusionRandomBases(bases);
    for (int32 y = 0; y < AmbientOcclusionRandomSize; ++y) {
        for (int32 x = 0; x < AmbientOcclusionRandomSize; ++x) {
            const uint32 index = static_cast<uint32>(x % AmbientOcclusionRandomRepeat) +
                                 static_cast<uint32>(y % AmbientOcclusionRandomRepeat) *
                                     static_cast<uint32>(AmbientOcclusionRandomRepeat);
            const usize offset =
                (static_cast<usize>(y) * AmbientOcclusionRandomSize + static_cast<usize>(x)) *
                AmbientOcclusionRandomTexelBytes;
            out[offset] = bases[index][0];
            out[offset + 1] = bases[index][1];
        }
    }

    return true;
}

bool ComputeAmbientOcclusionSetupReference(const AmbientOcclusionReferenceInputs& inputs,
                                           const AmbientOcclusionSetupParameters& parameters,
                                           IntVec2 outputExtent, Span<Vec4> out,
                                           Span<uint8> uncertain) noexcept {
    const usize count = static_cast<usize>(outputExtent.x) * static_cast<usize>(outputExtent.y);
    if (out.Size() < count || uncertain.Size() < count) {
        return false;
    }

    const Vec2 ratio = parameters.ratio;
    for (int32 y = 0; y < parameters.outputRectSize.y; ++y) {
        for (int32 x = 0; x < parameters.outputRectSize.x; ++x) {
            bool unsure = false;
            const Vec2 uv((static_cast<float>(parameters.inputRectMin.x) +
                           (static_cast<float>(x) + 0.5f) * ratio.x) *
                              parameters.inputExtentInverse.x,
                          (static_cast<float>(parameters.inputRectMin.y) +
                           (static_cast<float>(y) + 0.5f) * ratio.y) *
                              parameters.inputExtentInverse.y);
            float samples[4][4] = {};
            for (uint32 tap = 0; tap < 4; ++tap) {
                Vec2 tapUv(uv.x + SetupTapOffsets[tap].x * parameters.inputExtentInverse.x,
                           uv.y + SetupTapOffsets[tap].y * parameters.inputExtentInverse.y);
                if (tap > 0) {
                    tapUv.x =
                        tapUv.x < parameters.bufferUvMax.x ? tapUv.x : parameters.bufferUvMax.x;
                    tapUv.y =
                        tapUv.y < parameters.bufferUvMax.y ? tapUv.y : parameters.bufferUvMax.y;
                }

                const IntVec2 normalTexel = PointTexel(tapUv, inputs.gbufferA.size, unsure);
                float normal[3] = {};
                for (uint32 axis = 0; axis < 3; ++axis) {
                    normal[axis] =
                        FetchImage(inputs.gbufferA, normalTexel.x, normalTexel.y, axis) * 2.0f -
                        1.0f;
                }

                const float inverse = 1.0f / platform::PlatformMath::Sqrt(Dot3(normal, normal));
                for (uint32 axis = 0; axis < 3; ++axis) {
                    samples[tap][axis] = normal[axis] * inverse * 0.5f + 0.5f;
                }

                samples[tap][3] = ConvertFromDeviceZ(
                    SamplePoint(inputs.sceneDepth, tapUv, 0, unsure), inputs.invDeviceZToWorldZ);
            }

            const float maxA = samples[0][3] > samples[1][3] ? samples[0][3] : samples[1][3];
            const float maxB = samples[2][3] > samples[3][3] ? samples[2][3] : samples[3][3];
            const float maxZ = maxA > maxB ? maxA : maxB;
            float average[4] = {AmbientOcclusionWeightEpsilon, AmbientOcclusionWeightEpsilon,
                                AmbientOcclusionWeightEpsilon, AmbientOcclusionWeightEpsilon};
            for (uint32 tap = 0; tap < 4; ++tap) {
                const float weight = AoSaturate(1.0f - math::Abs(samples[tap][3] - maxZ) *
                                                           parameters.thresholdInverse);
                average[0] += samples[tap][0] * weight;
                average[1] += samples[tap][1] * weight;
                average[2] += samples[tap][2] * weight;
                average[3] += weight;
            }

            // Rocks 차이: half 범위 안으로 자른다(30.4절 개정 121).
            const float scaled = maxZ * AmbientOcclusionInverseDepthScale;
            const float alpha =
                scaled < AmbientOcclusionSetupDepthMax ? scaled : AmbientOcclusionSetupDepthMax;
            const usize index = static_cast<usize>(parameters.outputRectMin.y + y) *
                                    static_cast<usize>(outputExtent.x) +
                                static_cast<usize>(parameters.outputRectMin.x + x);
            out[index] = Vec4(average[0] / average[3], average[1] / average[3],
                              average[2] / average[3], alpha);
            uncertain[index] = unsure ? 1 : 0;
        }
    }

    return true;
}

bool ComputeAmbientOcclusionPassReference(const AmbientOcclusionReferenceInputs& inputs,
                                          const AmbientOcclusionPassParameters& parameters,
                                          const AmbientOcclusionPassImages& images, IntVec2 extent,
                                          Span<float> out, Span<uint8> uncertain) noexcept {
    const usize count = static_cast<usize>(extent.x) * static_cast<usize>(extent.y);
    if (out.Size() < count || uncertain.Size() < count || parameters.rectSize.x <= 0 ||
        parameters.rectSize.y <= 0) {
        return false;
    }

    const AmbientOcclusionFeatures features =
        AmbientOcclusionQualityFeatures(parameters.shaderQuality, parameters.setupAsInput);
    const IntVec2 rectMax(parameters.rectMin.x + parameters.rectSize.x,
                          parameters.rectMin.y + parameters.rectSize.y);
    // quad는 절대 짝수 좌표에 맞춘다(PS의 2×2 quad와 같다). 사각형 밖 짝도 계산만 한다.
    for (int32 quadY = parameters.rectMin.y & ~(QuadSide - 1); quadY < rectMax.y;
         quadY += QuadSide) {
        for (int32 quadX = parameters.rectMin.x & ~(QuadSide - 1); quadX < rectMax.x;
             quadX += QuadSide) {
            CenterPixel quad[QuadSide][QuadSide];
            for (int32 j = 0; j < QuadSide; ++j) {
                for (int32 i = 0; i < QuadSide; ++i) {
                    quad[j][i] = ComputeCenterPixel(inputs, parameters, images,
                                                    IntVec2(quadX + i, quadY + j));
                }
            }

            for (int32 j = 0; j < QuadSide; ++j) {
                for (int32 i = 0; i < QuadSide; ++i) {
                    const IntVec2 pixel(quadX + i, quadY + j);
                    if (pixel.x < parameters.rectMin.x || pixel.y < parameters.rectMin.y ||
                        pixel.x >= rectMax.x || pixel.y >= rectMax.y) {
                        continue;
                    }

                    const CenterPixel& center = quad[j][i];
                    float value = center.value[0];
                    bool unsure = center.uncertain;
                    if (features.quadBlur) {
                        // UE ddx_fine·ddy_fine: PixB = 가로 짝, PixC = 세로 짝(같은 식으로).
                        const float sign[2] = {static_cast<float>(i * 2 - 1),
                                               static_cast<float>(j * 2 - 1)};
                        float pixB[4] = {};
                        float pixC[4] = {};
                        for (int32 channel = 0; channel < 4; ++channel) {
                            const float dX = quad[j][1].value[channel] - quad[j][0].value[channel];
                            const float dY = quad[1][i].value[channel] - quad[0][i].value[channel];
                            pixB[channel] = center.value[channel] - dX * sign[0];
                            pixC[channel] = center.value[channel] - dY * sign[1];
                        }

                        float normalA[3] = {};
                        float normalB[3] = {};
                        float normalC[3] = {};
                        ReconstructNormal(center.value[2], center.value[3], normalA);
                        ReconstructNormal(pixB[2], pixB[3], normalB);
                        ReconstructNormal(pixC[2], pixC[3], normalC);
                        float weightA = 1.0f;
                        float weightB = AoSaturate(platform::PlatformMath::Pow(
                            AoSaturate(Dot3(normalA, normalB)), AmbientOcclusionQuadNormalPower));
                        float weightC = AoSaturate(platform::PlatformMath::Pow(
                            AoSaturate(Dot3(normalA, normalC)), AmbientOcclusionQuadNormalPower));
                        const float inverse = 1.0f / (weightA + weightB + weightC);
                        weightA *= inverse;
                        weightB *= inverse;
                        weightC *= inverse;
                        value = weightA * center.value[0] + weightB * pixB[0] + weightC * pixC[0];
                        unsure = unsure || quad[j][1 - i].uncertain || quad[1 - j][i].uncertain;
                    }

                    if (parameters.depthBounds) {
                        const float deviceZ = FetchImage(inputs.sceneDepth, pixel.x, pixel.y, 0);
                        if (math::Abs(deviceZ - parameters.depthFar) <=
                            AmbientOcclusionDepthBoundsTieTolerance) {
                            unsure = true;
                        }

                        if (deviceZ < parameters.depthFar) {
                            value = 1.0f;
                        }
                    }

                    const usize index = static_cast<usize>(pixel.y) * static_cast<usize>(extent.x) +
                                        static_cast<usize>(pixel.x);
                    out[index] = value;
                    uncertain[index] = unsure ? 1 : 0;
                }
            }
        }
    }

    return true;
}

} // namespace rocks::render
