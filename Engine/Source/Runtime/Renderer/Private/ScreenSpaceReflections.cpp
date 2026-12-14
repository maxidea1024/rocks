#include <Renderer/ScreenSpaceReflections.h>

#include "ScreenRayNoise.h"

#include <Core/Math/MathUtility.h>
#include <Platform/PlatformMath.h>
#include <Shared/VelocityLayout.h>

// screen-space 반사의 CPU 몫이다(Docs/Design/Renderer 34.2절 RS10b — 셰이더
// Deferred/ScreenSpaceReflections.rsf와 같은 식).
namespace rocks::render {

namespace {

// 판정 경계 여유다: 맞음 판정 |d + tol| − tol이 tol의 이 비율 안이거나 texel·mip 경계가 이 비율
// 안이면 GPU float와 갈릴 수 있다(CPU 참조가 그 픽셀을 경계로 표시한다).
constexpr double SsrHitMargin = 1.0e-3;
constexpr double SsrTexelMargin = 1.0e-3;
// UE Luminance 계수다.
constexpr double SsrLuminanceWeights[3] = {0.3, 0.59, 0.11};

struct SsrVec4 {
    double x = 0.0;
    double y = 0.0;
    double z = 0.0;
    double w = 0.0;
};

// 행 벡터 p·M이다(셰이더 mul(float4, M)).
SsrVec4 Mul(const SsrVec4& v, const Mat4d& m) noexcept {
    SsrVec4 out;
    double* const out4[4] = {&out.x, &out.y, &out.z, &out.w};
    const double in[4] = {v.x, v.y, v.z, v.w};
    for (int32 column = 0; column < 4; ++column) {
        double sum = 0.0;
        for (int32 row = 0; row < 4; ++row) {
            sum += in[row] * m.At(row, column);
        }

        *out4[column] = sum;
    }

    return out;
}

double SsrSaturate(double value) noexcept {
    return value < 0.0 ? 0.0 : (value > 1.0 ? 1.0 : value);
}

double Frac(double value) noexcept {
    return value - platform::PlatformMath::Floor(value);
}

double SsrLuminance(const Vec3d& color) noexcept {
    return color.x * SsrLuminanceWeights[0] + color.y * SsrLuminanceWeights[1] +
           color.z * SsrLuminanceWeights[2];
}

// texel 좌표(floor(uv × 크기)를 가장자리로 자름)와 경계 근처 여부다.
IntVec2 TexelOf(double u, double v, IntVec2 size, bool& nearEdge) noexcept {
    const double x = u * size.x;
    const double y = v * size.y;
    const double fx = Frac(x);
    const double fy = Frac(y);
    nearEdge = nearEdge || fx < SsrTexelMargin || fx > 1.0 - SsrTexelMargin ||
               fy < SsrTexelMargin || fy > 1.0 - SsrTexelMargin;
    return IntVec2(
        math::Clamp(static_cast<int32>(platform::PlatformMath::Floor(x)), 0, size.x - 1),
        math::Clamp(static_cast<int32>(platform::PlatformMath::Floor(y)), 0, size.y - 1));
}

uint32 ReverseBits(uint32 value) noexcept {
    uint32 out = 0;
    for (uint32 bit = 0; bit < 32; ++bit) {
        out = (out << 1) | ((value >> bit) & 1u);
    }

    return out;
}

// UE Rand3DPCG16이다.
void Rand3DPcg16(int32 x, int32 y, int32 z, uint32 out[2]) noexcept {
    uint32 v[3] = {static_cast<uint32>(x), static_cast<uint32>(y), static_cast<uint32>(z)};
    for (uint32& value : v) {
        value = value * 1664525u + 1013904223u;
    }

    v[0] += v[1] * v[2];
    v[1] += v[2] * v[0];
    v[2] += v[0] * v[1];
    v[0] += v[1] * v[2];
    v[1] += v[2] * v[0];
    v[2] += v[0] * v[1];
    out[0] = v[0] >> 16;
    out[1] = v[1] >> 16;
}

// UE GetTangentBasis(Frisvad) 행 X·Y·Z다.
void TangentBasis(const Vec3d& z, Vec3d basis[3]) noexcept {
    const double side = z.z >= 0.0 ? 1.0 : -1.0;
    const double a = -1.0 / (side + z.z);
    const double b = z.x * z.y * a;
    basis[0] = Vec3d(1.0 + side * a * z.x * z.x, side * b, -side * z.x);
    basis[1] = Vec3d(b, side + a * z.y * z.y, -z.y);
    basis[2] = z;
}

// UE ImportanceSampleVisibleGGX(등방, bounded VNDF)의 H다.
Vec3d SampleVisibleGgx(double e0, double e1, double alpha, const Vec3d& v) noexcept {
    const Vec3d vh = Vec3d(alpha * v.x, alpha * v.y, v.z).TryNormalize().Value();
    const double phi = 2.0 * math::Pi<double> * e0;
    const double a = SsrSaturate(alpha);
    const double s = 1.0 + platform::PlatformMath::Sqrt(v.x * v.x + v.y * v.y);
    const double a2 = a * a;
    const double s2 = s * s;
    const double k = (s2 - a2 * s2) / (s2 + a2 * v.z * v.z);
    const double z = 1.0 + (-k * vh.z - 1.0) * e1;
    const double sinTheta = platform::PlatformMath::Sqrt(SsrSaturate(1.0 - z * z));
    const Vec3d h(sinTheta * platform::PlatformMath::Cos(phi) + vh.x,
                  sinTheta * platform::PlatformMath::Sin(phi) + vh.y, z + vh.z);
    return Vec3d(alpha * h.x, alpha * h.y, h.z > 0.0 ? h.z : 0.0).TryNormalize().Value();
}

struct SsrContext {
    const ScreenSpaceReflectionSetup& setup;
    const ScreenSpaceReflectionReferenceInputs& inputs;
    bool ambiguous = false;
};

double SurfaceDepth(SsrContext& context, const Vec3d& uvz) noexcept {
    const auto& setup = context.setup;
    const IntVec2 texel =
        TexelOf(uvz.x * setup.hzbUvFactorAndInverse.z, uvz.y * setup.hzbUvFactorAndInverse.w,
                setup.rectSize, context.ambiguous);
    return context.inputs
        .deviceZ[static_cast<usize>(texel.y + setup.rectMin.y) * context.inputs.bufferSize.x +
                 texel.x + setup.rectMin.x];
}

// HZB furthest 표본(mip은 가장 가까운 정수)이다.
double HzbSample(SsrContext& context, double u, double v, double level) noexcept {
    const Span<const ScreenSpaceReflectionHzbMip> hzb = context.inputs.hzb;
    const double rounded = level + 0.5;
    const double fracLevel = Frac(rounded);
    context.ambiguous =
        context.ambiguous || fracLevel < SsrTexelMargin || fracLevel > 1.0 - SsrTexelMargin;
    const int32 mip = math::Clamp(static_cast<int32>(platform::PlatformMath::Floor(rounded)), 0,
                                  static_cast<int32>(hzb.Size()) - 1);
    const ScreenSpaceReflectionHzbMip& level0 = hzb[static_cast<usize>(mip)];
    const IntVec2 texel = TexelOf(u, v, level0.size, context.ambiguous);
    return static_cast<double>(
        level0.values[static_cast<usize>(texel.y) * level0.size.x + texel.x]);
}

// UE RayCast다. 맞으면 hit은 (viewport UV, device Z)다.
bool RayCast(SsrContext& context, const Vec3d& origin, const Vec3d& direction, double roughness,
             double sceneDepth, uint32 steps, double stepOffset, Vec3d& hit) noexcept {
    const ScreenSpaceReflectionReferenceInputs& inputs = context.inputs;
    const SsrVec4 viewDirection =
        Mul(SsrVec4{direction.x, direction.y, direction.z, 0.0}, inputs.translatedWorldToView);
    const double endDistance =
        viewDirection.z < 0.0
            ? math::Min(-ScreenSpaceReflectionEndDepthScale * sceneDepth / viewDirection.z,
                        sceneDepth)
            : sceneDepth;
    const Vec3d end = origin + direction * endDistance;
    const SsrVec4 startClip =
        Mul(SsrVec4{origin.x, origin.y, origin.z, 1.0}, inputs.translatedWorldToClip);
    const SsrVec4 endClip = Mul(SsrVec4{end.x, end.y, end.z, 1.0}, inputs.translatedWorldToClip);
    const Vec3d startScreen(startClip.x / startClip.w, startClip.y / startClip.w,
                            startClip.z / startClip.w);
    const Vec3d endScreen(endClip.x / endClip.w, endClip.y / endClip.w, endClip.z / endClip.w);
    const SsrVec4 depthOffset = Mul(SsrVec4{0.0, 0.0, endDistance, 0.0}, inputs.viewToClip);
    const SsrVec4 depthClip{startClip.x + depthOffset.x, startClip.y + depthOffset.y,
                            startClip.z + depthOffset.z, startClip.w + depthOffset.w};
    const double depthScreenZ = depthClip.z / depthClip.w;
    Vec3d step = endScreen - startScreen;
    {
        const double inverseFactor =
            0.5 * platform::PlatformMath::Sqrt(step.x * step.x + step.y * step.y);
        const double sx =
            1.0 -
            math::Max(math::Abs(step.x + startScreen.x * inverseFactor) - inverseFactor, 0.0) /
                math::Abs(step.x);
        const double sy =
            1.0 -
            math::Max(math::Abs(step.y + startScreen.y * inverseFactor) - inverseFactor, 0.0) /
                math::Abs(step.y);
        step = step * (math::Min(sx, sy) / inverseFactor);
    }

    const bool orthographic = inputs.viewToClip.At(3, 3) >= 1.0;
    const double slope = (startScreen.z - depthScreenZ) * ScreenSpaceReflectionSlopeTolerance;
    const double tolerance =
        orthographic ? math::Max(0.0, slope) : math::Max(math::Abs(step.z), slope);
    const double factorX = context.setup.hzbUvFactorAndInverse.x;
    const double factorY = context.setup.hzbUvFactorAndInverse.y;
    const Vec3d startUvz((startScreen.x * 0.5 + 0.5) * factorX,
                         (startScreen.y * -0.5 + 0.5) * factorY, startScreen.z);
    const double stepSize = 1.0 / steps;
    Vec3d stepUvz(step.x * 0.5 * factorX * stepSize, step.y * -0.5 * factorY * stepSize,
                  step.z * stepSize);
    const double compareTolerance = tolerance * stepSize;
    const bool refine = context.setup.quality == ScreenSpaceReflectionQuality::Medium;
    const Vec3d rayUvz = startUvz + stepUvz * stepOffset;
    const double levelStep = (8.0 / steps) * roughness;
    double level = ScreenSpaceReflectionStartMip;
    double lastDiff = 0.0;
    bool found = false;
    double diffs[4] = {};
    bool hits[4] = {};
    uint32 i = 0;
    for (i = 0; i < steps; i += ScreenSpaceReflectionBatchSize) {
        for (uint32 j = 0; j < ScreenSpaceReflectionBatchSize; ++j) {
            const double t = static_cast<double>(i) + static_cast<double>(j + 1);
            const double sampleZ = rayUvz.z + t * stepUvz.z;
            const double depth =
                refine && roughness < 0.4
                    ? SurfaceDepth(context, rayUvz + stepUvz * t)
                    : HzbSample(context, rayUvz.x + t * stepUvz.x, rayUvz.y + t * stepUvz.y,
                                j < 2 ? level : level + levelStep);
            diffs[j] = sampleZ - depth;
            const double margin = math::Abs(diffs[j] + compareTolerance) - compareTolerance;
            context.ambiguous =
                context.ambiguous || math::Abs(margin) < SsrHitMargin * math::Abs(compareTolerance);
            hits[j] = margin < 0.0 && depth != 0.0;
            found = found || hits[j];
        }

        level += 2.0 * levelStep;
        if (found) {
            break;
        }

        lastDiff = diffs[3];
    }

    hit = rayUvz + stepUvz * static_cast<double>(i);
    double time0ForRefine = 0.0;
    if (found) {
        double diff0 = diffs[2];
        double diff1 = diffs[3];
        double time0 = 3.0;
        if (hits[2]) {
            diff0 = diffs[1];
            diff1 = diffs[2];
            time0 = 2.0;
        }

        if (hits[1]) {
            diff0 = diffs[0];
            diff1 = diffs[1];
            time0 = 1.0;
        }

        if (hits[0]) {
            diff0 = lastDiff;
            diff1 = diffs[0];
            time0 = 0.0;
        }

        time0ForRefine = time0;
        hit = rayUvz +
              stepUvz * (static_cast<double>(i) + time0 + SsrSaturate(diff0 / (diff0 - diff1)));
    }

    if (found && refine) {
        double front = math::Max(0.015625, static_cast<double>(i) + time0ForRefine);
        double back = static_cast<double>(i) + time0ForRefine + 1.0;
        for (uint32 k = 0; k < 5; ++k) {
            const double t = 0.5 * (front + back);
            const Vec3d probe = rayUvz + stepUvz * t;
            if (probe.z < SurfaceDepth(context, probe)) {
                back = t;
            } else {
                front = t;
            }
        }
        hit = rayUvz + stepUvz * back;
        const double gap = SurfaceDepth(context, hit) - hit.z;
        found = gap >= 0.0 && gap < compareTolerance * 0.5;
    }
    hit.x *= context.setup.hzbUvFactorAndInverse.z;
    hit.y *= context.setup.hzbUvFactorAndInverse.w;
    return found;
}

double Vignette(double x, double y) noexcept {
    const double vx = SsrSaturate(math::Abs(x) * 5.0 - 4.0);
    const double vy = SsrSaturate(math::Abs(y) * 5.0 - 4.0);
    return SsrSaturate(1.0 - (vx * vx + vy * vy));
}

// 맞은 곳의 이전 색 × vignette(rgb, a)다.
void HitColor(SsrContext& context, const Vec3d& hit, Vec3d& rgb, double& alpha) noexcept {
    const ScreenSpaceReflectionSetup& setup = context.setup;
    const ScreenSpaceReflectionReferenceInputs& inputs = context.inputs;
    const double screenX = hit.x * 2.0 - 1.0;
    const double screenY = 1.0 - hit.y * 2.0;
    const SsrVec4 prevClip = Mul(SsrVec4{screenX, screenY, hit.z, 1.0}, setup.clipToPrevClip);
    double prevX = prevClip.x / prevClip.w;
    double prevY = prevClip.y / prevClip.w;
    if (!setup.velocityMissing && !inputs.velocity.IsEmpty()) {
        const double bufferU = (setup.rectMin.x + hit.x * setup.rectSize.x) / inputs.bufferSize.x;
        const double bufferV = (setup.rectMin.y + hit.y * setup.rectSize.y) / inputs.bufferSize.y;
        const IntVec2 texel = TexelOf(bufferU, bufferV, inputs.bufferSize, context.ambiguous);
        const Vec2& encoded =
            inputs.velocity[static_cast<usize>(texel.y) * inputs.bufferSize.x + texel.x];
        if (encoded.x < VelocityNotWrittenMarker) {
            prevX = screenX + 2.0 * encoded.x;
            prevY = screenY - 2.0 * encoded.y;
        }
    }

    const double prevU = prevX * setup.prevScaleBias.x + setup.prevScaleBias.z;
    const double prevV = prevY * setup.prevScaleBias.y + setup.prevScaleBias.w;
    const double vignette = math::Min(Vignette(screenX, screenY), Vignette(prevX, prevY));
    const IntVec2 texel = TexelOf(prevU, prevV, inputs.historySize, context.ambiguous);
    Vec3d color = inputs.history[static_cast<usize>(texel.y) * inputs.historySize.x + texel.x];
    if (setup.quality == ScreenSpaceReflectionQuality::Medium) {
        const double dx = 0.5 / inputs.historySize.x;
        const double dy = 0.5 / inputs.historySize.y;
        const double fx = Frac(prevU * inputs.historySize.x - 0.5);
        const double fy = Frac(prevV * inputs.historySize.y - 0.5);
        const auto sample = [&](double u, double v) noexcept {
            const IntVec2 p = TexelOf(u, v, inputs.historySize, context.ambiguous);
            return inputs.history[static_cast<usize>(p.y) * inputs.historySize.x + p.x];
        };
        const Vec3d top =
            sample(prevU - dx, prevV - dy) * (1.0 - fx) + sample(prevU + dx, prevV - dy) * fx;
        const Vec3d bottom =
            sample(prevU - dx, prevV + dy) * (1.0 - fx) + sample(prevU + dx, prevV + dy) * fx;
        color = top * (1.0 - fy) + bottom * fy;
    }
    rgb =
        Vec3d(math::Max(color.x, 0.0), math::Max(color.y, 0.0), math::Max(color.z, 0.0)) * vignette;
    alpha = vignette;
}

} // namespace

ScreenSpaceReflectionQuality SelectScreenSpaceReflectionQuality(const PostSettings& post,
                                                                uint32 cvarQuality) noexcept {
    // 반사 방식 None이면 SSR이 없다(UE ReflectionMethod != None — 35.2절 RS11a).
    if (cvarQuality == 0 || post.reflectionMethod == ReflectionMethod::None ||
        !(post.screenSpaceReflectionIntensity >= ScreenSpaceReflectionMinIntensity)) {
        return ScreenSpaceReflectionQuality::Off;
    }

    const uint32 cvar = math::Min(cvarQuality, MaxScreenSpaceReflectionQuality);
    const float quality = post.screenSpaceReflectionQuality;
    if (quality >= ScreenSpaceReflectionEpicThreshold && cvar >= 4) {
        return ScreenSpaceReflectionQuality::Epic;
    }

    if (quality >= ScreenSpaceReflectionHighThreshold && cvar >= 3) {
        return ScreenSpaceReflectionQuality::High;
    }

    if (quality >= ScreenSpaceReflectionMediumThreshold && cvar >= 2) {
        return ScreenSpaceReflectionQuality::Medium;
    }

    return ScreenSpaceReflectionQuality::Low;
}

ScreenSpaceReflectionSettings
ScreenSpaceReflectionSettingsOf(ScreenSpaceReflectionQuality quality) noexcept {
    switch (quality) {
    case ScreenSpaceReflectionQuality::Low:
        return ScreenSpaceReflectionSettings{8, 1, false};
    case ScreenSpaceReflectionQuality::Medium:
        return ScreenSpaceReflectionSettings{16, 1, false};
    case ScreenSpaceReflectionQuality::High:
        return ScreenSpaceReflectionSettings{8, 4, true};
    case ScreenSpaceReflectionQuality::Epic:
        return ScreenSpaceReflectionSettings{12, 12, true};
    case ScreenSpaceReflectionQuality::Off:
        break;
    }

    return ScreenSpaceReflectionSettings{};
}

ScreenSpaceReflectionSetup ComputeScreenSpaceReflectionSetup(
    ScreenSpaceReflectionQuality quality, const PostSettings& post, const Mat4d& clipToPrevClip,
    IntVec2 rectMin, IntVec2 rectSize, IntVec2 hzbSize, IntVec2 historySize, IntVec2 historyRectMin,
    IntVec2 historyRectSize, float preExposureCorrection, bool velocityMissing) noexcept {
    ScreenSpaceReflectionSetup setup;
    setup.quality = quality;
    setup.clipToPrevClip = clipToPrevClip;
    setup.rectMin = rectMin;
    setup.rectSize = rectSize;
    setup.intensity = static_cast<float>(
        SsrSaturate(static_cast<double>(post.screenSpaceReflectionIntensity) * 0.01));
    const float maxRoughness =
        math::Clamp(post.screenSpaceReflectionMaxRoughness, ScreenSpaceReflectionMinMaxRoughness,
                    ScreenSpaceReflectionMaxMaxRoughness);
    setup.roughnessMaskScale =
        -2.0f / maxRoughness *
        (static_cast<uint8>(quality) < static_cast<uint8>(ScreenSpaceReflectionQuality::High)
             ? ScreenSpaceReflectionLowQualityFadeScale
             : 1.0f);
    setup.preExposureCorrection = preExposureCorrection;
    setup.velocityMissing = velocityMissing;
    const float extentX = static_cast<float>(historySize.x > 0 ? historySize.x : 1);
    const float extentY = static_cast<float>(historySize.y > 0 ? historySize.y : 1);
    const float halfX = static_cast<float>(historyRectSize.x) * 0.5f;
    const float halfY = static_cast<float>(historyRectSize.y) * 0.5f;
    setup.prevScaleBias = Vec4(halfX / extentX, -halfY / extentY,
                               (halfX + static_cast<float>(historyRectMin.x)) / extentX,
                               (halfY + static_cast<float>(historyRectMin.y)) / extentY);
    const float factorX = static_cast<float>(rectSize.x) / (2.0f * static_cast<float>(hzbSize.x));
    const float factorY = static_cast<float>(rectSize.y) / (2.0f * static_cast<float>(hzbSize.y));
    setup.hzbUvFactorAndInverse = Vec4(factorX, factorY, 1.0f / factorX, 1.0f / factorY);
    return setup;
}

ScreenSpaceReflectionConstants ToShader(const ScreenSpaceReflectionSetup& setup) noexcept {
    ScreenSpaceReflectionConstants constants;
    for (int32 row = 0; row < 4; ++row) {
        for (int32 column = 0; column < 4; ++column) {
            constants.clipToPrevClip.m[row][column] =
                static_cast<float>(setup.clipToPrevClip.At(row, column));
        }
    }

    constants.prevScaleBias = {setup.prevScaleBias.x, setup.prevScaleBias.y, setup.prevScaleBias.z,
                               setup.prevScaleBias.w};
    constants.hzbUvFactor = {setup.hzbUvFactorAndInverse.x, setup.hzbUvFactorAndInverse.y,
                             setup.hzbUvFactorAndInverse.z, setup.hzbUvFactorAndInverse.w};
    constants.parameters = {setup.intensity, setup.roughnessMaskScale, setup.preExposureCorrection,
                            setup.velocityMissing ? 1.0f : 0.0f};
    constants.rect = {setup.rectMin.x, setup.rectMin.y, setup.rectSize.x, setup.rectSize.y};
    return constants;
}

bool ComputeScreenSpaceReflectionReference(const ScreenSpaceReflectionSetup& setup,
                                           const ScreenSpaceReflectionReferenceInputs& inputs,
                                           Span<Vec4> out, Span<uint8> ambiguous) noexcept {
    const usize count = static_cast<usize>(inputs.bufferSize.x) * inputs.bufferSize.y;
    const usize historyCount = static_cast<usize>(inputs.historySize.x) * inputs.historySize.y;
    if (out.Size() != count || ambiguous.Size() != count || inputs.deviceZ.Size() != count ||
        inputs.surfaces.Size() != count || inputs.history.Size() != historyCount ||
        historyCount == 0 || inputs.hzb.IsEmpty() ||
        (!inputs.velocity.IsEmpty() && inputs.velocity.Size() != count)) {
        return false;
    }

    for (const ScreenSpaceReflectionHzbMip& mip : inputs.hzb) {
        if (mip.values.Size() != static_cast<usize>(mip.size.x) * mip.size.y) {
            return false;
        }
    }

    const ScreenSpaceReflectionSettings settings = ScreenSpaceReflectionSettingsOf(setup.quality);
    for (usize index = 0; index < count; ++index) {
        out[index] = Vec4();
        ambiguous[index] = 0;
    }

    for (int32 y = setup.rectMin.y; y < setup.rectMin.y + setup.rectSize.y; ++y) {
        for (int32 x = setup.rectMin.x; x < setup.rectMin.x + setup.rectSize.x; ++x) {
            const usize index = static_cast<usize>(y) * inputs.bufferSize.x + x;
            const double deviceZ = inputs.deviceZ[index];
            const ScreenSpaceReflectionSurface& surface = inputs.surfaces[index];
            const double roughness = surface.roughness;
            const double fade = math::Min(roughness * setup.roughnessMaskScale + 2.0, 1.0);
            if (!(deviceZ > 0.0) || fade <= 0.0 || !surface.valid || settings.steps == 0) {
                continue;
            }

            SsrContext context{setup, inputs};
            const double svX = x + 0.5;
            const double svY = y + 0.5;
            const double viewU = (svX - setup.rectMin.x) / setup.rectSize.x;
            const double viewV = (svY - setup.rectMin.y) / setup.rectSize.y;
            const SsrVec4 homogeneous =
                Mul(SsrVec4{viewU * 2.0 - 1.0, 1.0 - viewV * 2.0, deviceZ, 1.0},
                    inputs.clipToTranslatedWorld);
            const Vec3d position(homogeneous.x / homogeneous.w, homogeneous.y / homogeneous.w,
                                 homogeneous.z / homogeneous.w);
            const double sceneDepth =
                Mul(SsrVec4{position.x, position.y, position.z, 1.0}, inputs.translatedWorldToView)
                    .z;
            const bool orthographic = inputs.viewToClip.At(3, 3) >= 1.0;
            const Vec3d forward(inputs.translatedWorldToView.At(0, 2),
                                inputs.translatedWorldToView.At(1, 2),
                                inputs.translatedWorldToView.At(2, 2));
            const Vec3d v = orthographic ? -forward : (-position).TryNormalize().Value();
            const Vec3d n = surface.normal;
            const double alpha = roughness * roughness;
            const double stepOffset =
                setup.quality == ScreenSpaceReflectionQuality::Medium
                    ? 0.0
                    : static_cast<double>(detail::ScreenRayInterleavedGradientNoise(
                          static_cast<float>(svX), static_cast<float>(svY),
                          inputs.frameIndexMod8)) -
                          0.5;
            const Vec3d mirror = n * (2.0 * Dot(v, n)) - v;
            uint32 steps = settings.steps;
            uint32 rays = settings.rays;
            Vec3d rgb;
            double a = 0.0;
            if (rays > 1) {
                uint32 random[2] = {};
                Rand3DPcg16(x, y, static_cast<int32>(inputs.frameIndexMod8), random);
                Vec3d basis[3];
                TangentBasis(n, basis);
                const Vec3d tangentV(Dot(basis[0], v), Dot(basis[1], v), Dot(basis[2], v));
                const bool isMirror = roughness < ScreenSpaceReflectionMirrorRoughness;
                if (isMirror) {
                    steps = math::Min(steps * rays, ScreenSpaceReflectionMaxMirrorSteps);
                    rays = 1;
                }

                for (uint32 ray = 0; ray < rays; ++ray) {
                    const double e0 = Frac(static_cast<double>(ray) / rays +
                                           static_cast<double>(random[0]) * (1.0 / 65536.0));
                    const double e1 =
                        static_cast<double>((ReverseBits(ray) >> 16) ^ random[1]) * (1.0 / 65536.0);
                    const Vec3d local = SampleVisibleGgx(e0, e1, alpha, tangentV);
                    const Vec3d h = basis[0] * local.x + basis[1] * local.y + basis[2] * local.z;
                    Vec3d l = h * (2.0 * Dot(v, h)) - v;
                    if (isMirror) {
                        l = mirror;
                    }

                    Vec3d hit;
                    if (RayCast(context, position, l, roughness, sceneDepth, steps, stepOffset,
                                hit)) {
                        Vec3d sampleRgb;
                        double sampleA = 0.0;
                        HitColor(context, hit, sampleRgb, sampleA);
                        const double scale = 1.0 / (1.0 + SsrLuminance(sampleRgb));
                        rgb = rgb + sampleRgb * scale;
                        a += sampleA;
                    }
                }

                rgb = rgb * (1.0 / rays);
                a /= rays;
                rgb = rgb * (1.0 / (1.0 - SsrLuminance(rgb)));
            } else {
                Vec3d hit;
                if (RayCast(context, position, mirror, roughness, sceneDepth, steps, stepOffset,
                            hit)) {
                    HitColor(context, hit, rgb, a);
                    if (setup.quality == ScreenSpaceReflectionQuality::Medium) {
                        const double du = (hit.x - viewU) * alpha;
                        const double dv = (hit.y - viewV) * alpha;
                        const double confidence = 1.0 / (1.0 + 2400.0 * (du * du + dv * dv));
                        rgb = rgb * confidence;
                        a *= confidence;
                    }
                }
            }

            const double scale = fade * setup.intensity;
            rgb = rgb * (scale * setup.preExposureCorrection);
            a *= scale;
            out[index] = Vec4(static_cast<float>(rgb.x), static_cast<float>(rgb.y),
                              static_cast<float>(rgb.z), static_cast<float>(a));
            ambiguous[index] = context.ambiguous ? 1 : 0;
        }
    }

    return true;
}

float ForwardScreenSpaceReflectionIntensityOf(ScreenSpaceReflectionQuality quality,
                                              const PostSettings& post, float runtimeIntensity,
                                              bool temporalAA) noexcept {
    if (quality == ScreenSpaceReflectionQuality::Off || runtimeIntensity == 0.0f) {
        return 0.0f;
    }

    const float scale = runtimeIntensity >= 0.0f ? runtimeIntensity : 1.0f;
    float intensity = static_cast<float>(
        SsrSaturate(static_cast<double>(post.screenSpaceReflectionIntensity * 0.01f * scale)));
    if (!temporalAA && runtimeIntensity < 0.0f) {
        intensity = math::Min(intensity, ForwardScreenSpaceReflectionNonTemporalIntensity);
    }

    return intensity;
}

ForwardScreenSpaceReflectionSetup ComputeForwardScreenSpaceReflectionSetup(
    const ForwardScreenSpaceReflectionSetupInputs& inputs) noexcept {
    ForwardScreenSpaceReflectionSetup setup;
    setup.clipToPrevClip = inputs.clipToPrevClip;
    const bool sized = inputs.hzbViewSize.x > 0 && inputs.hzbViewSize.y > 0 &&
                       inputs.hzbSize.x > 0 && inputs.hzbSize.y > 0 && inputs.historyExtent.x > 0 &&
                       inputs.historyExtent.y > 0 && inputs.historyRectSize.x > 0 &&
                       inputs.historyRectSize.y > 0 && inputs.historyPreExposure > 0.0f &&
                       inputs.post != nullptr;
    if (!sized) {
        return setup;
    }

    setup.intensity = inputs.intensity;
    setup.inversePrevPreExposure = 1.0f / inputs.historyPreExposure;
    setup.roughnessCutoff = ForwardScreenSpaceReflectionCutoffScale *
                            math::Clamp(inputs.post->screenSpaceReflectionMaxRoughness,
                                        ScreenSpaceReflectionMinMaxRoughness,
                                        ForwardScreenSpaceReflectionMaxRoughnessLimit);
    setup.fadeScale = 2.0f / setup.roughnessCutoff;
    setup.noiseIndex =
        inputs.temporalAA
            ? static_cast<uint32>(inputs.frameIndex % ForwardScreenSpaceReflectionNoiseCycle)
            : 0u;
    const float extentX = static_cast<float>(inputs.historyExtent.x);
    const float extentY = static_cast<float>(inputs.historyExtent.y);
    const float halfX = static_cast<float>(inputs.historyRectSize.x) * 0.5f;
    const float halfY = static_cast<float>(inputs.historyRectSize.y) * 0.5f;
    const float minX = static_cast<float>(inputs.historyRectMin.x);
    const float minY = static_cast<float>(inputs.historyRectMin.y);
    setup.prevScaleBias =
        Vec4(halfX / extentX, -halfY / extentY, (halfX + minX) / extentX, (halfY + minY) / extentY);
    setup.prevUvMinMax =
        Vec4((minX + 0.5f) / extentX, (minY + 0.5f) / extentY,
             (minX + static_cast<float>(inputs.historyRectSize.x) - 0.5f) / extentX,
             (minY + static_cast<float>(inputs.historyRectSize.y) - 0.5f) / extentY);
    const float factorX =
        static_cast<float>(inputs.hzbViewSize.x) / (2.0f * static_cast<float>(inputs.hzbSize.x));
    const float factorY =
        static_cast<float>(inputs.hzbViewSize.y) / (2.0f * static_cast<float>(inputs.hzbSize.y));
    setup.hzbUvFactorAndInverse = Vec4(factorX, factorY, 1.0f / factorX, 1.0f / factorY);
    return setup;
}

ForwardScreenSpaceReflectionConstants
ToShader(const ForwardScreenSpaceReflectionSetup& setup) noexcept {
    ForwardScreenSpaceReflectionConstants constants;
    for (int32 row = 0; row < 4; ++row) {
        for (int32 column = 0; column < 4; ++column) {
            constants.forwardSsrClipToPrevClip.m[row][column] =
                static_cast<float>(setup.clipToPrevClip.At(row, column));
        }
    }

    constants.forwardSsrPrevScaleBias = {setup.prevScaleBias.x, setup.prevScaleBias.y,
                                         setup.prevScaleBias.z, setup.prevScaleBias.w};
    constants.forwardSsrPrevUvMinMax = {setup.prevUvMinMax.x, setup.prevUvMinMax.y,
                                        setup.prevUvMinMax.z, setup.prevUvMinMax.w};
    constants.forwardSsrHzbUvFactor = {setup.hzbUvFactorAndInverse.x, setup.hzbUvFactorAndInverse.y,
                                       setup.hzbUvFactorAndInverse.z,
                                       setup.hzbUvFactorAndInverse.w};
    constants.forwardSsrIntensity = {setup.intensity, setup.inversePrevPreExposure,
                                     setup.roughnessCutoff, setup.fadeScale};
    constants.forwardSsrControl = {setup.noiseIndex, 0u, 0u, 0u};
    return constants;
}

bool ComputeForwardScreenSpaceReflectionReference(
    const ForwardScreenSpaceReflectionSetup& setup,
    const ForwardScreenSpaceReflectionReferenceInputs& inputs, Span<Vec4> out,
    Span<uint8> ambiguous) noexcept {
    const usize count = static_cast<usize>(inputs.bufferSize.x) * inputs.bufferSize.y;
    const usize historyCount = static_cast<usize>(inputs.historySize.x) * inputs.historySize.y;
    if (count == 0 || out.Size() != count || ambiguous.Size() != count ||
        inputs.surfaces.Size() != count || inputs.history.Size() != historyCount ||
        historyCount == 0 || inputs.hzb.IsEmpty()) {
        return false;
    }

    for (const ScreenSpaceReflectionHzbMip& mip : inputs.hzb) {
        if (mip.values.Size() != static_cast<usize>(mip.size.x) * mip.size.y) {
            return false;
        }
    }

    // RS10b 추적(RayCast)을 그대로 쓴다: HZB 배율만 담은 setup과 행렬·HZB·history만 담은 입력이다.
    ScreenSpaceReflectionSetup traceSetup;
    traceSetup.hzbUvFactorAndInverse = setup.hzbUvFactorAndInverse;
    ScreenSpaceReflectionReferenceInputs traceInputs;
    traceInputs.bufferSize = inputs.bufferSize;
    traceInputs.hzb = inputs.hzb;
    traceInputs.historySize = inputs.historySize;
    traceInputs.translatedWorldToView = inputs.translatedWorldToView;
    traceInputs.translatedWorldToClip = inputs.translatedWorldToClip;
    traceInputs.viewToClip = inputs.viewToClip;
    for (int32 y = 0; y < inputs.bufferSize.y; ++y) {
        for (int32 x = 0; x < inputs.bufferSize.x; ++x) {
            const usize index = static_cast<usize>(y) * inputs.bufferSize.x + x;
            out[index] = Vec4();
            ambiguous[index] = 0;
            const ForwardScreenSpaceReflectionSurface& surface = inputs.surfaces[index];
            const double roughness = surface.roughness;
            if (!surface.valid || !(setup.intensity > 0.0f) || roughness > setup.roughnessCutoff) {
                continue;
            }

            SsrContext context{traceSetup, traceInputs};
            const double alpha = roughness * roughness;
            const Vec3d n = surface.normal;
            const Vec3d v = surface.cameraVector;
            const Vec3d mirror = n * (2.0 * Dot(v, n)) - v;
            const double weight =
                (1.0 - alpha) * (platform::PlatformMath::Sqrt(1.0 - alpha) + alpha);
            const Vec3d direction = n + (mirror - n) * weight;
            const double stepOffset =
                static_cast<double>(detail::ScreenRayInterleavedGradientNoise(
                    static_cast<float>(x + 0.5), static_cast<float>(y + 0.5), setup.noiseIndex)) -
                0.5;
            const Vec3d& position = surface.position;
            const double sceneDepth =
                Mul(SsrVec4{position.x, position.y, position.z, 1.0}, inputs.translatedWorldToView)
                    .z;
            Vec3d hit;
            if (RayCast(context, position, direction, roughness, sceneDepth,
                        ForwardScreenSpaceReflectionSteps, stepOffset, hit)) {
                const double screenX = hit.x * 2.0 - 1.0;
                const double screenY = 1.0 - hit.y * 2.0;
                const SsrVec4 prevClip =
                    Mul(SsrVec4{screenX, screenY, hit.z, 1.0}, setup.clipToPrevClip);
                const double prevX = prevClip.x / prevClip.w;
                const double prevY = prevClip.y / prevClip.w;
                const double vignette =
                    math::Min(Vignette(screenX, screenY), Vignette(prevX, prevY));
                const double u = math::Clamp(prevX * setup.prevScaleBias.x + setup.prevScaleBias.z,
                                             static_cast<double>(setup.prevUvMinMax.x),
                                             static_cast<double>(setup.prevUvMinMax.z));
                const double v2 = math::Clamp(prevY * setup.prevScaleBias.y + setup.prevScaleBias.w,
                                              static_cast<double>(setup.prevUvMinMax.y),
                                              static_cast<double>(setup.prevUvMinMax.w));
                const IntVec2 texel = TexelOf(u, v2, inputs.historySize, context.ambiguous);
                const Vec3d color =
                    inputs.history[static_cast<usize>(texel.y) * inputs.historySize.x + texel.x];
                const double fade = SsrSaturate(2.0 - setup.fadeScale * roughness);
                const double scale = vignette * setup.intensity * fade;
                const Vec3d rgb = Vec3d(math::Max(color.x, 0.0), math::Max(color.y, 0.0),
                                        math::Max(color.z, 0.0)) *
                                  (scale * setup.inversePrevPreExposure);
                out[index] = Vec4(static_cast<float>(rgb.x), static_cast<float>(rgb.y),
                                  static_cast<float>(rgb.z), static_cast<float>(scale));
            }

            ambiguous[index] = context.ambiguous ? 1 : 0;
        }
    }

    return true;
}

} // namespace rocks::render
