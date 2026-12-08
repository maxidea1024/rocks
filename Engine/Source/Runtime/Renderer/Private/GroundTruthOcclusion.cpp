#include <Renderer/GroundTruthOcclusion.h>

#include <Core/Math/MathUtility.h>
#include <Platform/Memory.h>
#include <Platform/PlatformMath.h>
#include <Renderer/RenderView.h>

#include "AmbientOcclusionSampling.h"

// Deferred GTAO 상수·CPU 참조다(Docs/Design/Renderer 30.4절 RS7c3). 픽셀 식은 GPU 셰이더
// /Engine/Private/AmbientOcclusion/GroundTruthOcclusion.rsf와 같은 순서로 float 계산한다.
namespace rocks::render {

namespace {

// HLSL frac(x − floor(x))다.
float FracHlsl(float value) noexcept {
    return value - platform::PlatformMath::Floor(value);
}

// HLSL normalize다(x × (1 ÷ 길이)).
Vec3 NormalizeHlsl(const Vec3& value) noexcept {
    const float inverse = 1.0f / platform::PlatformMath::Sqrt(Dot(value, value));
    return value * inverse;
}

// 장면 사각형 안인가다.
bool InsideRect(const GtaoParameters& parameters, int32 x, int32 y) noexcept {
    return x >= parameters.rectMin.x && y >= parameters.rectMin.y &&
           x < parameters.rectMin.x + parameters.rectSize.x &&
           y < parameters.rectMin.y + parameters.rectSize.y;
}

usize TexelIndex(IntVec2 extent, int32 x, int32 y) noexcept {
    return static_cast<usize>(y) * static_cast<usize>(extent.x) + static_cast<usize>(x);
}

bool ValidExtent(IntVec2 extent) noexcept {
    return extent.x > 0 && extent.y > 0;
}

usize TexelCount(IntVec2 extent) noexcept {
    return static_cast<usize>(extent.x) * static_cast<usize>(extent.y);
}

// 장면 사각형을 extent로 자른 범위다(쓰는 texel).
struct RectRange {
    int32 minX = 0;
    int32 minY = 0;
    int32 maxX = 0;
    int32 maxY = 0;
};

RectRange ClippedRect(const GtaoParameters& parameters, IntVec2 extent) noexcept {
    RectRange range;
    range.minX = parameters.rectMin.x > 0 ? parameters.rectMin.x : 0;
    range.minY = parameters.rectMin.y > 0 ? parameters.rectMin.y : 0;
    const int32 endX = parameters.rectMin.x + parameters.rectSize.x;
    const int32 endY = parameters.rectMin.y + parameters.rectSize.y;
    range.maxX = endX < extent.x ? endX : extent.x;
    range.maxY = endY < extent.y ? endY : extent.y;
    return range;
}

// UE SearchForLargestAngleDual_HZB 한 방향(양·음)의 갱신이다.
void UpdateHorizon(const GtaoParameters& parameters, const Vec3& sampleView, const Vec3& viewPos,
                   const Vec3& viewDir, float attenFactor, float& best) noexcept {
    const Vec3 v = sampleView - viewPos;
    const float lengthSquared = Dot(v, v);
    const float inverseLength = GtaoRsqrtFast(lengthSquared + GtaoLengthEpsilon);
    const float falloff = detail::AoSaturate(lengthSquared * attenFactor);
    if (falloff < 1.0f) {
        float angle = Dot(v, viewDir) * inverseLength;
        angle = detail::LerpHlsl(angle, best, falloff);
        best = angle > best ? angle : detail::LerpHlsl(angle, best, parameters.thickness);
    }
}

float ClampUnit(float value) noexcept {
    return value < -1.0f ? -1.0f : (value > 1.0f ? 1.0f : value);
}

// horizon 탐색이다(UE SearchForLargestAngleDual_HZB — i = 1..탭 수, 늘 HZB).
Vec2 SearchHorizon(const AmbientOcclusionReferenceInputs& inputs, const GtaoParameters& parameters,
                   Vec2 baseUv, Vec2 screenDir, float stepRadius, float initialOffset,
                   const Vec3& viewPos, const Vec3& viewDir, float attenFactor,
                   bool& uncertain) noexcept {
    const uint32 taps = GtaoTapCounts[parameters.shaderQuality];
    const float biasMip = static_cast<float>(GtaoBiasMipLevels[parameters.shaderQuality]);
    // HZB mip 0은 장면 사각형 min에서 시작한다(22.9.1절 — Rocks 차이, 30.4절 개정 126).
    const Vec2 hzbOrigin(static_cast<float>(parameters.rectMin.x) * parameters.invBufferSize.x,
                         static_cast<float>(parameters.rectMin.y) * parameters.invBufferSize.y);
    float bestX = -1.0f;
    float bestY = -1.0f;
    for (uint32 i = 1; i < taps + 1; ++i) {
        const float fi = static_cast<float>(i);
        const float stepped = stepRadius * (fi + initialOffset);
        const float minimum = fi + 1.0f;
        const float scale = stepped > minimum ? stepped : minimum;
        Vec2 uvOffset(screenDir.x * scale, screenDir.y * scale);
        uvOffset.y *= -1.0f;
        const Vec2 uvA(baseUv.x + uvOffset.x, baseUv.y + uvOffset.y);
        const Vec2 uvB(baseUv.x - uvOffset.x, baseUv.y - uvOffset.y);
        float mip = biasMip;
        if (i == 2) {
            mip += 1.0f;
        }

        if (i > 3) {
            mip += 2.0f;
        }

        const float depthA = ConvertFromDeviceZ(
            detail::SampleHzb(inputs.hzb,
                              Vec2((uvA.x - hzbOrigin.x) * parameters.hzbScale.x,
                                   (uvA.y - hzbOrigin.y) * parameters.hzbScale.y),
                              mip, uncertain),
            inputs.invDeviceZToWorldZ);
        const float depthB = ConvertFromDeviceZ(
            detail::SampleHzb(inputs.hzb,
                              Vec2((uvB.x - hzbOrigin.x) * parameters.hzbScale.x,
                                   (uvB.y - hzbOrigin.y) * parameters.hzbScale.y),
                              mip, uncertain),
            inputs.invDeviceZToWorldZ);
        UpdateHorizon(parameters, GtaoScreenToView(parameters, uvA, depthA), viewPos, viewDir,
                      attenFactor, bestX);
        UpdateHorizon(parameters, GtaoScreenToView(parameters, uvB, depthB), viewPos, viewDir,
                      attenFactor, bestY);
    }

    return Vec2(GtaoAcosFast(ClampUnit(bestX)), GtaoAcosFast(ClampUnit(bestY)));
}

// 깊이 법선이다(UE GetNormal 깊이 갈래 — UV ± 1 texel device Z, 선형 깊이로 view 위치).
Vec3 DepthNormal(const AmbientOcclusionReferenceInputs& inputs, const GtaoParameters& parameters,
                 Vec2 uv, const Vec3& viewPosMid, bool& uncertain) noexcept {
    const Vec2 delta = parameters.invBufferSize;
    const float deviceZ = detail::SamplePoint(inputs.sceneDepth, uv, 0, uncertain);
    const float left =
        detail::SamplePoint(inputs.sceneDepth, Vec2(uv.x - delta.x, uv.y), 0, uncertain);
    const float top =
        detail::SamplePoint(inputs.sceneDepth, Vec2(uv.x, uv.y - delta.y), 0, uncertain);
    const float right =
        detail::SamplePoint(inputs.sceneDepth, Vec2(uv.x + delta.x, uv.y), 0, uncertain);
    const float bottom =
        detail::SamplePoint(inputs.sceneDepth, Vec2(uv.x, uv.y + delta.y), 0, uncertain);
    const float ddx = detail::TakeSmallerAbsDelta(left, deviceZ, right);
    const float ddy = detail::TakeSmallerAbsDelta(top, deviceZ, bottom);
    const float zRight = ConvertFromDeviceZ(deviceZ + ddx, inputs.invDeviceZToWorldZ);
    const float zDown = ConvertFromDeviceZ(deviceZ + ddy, inputs.invDeviceZToWorldZ);
    const Vec3 rightVector =
        GtaoScreenToView(parameters, Vec2(uv.x + delta.x, uv.y), zRight) - viewPosMid;
    const Vec3 downVector =
        GtaoScreenToView(parameters, Vec2(uv.x, uv.y + delta.y), zDown) - viewPosMid;
    return NormalizeHlsl(Cross(rightVector, downVector));
}

// Combined 픽셀 하나다(UE GTAOCombinedPSandCS).
float CombinedPixel(const AmbientOcclusionReferenceInputs& inputs, const GtaoParameters& parameters,
                    int32 x, int32 y, bool& uncertain) noexcept {
    const Vec2 inverse = parameters.invBufferSize;
    const Vec2 bufferUv((static_cast<float>(x) + 0.5f) * inverse.x,
                        (static_cast<float>(y) + 0.5f) * inverse.y);
    const Vec2 uv(bufferUv.x + inverse.x * GtaoQuarterOffset,
                  bufferUv.y + inverse.y * GtaoQuarterOffset);
    const float deviceZ = detail::SamplePoint(inputs.sceneDepth, uv, 0, uncertain);
    const float sceneDepth = ConvertFromDeviceZ(deviceZ, inputs.invDeviceZToWorldZ);
    if (sceneDepth > parameters.fadeDistance) {
        return 1.0f;
    }

    const Vec3 viewPos = GtaoScreenToView(parameters, uv, sceneDepth);
    const Vec3 normal = DepthNormal(inputs, parameters, uv, viewPos, uncertain);
    const Vec3 viewDir = NormalizeHlsl(-viewPos);
    const float worldRadius = parameters.falloffEnd;
    const float fovScale = parameters.bufferHeight * parameters.invTanHalfFov;
    const float taps = static_cast<float>(GtaoTapCounts[parameters.shaderQuality]);
    const float worldRadiusAdjusted = worldRadius * fovScale;
    const float projected = worldRadiusAdjusted / viewPos.z;
    const float limited =
        projected < GtaoMaxPixelScreenRadius ? projected : GtaoMaxPixelScreenRadius;
    const float pixelRadius = limited > taps ? limited : taps;
    const float stepRadius = pixelRadius / (taps + 1.0f);
    const float attenFactor = 2.0f / (worldRadius * worldRadius);

    const Vec3 random =
        GtaoRandomVector(parameters, static_cast<uint32>(x), static_cast<uint32>(y));
    Vec2 screenDir(random.x, random.y);
    float offset = random.z;
    float sum = 0.0f;
    const uint32 angleCount = static_cast<uint32>(parameters.angles);
    for (uint32 angle = 0; angle < angleCount; ++angle) {
        const Vec2 scaledDir(screenDir.x * inverse.x, screenDir.y * inverse.y);
        const Vec2 horizons = SearchHorizon(inputs, parameters, uv, scaledDir, stepRadius, offset,
                                            viewPos, viewDir, attenFactor, uncertain);
        sum += GtaoInnerIntegral(horizons, screenDir, viewDir, normal);
        const Vec2 previous = screenDir;
        screenDir.x =
            previous.x * parameters.cosDeltaAngle + previous.y * -parameters.sinDeltaAngle;
        screenDir.y = previous.x * parameters.sinDeltaAngle + previous.y * parameters.cosDeltaAngle;
        offset = FracHlsl(offset + GtaoAngleOffsetStep);
    }

    float ao = sum / static_cast<float>(angleCount);
    ao *= 2.0f / math::Pi<float>;
    ao = detail::LerpHlsl(ao, 1.0f,
                          detail::AoSaturate(sceneDepth * parameters.fadeMul + parameters.fadeAdd));
    return ao;
}

} // namespace

GtaoParameters ComputeGtaoParameters(const PostSettings& post,
                                     const AmbientOcclusionViewInputs& view, uint32 shaderQuality,
                                     IntVec2 bufferSize, uint32 frameIndex) noexcept {
    GtaoParameters parameters;
    const float temporalAngle =
        GtaoRotationDegrees[frameIndex % GtaoRotationCount] * (math::Pi<float> / 360.0f);
    parameters.temporalCos = platform::PlatformMath::Cos(temporalAngle);
    parameters.temporalSin = platform::PlatformMath::Sin(temporalAngle);
    parameters.temporalOffset =
        GtaoTemporalOffsets[(frameIndex / GtaoRotationCount) % GtaoOffsetCount] *
        GtaoTemporalOffsetScale;
    parameters.frameTemporalOffset = GtaoTemporalOffsets[frameIndex % GtaoOffsetCount];
    parameters.frame = static_cast<float>(frameIndex);
    const float thickness = 1.0f - GtaoThicknessBlend * GtaoThicknessBlend;
    parameters.thickness =
        thickness < 0.0f ? 0.0f : (thickness > GtaoMaxThickness ? GtaoMaxThickness : thickness);

    const float startRatio = GtaoFalloffStartRatio < 0.0f ? 0.0f
                             : GtaoFalloffStartRatio > GtaoMaxFalloffStartRatio
                                 ? GtaoMaxFalloffStartRatio
                                 : GtaoFalloffStartRatio;
    const float falloffStart = GtaoFalloffEnd * startRatio;
    const float startSquared = falloffStart * falloffStart;
    const float endSquared = GtaoFalloffEnd * GtaoFalloffEnd;
    parameters.falloffStart = falloffStart;
    parameters.falloffEnd = GtaoFalloffEnd;
    parameters.falloffScale = 1.0f / (endSquared - startSquared);
    parameters.falloffBias = -startSquared * parameters.falloffScale;

    parameters.temporalBlendWeight = post.ambientOcclusionTemporalBlendWeight;
    const float angles = GtaoAngleCount < GtaoMinAngleCount   ? GtaoMinAngleCount
                         : GtaoAngleCount > GtaoMaxAngleCount ? GtaoMaxAngleCount
                                                              : GtaoAngleCount;
    parameters.angles = angles;
    parameters.sinDeltaAngle = platform::PlatformMath::Sin(math::Pi<float> / angles);
    parameters.cosDeltaAngle = platform::PlatformMath::Cos(math::Pi<float> / angles);

    parameters.power = post.ambientOcclusionPower;
    parameters.intensity = post.ambientOcclusionIntensity;
    parameters.invTanHalfFov = static_cast<float>(view.invTanHalfFov);
    const float fadeRadius =
        post.ambientOcclusionFadeRadius > 1.0f ? post.ambientOcclusionFadeRadius : 1.0f;
    const float invFadeRadius = 1.0f / fadeRadius;
    parameters.fadeMul = invFadeRadius;
    parameters.fadeAdd = -(post.ambientOcclusionFadeDistance - fadeRadius) * invFadeRadius;
    parameters.fadeDistance = post.ambientOcclusionFadeDistance;

    // UE SceneView.cpp:2690–2697(TanAndInvTanHalfFOV = 1 ÷ 투영 [0][0]·[1][1]).
    const float fovFixX = static_cast<float>(1.0 / view.viewToClip.At(0, 0));
    const float fovFixY = static_cast<float>(1.0 / view.viewToClip.At(1, 1));
    const float invViewX = 1.0f / static_cast<float>(view.renderSize.x);
    const float invViewY = 1.0f / static_cast<float>(view.renderSize.y);
    parameters.screenToView.x = static_cast<float>(bufferSize.x) * invViewX * 2.0f * fovFixX;
    parameters.screenToView.y = static_cast<float>(bufferSize.y) * invViewY * -2.0f * fovFixY;
    parameters.screenToView.z =
        -((static_cast<float>(view.viewRectMin.x) * invViewX * 2.0f * fovFixX) + fovFixX);
    parameters.screenToView.w =
        (static_cast<float>(view.viewRectMin.y) * invViewY * 2.0f * fovFixY) + fovFixY;

    parameters.invBufferSize =
        Vec2(1.0f / static_cast<float>(bufferSize.x), 1.0f / static_cast<float>(bufferSize.y));
    parameters.bufferHeight = static_cast<float>(bufferSize.y);
    parameters.hzbScale =
        Vec2(static_cast<float>(bufferSize.x) / static_cast<float>(2 * view.hzbSize.x),
             static_cast<float>(bufferSize.y) / static_cast<float>(2 * view.hzbSize.y));
    parameters.rectMin = view.viewRectMin;
    parameters.rectSize = view.renderSize;
    parameters.shaderQuality = shaderQuality < AmbientOcclusionShaderQualityCount
                                   ? shaderQuality
                                   : AmbientOcclusionShaderQualityCount - 1;
    return parameters;
}

float GtaoRsqrtFast(float value) noexcept {
    const int32 bits = platform::BitCast<int32>(value);
    const int32 estimate = static_cast<int32>(GtaoRsqrtMagic) - (bits >> 1);
    return platform::BitCast<float>(estimate);
}

float GtaoAcosFast(float value) noexcept {
    const float x = math::Abs(value);
    float result = GtaoAcosCoefficient * x + math::HalfPi<float>;
    result *= platform::PlatformMath::Sqrt(1.0f - x);
    return value >= 0.0f ? result : math::Pi<float> - result;
}

Vec3 GtaoRandomVector(const GtaoParameters& parameters, uint32 x, uint32 y) noexcept {
    const uint32 flippedY = GtaoRandomFlipY - y;
    const float noise =
        FracHlsl(GtaoNoiseScale * FracHlsl(static_cast<float>(x) * GtaoNoiseX +
                                           static_cast<float>(flippedY) * GtaoNoiseY));
    const float textureX = platform::PlatformMath::Cos(noise * math::Pi<float>);
    const float textureY = platform::PlatformMath::Sin(noise * math::Pi<float>);
    constexpr uint32 OffsetMask = 3;
    const float scaleOffset =
        GtaoTemporalOffsetScale * static_cast<float>((flippedY - x) & OffsetMask);
    Vec3 result;
    result.x = textureX * parameters.temporalCos + textureY * -parameters.temporalSin;
    result.y = textureX * parameters.temporalSin + textureY * parameters.temporalCos;
    result.z = FracHlsl(scaleOffset + parameters.temporalOffset);
    return result;
}

Vec3 GtaoScreenToView(const GtaoParameters& parameters, Vec2 uv, float sceneDepth) noexcept {
    const float projectedX = uv.x * parameters.screenToView.x + parameters.screenToView.z;
    const float projectedY = uv.y * parameters.screenToView.y + parameters.screenToView.w;
    return Vec3(projectedX * sceneDepth, projectedY * sceneDepth, sceneDepth);
}

float GtaoInnerIntegral(Vec2 angles, Vec2 screenDir, Vec3 viewDir, Vec3 normal) noexcept {
    const Vec3 planeNormal = NormalizeHlsl(Cross(Vec3(screenDir.x, screenDir.y, 0.0f), viewDir));
    const Vec3 perpendicular = Cross(viewDir, planeNormal);
    const Vec3 projectedNormal = normal - planeNormal * Dot(normal, planeNormal);
    const float projectedLength =
        platform::PlatformMath::Sqrt(Dot(projectedNormal, projectedNormal)) +
        GtaoProjectedNormalEpsilon;
    const float reciprocal = 1.0f / projectedLength;
    const float cosAngle = Dot(projectedNormal, perpendicular) * reciprocal;
    const float gamma = GtaoAcosFast(cosAngle) - math::HalfPi<float>;
    const float cosGamma = Dot(projectedNormal, viewDir) * reciprocal;
    const float sinGamma = cosAngle * -2.0f;
    const float lowerDelta = -angles.x - gamma;
    const float upperDelta = angles.y - gamma;
    const float angleX =
        gamma + (lowerDelta > -math::HalfPi<float> ? lowerDelta : -math::HalfPi<float>);
    const float angleY =
        gamma + (upperDelta < math::HalfPi<float> ? upperDelta : math::HalfPi<float>);
    constexpr float IntegralScale = 0.25f;
    return projectedLength * IntegralScale *
           ((angleX * sinGamma + cosGamma - platform::PlatformMath::Cos((2.0f * angleX) - gamma)) +
            (angleY * sinGamma + cosGamma - platform::PlatformMath::Cos((2.0f * angleY) - gamma)));
}

bool ComputeGtaoCombinedReference(const AmbientOcclusionReferenceInputs& inputs,
                                  const GtaoParameters& parameters, IntVec2 extent, Span<float> out,
                                  Span<uint8> uncertain) noexcept {
    if (!ValidExtent(extent) || out.Size() < TexelCount(extent) ||
        uncertain.Size() < TexelCount(extent)) {
        return false;
    }

    const RectRange range = ClippedRect(parameters, extent);
    for (int32 y = range.minY; y < range.maxY; ++y) {
        for (int32 x = range.minX; x < range.maxX; ++x) {
            bool pixelUncertain = false;
            const float value = CombinedPixel(inputs, parameters, x, y, pixelUncertain);
            const usize index = TexelIndex(extent, x, y);
            // RGBA8Unorm 저장(saturate — NaN은 0)과 같다.
            out[index] = detail::AoSaturate(value);
            uncertain[index] = pixelUncertain ? 1 : 0;
        }
    }

    return true;
}

bool ComputeGtaoSpatialFilterReference(const AmbientOcclusionReferenceInputs& inputs,
                                       const GtaoParameters& parameters, Span<const float> combined,
                                       Span<const uint8> combinedUncertain, IntVec2 extent,
                                       Span<float> out, Span<uint8> uncertain) noexcept {
    const usize count = TexelCount(extent);
    if (!ValidExtent(extent) || combined.Size() < count || out.Size() < count ||
        uncertain.Size() < count || inputs.sceneDepth.size.x != extent.x ||
        inputs.sceneDepth.size.y != extent.y ||
        (!combinedUncertain.IsEmpty() && combinedUncertain.Size() < count)) {
        return false;
    }

    // 사각형 밖(텍스처 밖 포함)은 AO·깊이 0이다(30.4절 RS7c3a — Rocks 명시 규칙).
    const auto aoAt = [&](int32 x, int32 y) noexcept {
        return InsideRect(parameters, x, y) && x < extent.x && y < extent.y
                   ? combined[TexelIndex(extent, x, y)]
                   : 0.0f;
    };
    const auto depthAt = [&](int32 x, int32 y) noexcept {
        return InsideRect(parameters, x, y) && x < extent.x && y < extent.y
                   ? detail::FetchImage(inputs.sceneDepth, x, y, 0)
                   : 0.0f;
    };
    const auto deltaFor = [](float thisZ, float m2, float m1, float p1, float p2) noexcept {
        const float c1 = math::Abs((m1 + (m1 - m2)) - thisZ);
        const float c2 = math::Abs((p1 + (p1 - p2)) - thisZ);
        return c1 < c2 ? m1 - m2 : p2 - p1;
    };

    const RectRange range = ClippedRect(parameters, extent);
    const float filterMin = static_cast<float>(GtaoFilterMin);
    for (int32 y = range.minY; y < range.maxY; ++y) {
        for (int32 x = range.minX; x < range.maxX; ++x) {
            const float thisZ = depthAt(x, y);
            const float zDiffX = deltaFor(thisZ, depthAt(x - 2, y), depthAt(x - 1, y),
                                          depthAt(x + 1, y), depthAt(x + 2, y));
            const float zDiffY = deltaFor(thisZ, depthAt(x, y - 2), depthAt(x, y - 1),
                                          depthAt(x, y + 1), depthAt(x, y + 2));
            float sumAo = 0.0f;
            float sumWeight = 0.0f;
            bool pixelUncertain = false;
            float depthBase = thisZ + (zDiffX * filterMin) + (zDiffY * filterMin);
            for (int32 dy = GtaoFilterMin; dy <= GtaoFilterMax; ++dy) {
                float planeZ = depthBase;
                for (int32 dx = GtaoFilterMin; dx <= GtaoFilterMax; ++dx) {
                    const int32 sx = x + dx;
                    const int32 sy = y + dy;
                    const float sampleAo = aoAt(sx, sy);
                    const float sampleZ = depthAt(sx, sy);
                    const float weight = 1.0f - detail::AoSaturate(math::Abs(planeZ - sampleZ) *
                                                                   GtaoSpatialDepthWeight);
                    sumAo += sampleAo * weight;
                    sumWeight += weight;
                    planeZ += zDiffX;
                    if (!combinedUncertain.IsEmpty() && InsideRect(parameters, sx, sy) &&
                        sx < extent.x && sy < extent.y &&
                        combinedUncertain[TexelIndex(extent, sx, sy)] != 0) {
                        pixelUncertain = true;
                    }
                }

                depthBase += zDiffY;
            }

            sumAo /= sumWeight;
            sumAo *= math::HalfPi<float>;
            const float power = parameters.power * GtaoPowerScale;
            const float adjusted =
                1.0f - (1.0f - platform::PlatformMath::Pow(math::Abs(sumAo), power)) *
                           parameters.intensity;
            const usize index = TexelIndex(extent, x, y);
            out[index] = detail::AoSaturate(adjusted);
            uncertain[index] = pixelUncertain ? 1 : 0;
        }
    }

    return true;
}

bool ComputeGtaoUpsampleReference(const GtaoParameters& parameters, Span<const float> input,
                                  Span<const uint8> inputUncertain, IntVec2 extent, Span<float> out,
                                  Span<uint8> uncertain) noexcept {
    const usize count = TexelCount(extent);
    if (!ValidExtent(extent) || input.Size() < count || out.Size() < count ||
        uncertain.Size() < count || (!inputUncertain.IsEmpty() && inputUncertain.Size() < count)) {
        return false;
    }

    const RectRange range = ClippedRect(parameters, extent);
    // 표본 texel은 장면 사각형으로 자른다(30.4절 RS7c3a — 사각형 = extent면 UE clamp 표본과 같다).
    const auto clampX = [&](int32 x) noexcept {
        return x < range.minX ? range.minX : (x >= range.maxX ? range.maxX - 1 : x);
    };
    const auto clampY = [&](int32 y) noexcept {
        return y < range.minY ? range.minY : (y >= range.maxY ? range.maxY - 1 : y);
    };
    const auto at = [&](int32 x, int32 y) noexcept {
        return input[TexelIndex(extent, clampX(x), clampY(y))];
    };
    // ± 0.25 texel bilinear는 가운데 0.75, 이웃 0.25다(음 방향은 lerp(이웃, 가운데, 0.75), 양
    // 방향은 lerp(가운데, 이웃, 0.25) — GPU 셰이더와 같은 lerp 순서).
    constexpr float NearWeight = 1.0f - GtaoUpsampleOffset;
    const auto axisLerp = [](float low, float high, int32 direction) noexcept {
        return direction < 0 ? detail::LerpHlsl(low, high, NearWeight)
                             : detail::LerpHlsl(low, high, GtaoUpsampleOffset);
    };
    for (int32 y = range.minY; y < range.maxY; ++y) {
        for (int32 x = range.minX; x < range.maxX; ++x) {
            // 표본은 saturate해 [0, 1]이라 1에서 시작한 min이 UE min 넷과 같다.
            float result = 1.0f;
            constexpr int32 Directions[2] = {-1, 1};
            for (const int32 sy : Directions) {
                for (const int32 sx : Directions) {
                    const int32 x0 = sx < 0 ? x - 1 : x;
                    const int32 y0 = sy < 0 ? y - 1 : y;
                    const float top = axisLerp(at(x0, y0), at(x0 + 1, y0), sx);
                    const float bottom = axisLerp(at(x0, y0 + 1), at(x0 + 1, y0 + 1), sx);
                    const float value = detail::AoSaturate(axisLerp(top, bottom, sy));
                    result = value < result ? value : result;
                }
            }

            bool pixelUncertain = false;
            if (!inputUncertain.IsEmpty()) {
                for (int32 dy = -1; dy <= 1; ++dy) {
                    for (int32 dx = -1; dx <= 1; ++dx) {
                        if (inputUncertain[TexelIndex(extent, clampX(x + dx), clampY(y + dy))] !=
                            0) {
                            pixelUncertain = true;
                        }
                    }
                }
            }

            const usize index = TexelIndex(extent, x, y);
            out[index] = result;
            uncertain[index] = pixelUncertain ? 1 : 0;
        }
    }

    return true;
}

} // namespace rocks::render
