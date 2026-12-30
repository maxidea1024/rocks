#include <Renderer/ScreenSpaceReflectionsTemporal.h>

#include <Core/Math/MathUtility.h>
#include <Platform/Memory.h>
#include <Platform/PlatformMath.h>
#include <Shared/VelocityLayout.h>

// SSR 시간 필터의 상수와 CPU 참조다(Docs/Design/Renderer 34.2절 RS10c). 식은
// Engine/Shaders/Private/Deferred/ScreenSpaceReflectionsTemporal.rsf와 같다 — 바꾸면 둘 다 바꾼다.
namespace rocks::render {

namespace {

// half 최댓값과 RGBA16Float 양자화 오차(가수 10 bit)·Rand16ToFloat 배율·float 가수 bit다.
constexpr float SsrTemporalMaxHalf = 65504.0f;
constexpr float SsrTemporalQuantizationError = 1.0f / 1024.0f;
constexpr float SsrTemporalRand16Scale = 1.0f / 65536.0f;
constexpr uint32 SsrTemporalMantissaMask = 0x007FFFFFu;
// + 모양 다섯 offset(위, 왼쪽, 가운데, 오른쪽, 아래 — 셰이더 SsrTemporalPlus)이다.
constexpr int32 SsrTemporalPlus[5][2] = {{0, -1}, {-1, 0}, {0, 0}, {1, 0}, {0, 1}};
constexpr uint32 SsrTemporalCenterTap = 2;

struct SsrTemporalColor {
    float v[4] = {};
};

float SsrTemporalSaturate(float value) noexcept {
    return value > 0.0f ? (value < 1.0f ? value : 1.0f) : 0.0f;
}

SsrTemporalColor SsrTemporalToYCoCg(const Vec4& color) noexcept {
    SsrTemporalColor out;
    out.v[0] = color.x + 2.0f * color.y + color.z;
    out.v[1] = 2.0f * color.x - 2.0f * color.z;
    out.v[2] = -color.x + 2.0f * color.y - color.z;
    out.v[3] = color.w;
    return out;
}

// UE RandomPCG.ush Rand3DPCG16의 x다.
uint32 SsrTemporalRandom(int32 x, int32 y, int32 z) noexcept {
    uint32 v[3] = {static_cast<uint32>(x), static_cast<uint32>(y), static_cast<uint32>(z)};
    for (uint32& value : v) {
        value = value * 1664525u + 1013904223u;
    }

    for (uint32 round = 0; round < 2; ++round) {
        v[0] += v[1] * v[2];
        v[1] += v[2] * v[0];
        v[2] += v[0] * v[1];
    }

    return v[0] >> 16u;
}

// 텍스처 가장자리 clamp bilinear(셰이더 PostLoadBilinear)다.
Vec4 SsrTemporalBilinear(Span<const Vec4> texels, IntVec2 size, float u, float v) noexcept {
    const float px = u * static_cast<float>(size.x) - 0.5f;
    const float py = v * static_cast<float>(size.y) - 0.5f;
    const float bx = platform::PlatformMath::Floor(px);
    const float by = platform::PlatformMath::Floor(py);
    const float fx = px - bx;
    const float fy = py - by;
    const auto at = [&](int32 x, int32 y) noexcept {
        x = math::Clamp(x, 0, size.x - 1);
        y = math::Clamp(y, 0, size.y - 1);
        return texels[static_cast<usize>(y) * size.x + x];
    };
    const int32 x0 = static_cast<int32>(bx);
    const int32 y0 = static_cast<int32>(by);
    const auto lerp4 = [](const Vec4& a, const Vec4& b, float t) noexcept {
        return Vec4(a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t, a.z + (b.z - a.z) * t,
                    a.w + (b.w - a.w) * t);
    };
    const Vec4 top = lerp4(at(x0, y0), at(x0 + 1, y0), fx);
    const Vec4 bottom = lerp4(at(x0, y0 + 1), at(x0 + 1, y0 + 1), fx);
    return lerp4(top, bottom, fy);
}

} // namespace

ScreenSpaceReflectionTemporalSetup ComputeScreenSpaceReflectionTemporalSetup(
    const ScreenSpaceReflectionTemporalSetupInputs& inputs) noexcept {
    ScreenSpaceReflectionTemporalSetup setup;
    setup.clipToPrevClip = inputs.clipToPrevClip;
    setup.rectMin = inputs.rectMin;
    setup.rectSize = inputs.rectSize;
    setup.jitter = inputs.jitter;
    setup.frameIndexMod8 =
        static_cast<uint32>(inputs.frameIndex % ScreenSpaceReflectionTemporalFrameCycle);
    setup.oneOverPreExposure = inputs.preExposure > 0.0f ? 1.0f / inputs.preExposure : 1.0f;
    const bool history = inputs.historyPresent && inputs.historyRectSize.x > 0 &&
                         inputs.historyRectSize.y > 0 && inputs.historyExtent.x > 0 &&
                         inputs.historyExtent.y > 0 && inputs.preExposure > 0.0f &&
                         inputs.historyPreExposure > 0.0f;
    if (history) {
        const float extentX = static_cast<float>(inputs.historyExtent.x);
        const float extentY = static_cast<float>(inputs.historyExtent.y);
        const float rectX = static_cast<float>(inputs.historyRectSize.x);
        const float rectY = static_cast<float>(inputs.historyRectSize.y);
        const float inverseX = 1.0f / extentX;
        const float inverseY = 1.0f / extentY;
        setup.historyUv =
            Vec4(rectX * 0.5f * inverseX, -rectY * 0.5f * inverseY,
                 (rectX * 0.5f + static_cast<float>(inputs.historyRectMin.x)) * inverseX,
                 (rectY * 0.5f + static_cast<float>(inputs.historyRectMin.y)) * inverseY);
        setup.screenPosAbsMax = Vec2(1.0f - 1.0f / rectX, 1.0f - 1.0f / rectY);
        setup.historyPreExposureCorrection = inputs.preExposure / inputs.historyPreExposure;
    } else {
        setup.historyUv = Vec4(1.0f, 1.0f, 1.0f, 1.0f);
        setup.screenPosAbsMax = Vec2(0.0f, 0.0f);
        setup.flags |= ScreenSpaceReflectionTemporalFlagCut;
    }

    if (inputs.velocityMissing) {
        setup.flags |= ScreenSpaceReflectionTemporalFlagNoVelocity;
    }

    if (inputs.exposurePresent) {
        setup.flags |= ScreenSpaceReflectionTemporalFlagExposure;
    }

    return setup;
}

ScreenSpaceReflectionTemporalConstants
ToShader(const ScreenSpaceReflectionTemporalSetup& setup) noexcept {
    ScreenSpaceReflectionTemporalConstants constants;
    for (int32 row = 0; row < 4; ++row) {
        for (int32 column = 0; column < 4; ++column) {
            constants.clipToPrevClip.m[row][column] =
                static_cast<float>(setup.clipToPrevClip.At(row, column));
        }
    }

    constants.historyUv = {setup.historyUv.x, setup.historyUv.y, setup.historyUv.z,
                           setup.historyUv.w};
    constants.parameters = {setup.screenPosAbsMax.x, setup.screenPosAbsMax.y,
                            setup.historyPreExposureCorrection, setup.oneOverPreExposure};
    constants.control = {setup.jitter.x, setup.jitter.y, static_cast<float>(setup.frameIndexMod8),
                         static_cast<float>(setup.flags)};
    constants.rect = {setup.rectMin.x, setup.rectMin.y, setup.rectSize.x, setup.rectSize.y};
    return constants;
}

bool ComputeScreenSpaceReflectionTemporalReference(
    const ScreenSpaceReflectionTemporalSetup& setup,
    const ScreenSpaceReflectionTemporalReferenceInputs& inputs, Span<Vec4> out) noexcept {
    const usize count = static_cast<usize>(inputs.extent.x) * inputs.extent.y;
    const bool cut = (setup.flags & ScreenSpaceReflectionTemporalFlagCut) != 0u;
    const bool hasVelocity = (setup.flags & ScreenSpaceReflectionTemporalFlagNoVelocity) == 0u;
    const usize historyCount = static_cast<usize>(inputs.historyExtent.x) * inputs.historyExtent.y;
    if (count == 0 || out.Size() != count || inputs.reflections.Size() != count ||
        inputs.deviceZ.Size() != count || (hasVelocity && inputs.velocity.Size() != count) ||
        (!cut && (historyCount == 0 || inputs.history.Size() != historyCount)) ||
        setup.rectSize.x <= 0 || setup.rectSize.y <= 0 || setup.rectMin.x < 0 ||
        setup.rectMin.y < 0 || setup.rectMin.x + setup.rectSize.x > inputs.extent.x ||
        setup.rectMin.y + setup.rectSize.y > inputs.extent.y) {
        return false;
    }

    for (Vec4& value : out) {
        value = Vec4(0.0f, 0.0f, 0.0f, 0.0f);
    }

    // + 모양 가중치(exp(−2.29 |o − jitter|²)를 다섯으로 정규화)다.
    float weights[5];
    float weightSum = 0.0f;
    for (uint32 tap = 0; tap < 5; ++tap) {
        const float dx = static_cast<float>(SsrTemporalPlus[tap][0]) - setup.jitter.x;
        const float dy = static_cast<float>(SsrTemporalPlus[tap][1]) - setup.jitter.y;
        weights[tap] = platform::PlatformMath::Exp(-ScreenSpaceReflectionTemporalGaussianScale *
                                                   (dx * dx + dy * dy));
        weightSum += weights[tap];
    }

    const float exposureLookup =
        (setup.flags & ScreenSpaceReflectionTemporalFlagExposure) != 0u ? inputs.exposure : 1.0f;
    const float exposureScale = exposureLookup * setup.oneOverPreExposure;
    const float rectX = static_cast<float>(setup.rectSize.x);
    const float rectY = static_cast<float>(setup.rectSize.y);
    const int32 maxX = setup.rectMin.x + setup.rectSize.x - 1;
    const int32 maxY = setup.rectMin.y + setup.rectSize.y - 1;
    const Mat4d& m = setup.clipToPrevClip;
    for (int32 y = setup.rectMin.y; y <= maxY; ++y) {
        for (int32 x = setup.rectMin.x; x <= maxX; ++x) {
            const usize index = static_cast<usize>(y) * inputs.extent.x + x;
            const float u =
                (static_cast<float>(x) + 0.5f - static_cast<float>(setup.rectMin.x)) / rectX;
            const float v =
                (static_cast<float>(y) + 0.5f - static_cast<float>(setup.rectMin.y)) / rectY;
            const float screenX = u * 2.0f - 1.0f;
            const float screenY = 1.0f - v * 2.0f;
            const float depth = inputs.deviceZ[index];
            const float clip[4] = {screenX, screenY, depth, 1.0f};
            float prev[4] = {};
            for (int32 column = 0; column < 4; ++column) {
                for (int32 row = 0; row < 4; ++row) {
                    prev[column] += clip[row] * static_cast<float>(m.At(row, column));
                }
            }

            float backX = screenX - prev[0] / prev[3];
            float backY = screenY - prev[1] / prev[3];
            if (hasVelocity && inputs.velocity[index].x < VelocityNotWrittenMarker) {
                backX = -2.0f * inputs.velocity[index].x;
                backY = 2.0f * inputs.velocity[index].y;
            }

            const float historyBlur =
                SsrTemporalSaturate(platform::PlatformMath::Abs(backX * rectX) *
                                        ScreenSpaceReflectionTemporalHistoryBlurScale +
                                    platform::PlatformMath::Abs(backY * rectY) *
                                        ScreenSpaceReflectionTemporalHistoryBlurScale);
            float historyX = screenX - backX;
            float historyY = screenY - backY;
            const bool offScreen = math::Max(platform::PlatformMath::Abs(historyX),
                                             platform::PlatformMath::Abs(historyY)) >= 1.0f;

            SsrTemporalColor neighbors[5];
            SsrTemporalColor filtered;
            for (uint32 tap = 0; tap < 5; ++tap) {
                const int32 sx = math::Clamp(x + SsrTemporalPlus[tap][0], setup.rectMin.x, maxX);
                const int32 sy = math::Clamp(y + SsrTemporalPlus[tap][1], setup.rectMin.y, maxY);
                neighbors[tap] = SsrTemporalToYCoCg(
                    inputs.reflections[static_cast<usize>(sy) * inputs.extent.x + sx]);
                const float weight = weights[tap] / weightSum;
                for (uint32 c = 0; c < 4; ++c) {
                    filtered.v[c] += weight * neighbors[tap].v[c];
                }
            }

            SsrTemporalColor lower = neighbors[0];
            SsrTemporalColor upper = neighbors[0];
            for (uint32 tap = 1; tap < 5; ++tap) {
                for (uint32 c = 0; c < 4; ++c) {
                    lower.v[c] = math::Min(lower.v[c], neighbors[tap].v[c]);
                    upper.v[c] = math::Max(upper.v[c], neighbors[tap].v[c]);
                }
            }

            SsrTemporalColor history;
            if (!cut) {
                historyX = math::Clamp(historyX, -setup.screenPosAbsMax.x, setup.screenPosAbsMax.x);
                historyY = math::Clamp(historyY, -setup.screenPosAbsMax.y, setup.screenPosAbsMax.y);
                Vec4 raw = SsrTemporalBilinear(inputs.history, inputs.historyExtent,
                                               historyX * setup.historyUv.x + setup.historyUv.z,
                                               historyY * setup.historyUv.y + setup.historyUv.w);
                raw.x *= setup.historyPreExposureCorrection;
                raw.y *= setup.historyPreExposureCorrection;
                raw.z *= setup.historyPreExposureCorrection;
                history = SsrTemporalToYCoCg(raw);
                for (uint32 c = 0; c < 4; ++c) {
                    history.v[c] = math::Clamp(history.v[c], lower.v[c], upper.v[c]);
                }
            }

            const float addAliasing = SsrTemporalSaturate(
                SsrTemporalSaturate(historyBlur) * 0.5f +
                1.0f / (1.0f + (upper.v[0] - lower.v[0]) *
                                   ScreenSpaceReflectionTemporalLumaContrastFactor));
            const SsrTemporalColor& centerTap = neighbors[SsrTemporalCenterTap];
            for (uint32 c = 0; c < 4; ++c) {
                filtered.v[c] += (centerTap.v[c] - filtered.v[c]) * addAliasing;
            }

            const float blend = cut ? 1.0f : ScreenSpaceReflectionTemporalBlend;
            if (offScreen || cut) {
                history = filtered;
            }

            const float historyWeight =
                1.0f / (history.v[0] * exposureScale + ScreenSpaceReflectionTemporalHdrWeightBias);
            const float filterWeight =
                1.0f / (filtered.v[0] * exposureScale + ScreenSpaceReflectionTemporalHdrWeightBias);
            float blendA = (1.0f - blend) * historyWeight;
            float blendB = blend * filterWeight;
            const float rcpBlend = 1.0f / (blendA + blendB);
            blendA *= rcpBlend;
            blendB *= rcpBlend;
            float result[4];
            for (uint32 c = 0; c < 4; ++c) {
                result[c] = history.v[c] * blendA + filtered.v[c] * blendB;
            }

            if (result[3] > ScreenSpaceReflectionTemporalOpaqueAlpha) {
                result[3] = 1.0f;
            }

            const float ly = result[0] * 0.25f;
            const float co = result[1] * 0.25f;
            const float cg = result[2] * 0.25f;
            float rgba[4] = {ly + co - cg, ly + cg, ly - co - cg, result[3]};
            const uint32 random = SsrTemporalRandom(x, y, static_cast<int32>(setup.frameIndexMod8));
            const float grain = static_cast<float>(random) * SsrTemporalRand16Scale;
            for (uint32 c = 0; c < 4; ++c) {
                // NaN·음수 → 0, half 최댓값으로 자른다.
                rgba[c] = rgba[c] > 0.0f ? math::Min(rgba[c], SsrTemporalMaxHalf) : 0.0f;
                if (c < 3) {
                    float error = rgba[c] * SsrTemporalQuantizationError;
                    uint32 bits = 0;
                    platform::MemoryCopy(&bits, &error, sizeof(bits));
                    bits &= ~SsrTemporalMantissaMask;
                    platform::MemoryCopy(&error, &bits, sizeof(bits));
                    rgba[c] += error * grain;
                }
            }

            out[index] = Vec4(rgba[0], rgba[1], rgba[2], rgba[3]);
        }
    }

    return true;
}

} // namespace rocks::render
