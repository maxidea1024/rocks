// 칠 layer weight CPU 병합(Docs/Design/Terrain 5.1절 4·5.3절 3 — UE MergeEditLayerPS·
// PerformFinalWeightBlendingPS·PackWeightmapPS, LandscapeEditLayersWeightmaps.usf:140–420).
#include "TerrainMergeSpans.h"
#include "TerrainShaderMath.h"

#include <Base/NumericLimits.h>
#include <Core/Containers/Array.h>
#include <Core/Math/MathUtility.h>
#include <Terrain/TerrainAllocator.h>
#include <TerrainTools/Merge/TerrainAlphaCodec.h>
#include <TerrainTools/Merge/TerrainMerge.h>

namespace rocks {

namespace {

// 16 bit weight의 최대값이다(UE PackWeight·UnpackWeight의 65535).
constexpr float WeightFullScale = 65535.0f;
// 8 bit weight w의 16 bit 값은 w · 257이다(UE PackWeight(w / 255) — 65535 / 255 = 257).
constexpr uint32 WeightByteExpand = 257;
constexpr float WeightByteMax = 255.0f;
constexpr float WeightUnormHalf = 0.5f;
// 구멍 layer는 edit layer alpha 대신 1을 쓴다(UE GetDefaultAdditiveBlendParams).
constexpr float HoleEditLayerAlpha = 1.0f;
// edit layer weight alpha 범위다(UE WeightmapAlpha ClampMin·ClampMax — LandscapeEditLayer.h).
constexpr float MinWeightLayerAlpha = 0.0f;
constexpr float MaxWeightLayerAlpha = 1.0f;
// 작업 공간은 정점 하나의 앞 값과 새 값, 두 벌이다.
constexpr usize WeightScratchPlaneCount = 2;

// edit layer 하나가 칠 layer 하나에 준 정점 값이다(UE CurrentLayerWeightSample을 푼 값).
struct WeightCurrentSample {
    float weight = 0.0f;
    float alpha = 1.0f;
    uint8 flags = TerrainAlphaCodec::FlagAdditive;
};

// 한 정점에서 edit layer 하나를 섞을 때의 입력이다.
struct WeightEditStep {
    Span<const TerrainPaintLayerBlend> paintLayers;
    Span<const TerrainWeightMergePlane> planes;
    Span<const uint16> previous;
    usize vertex = 0;
    float editAlpha = 1.0f;
};

// 16 bit 병합 값을 float로 읽는다(정수 그대로 — 5.3절 3, 11.2절).
float ReadMergedWeight(uint16 value) noexcept {
    return static_cast<float>(value) / WeightFullScale;
}

// UE PackWeight: (uint)clamp(round(W · 65535), 0, 65535).
uint16 PackMergedWeight(float weight) noexcept {
    const float scaled = terrain_shader_math::RoundHalfToEven(weight * WeightFullScale);
    return static_cast<uint16>(math::Clamp(scaled, 0.0f, WeightFullScale));
}

WeightCurrentSample ReadCurrentWeight(const TerrainWeightMergePlane& plane, usize vertex) noexcept {
    WeightCurrentSample sample;
    if (plane.weights.IsEmpty()) {
        return sample;
    }

    const uint32 expanded = static_cast<uint32>(plane.weights[vertex]) * WeightByteExpand;
    sample.weight = static_cast<float>(expanded) / WeightFullScale;
    if (!plane.alpha.IsEmpty()) {
        sample.alpha = TerrainAlphaCodec::UnpackAlpha(plane.alpha[vertex]);
        sample.flags = TerrainAlphaCodec::UnpackFlags(plane.alpha[vertex]);
    }

    return sample;
}

// UE PerformPremultipliedAlphaBlending(usf:131–138).
float PremultipliedWeightBlend(float previous, float current, float groupSum,
                               float editAlpha) noexcept {
    return previous * (1.0f - math::Min(groupSum, 1.0f)) +
           editAlpha * current / math::Max(groupSum, 1.0f);
}

// AlphaBlend 표지의 lerp·min·max다(UE usf:278–289·324–335 — 표지 0은 부르는 쪽이 다룬다).
float BlendWeightByFlags(float previous, float current, float alpha, uint8 flags) noexcept {
    using terrain_shader_math::ShaderLerp;
    if (flags == TerrainAlphaCodec::FlagAlphaBlend) {
        return ShaderLerp(previous, current, alpha);
    }

    if ((flags & TerrainAlphaCodec::FlagMin) != 0) {
        return ShaderLerp(previous, math::Min(previous, current), alpha);
    }

    return ShaderLerp(previous, math::Max(previous, current), alpha);
}

bool InSamePremultipliedGroup(const TerrainPaintLayerBlend& output,
                              const TerrainPaintLayerBlend& other) noexcept {
    return other.IsPremultipliedAlphaBlended() && other.blendGroup == output.blendGroup;
}

// 묶음 섞기 칠 layer 하나(UE usf:165–313). blendMode는 출력 칠 layer의 방식이고 묶음의 다른 칠
// layer도 그 방식으로 센다(UE와 같다). Additive·AlphaBlend만 온다.
float MergePremultipliedWeight(const WeightEditStep& step, usize target,
                               TerrainWeightBlendMode blendMode) noexcept {
    const TerrainPaintLayerBlend& output = step.paintLayers[target];
    float targetWeight = 0.0f;
    float groupSum = 0.0f;
    bool needsNonAdditiveStep = false;
    for (usize other = 0; other < step.paintLayers.Size(); ++other) {
        if (!InSamePremultipliedGroup(output, step.paintLayers[other])) {
            continue;
        }

        const WeightCurrentSample sample = ReadCurrentWeight(step.planes[other], step.vertex);
        float otherWeight = 0.0f;
        if (blendMode == TerrainWeightBlendMode::Additive ||
            sample.flags == TerrainAlphaCodec::FlagAdditive) {
            otherWeight = sample.weight * sample.alpha;
            groupSum += otherWeight * step.editAlpha;
        } else {
            needsNonAdditiveStep = true;
        }

        if (other == target) {
            targetWeight = otherWeight;
        }
    }

    const float previous = ReadMergedWeight(step.previous[target]);
    if (!needsNonAdditiveStep) {
        return PremultipliedWeightBlend(previous, targetWeight, groupSum, step.editAlpha);
    }

    // 둘째 단계: 각 칠 layer 값을 다시 구해 그 합으로 나눈다. 특이 섞기는 edit layer alpha 없이 칠
    // layer alpha만 쓴다(UE usf:264–294).
    targetWeight = 0.0f;
    float adjustedSum = 0.0f;
    for (usize other = 0; other < step.paintLayers.Size(); ++other) {
        if (!InSamePremultipliedGroup(output, step.paintLayers[other])) {
            continue;
        }

        const WeightCurrentSample sample = ReadCurrentWeight(step.planes[other], step.vertex);
        const float otherPrevious = ReadMergedWeight(step.previous[other]);
        float otherWeight = 0.0f;
        if (blendMode == TerrainWeightBlendMode::Additive ||
            sample.flags == TerrainAlphaCodec::FlagAdditive) {
            otherWeight = PremultipliedWeightBlend(otherPrevious, sample.weight * sample.alpha,
                                                   groupSum, step.editAlpha);
        } else {
            otherWeight =
                BlendWeightByFlags(otherPrevious, sample.weight, sample.alpha, sample.flags);
        }

        adjustedSum += otherWeight;
        if (other == target) {
            targetWeight = otherWeight;
        }
    }

    return targetWeight / math::Max(adjustedSum, 1.0f);
}

// 칠 layer 하나의 새 16 bit 값(UE MergeEditLayerPS 한 texel — usf:140–351).
uint16 MergeWeightTexel(const WeightEditStep& step, usize target) noexcept {
    const TerrainPaintLayerBlend& paintLayer = step.paintLayers[target];
    const TerrainWeightMergePlane& plane = step.planes[target];
    const TerrainWeightBlendMode blendMode =
        paintLayer.hole ? TerrainWeightBlendMode::Additive : plane.blendMode;
    const float previous = ReadMergedWeight(step.previous[target]);
    if (blendMode == TerrainWeightBlendMode::Passthrough) {
        return PackMergedWeight(previous);
    }

    const WeightCurrentSample current = ReadCurrentWeight(plane, step.vertex);
    float result = previous;
    if (blendMode == TerrainWeightBlendMode::Subtractive) {
        const float finalAlpha = step.editAlpha * current.alpha;
        result -= current.weight * finalAlpha;
    } else if (paintLayer.IsPremultipliedAlphaBlended()) {
        result = MergePremultipliedWeight(step, target, blendMode);
    } else {
        const float finalAlpha = step.editAlpha * current.alpha;
        if (blendMode == TerrainWeightBlendMode::Additive ||
            current.flags == TerrainAlphaCodec::FlagAdditive) {
            result = previous + current.weight * finalAlpha;
        } else {
            result = BlendWeightByFlags(previous, current.weight, finalAlpha, current.flags);
        }
    }

    return PackMergedWeight(result);
}

// 모든 edit layer 뒤 FinalWeightBlending 정규화(UE PerformFinalWeightBlendingPS — usf:355–394).
void FinalizeBlendedWeights(Span<const TerrainPaintLayerBlend> paintLayers,
                            Span<uint16> weights) noexcept {
    float blendedSum = 0.0f;
    for (usize index = 0; index < paintLayers.Size(); ++index) {
        if (paintLayers[index].IsFinalWeightBlended()) {
            blendedSum += ReadMergedWeight(weights[index]);
        }
    }

    for (usize index = 0; index < paintLayers.Size(); ++index) {
        float weight = ReadMergedWeight(weights[index]);
        if (paintLayers[index].IsFinalWeightBlended() && blendedSum > 0.0f) {
            weight = math::Clamp(weight / blendedSum, 0.0f, 1.0f);
        }

        weights[index] = PackMergedWeight(weight);
    }
}

// UE PackWeightmapPS: UnpackWeight 값을 RGBA8 unorm으로 쓴다(floor(clamp(f) · 255 + 0.5)).
uint8 WeightToByte(uint16 value) noexcept {
    const float weight = math::Clamp(ReadMergedWeight(value), 0.0f, 1.0f);
    return static_cast<uint8>(math::Floor(weight * WeightByteMax + WeightUnormHalf));
}

bool IsWeightPlaneSize(usize size, usize vertexCount) noexcept {
    return size == 0 || size == vertexCount;
}

// NaN도 거짓이다.
bool IsWeightLayerAlphaInRange(float alpha) noexcept {
    return alpha >= MinWeightLayerAlpha && alpha <= MaxWeightLayerAlpha;
}

bool IsValidWeightMergeLayer(const TerrainWeightMergeLayer& layer, usize paintLayerCount,
                             usize vertexCount, Span<const uint8> output) noexcept {
    if (!IsWeightLayerAlphaInRange(layer.alpha) || layer.planes.Size() != paintLayerCount) {
        return false;
    }

    for (const TerrainWeightMergePlane& plane : layer.planes) {
        if (!IsWeightPlaneSize(plane.weights.Size(), vertexCount) ||
            !IsWeightPlaneSize(plane.alpha.Size(), vertexCount) ||
            (plane.weights.IsEmpty() && !plane.alpha.IsEmpty()) ||
            static_cast<uint8>(plane.blendMode) >
                static_cast<uint8>(TerrainWeightBlendMode::AlphaBlend)) {
            return false;
        }

        if (terrain_merge_spans::PlanesOverlap(output, plane.weights) ||
            terrain_merge_spans::PlanesOverlap(output, plane.alpha)) {
            return false;
        }
    }

    return true;
}

bool IsValidPaintLayerBlend(const TerrainPaintLayerBlend& blend) noexcept {
    return static_cast<uint8>(blend.blendMethod) <=
           static_cast<uint8>(TerrainLayerBlendMethod::PremultipliedAlphaBlending);
}

} // namespace

Result<void> TerrainMerge::MergeWeights(Span<const TerrainPaintLayerBlend> paintLayers,
                                        Span<const TerrainWeightMergeLayer> editLayers,
                                        usize vertexCount, Span<uint8> output) noexcept {
    const usize paintLayerCount = paintLayers.Size();
    if (vertexCount != 0 && paintLayerCount > NumericLimits<usize>::Max() / vertexCount) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (output.Size() != paintLayerCount * vertexCount) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    for (const TerrainPaintLayerBlend& blend : paintLayers) {
        if (!IsValidPaintLayerBlend(blend)) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    }

    const Span<const uint8> outputBytes(output.Data(), output.Size());
    for (const TerrainWeightMergeLayer& layer : editLayers) {
        if (layer.visible &&
            !IsValidWeightMergeLayer(layer, paintLayerCount, vertexCount, outputBytes)) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    }

    // 정점 하나의 앞 값·새 값(칠 layer마다 16 bit)이다.
    Array<uint16> scratch(TerrainAllocator());
    if (auto resized = scratch.TryResize(paintLayerCount * WeightScratchPlaneCount); !resized) {
        return resized;
    }

    Span<uint16> previous(scratch.Data(), paintLayerCount);
    Span<uint16> next(scratch.Data() + paintLayerCount, paintLayerCount);
    for (usize vertex = 0; vertex < vertexCount; ++vertex) {
        for (uint16& value : previous) {
            value = 0;
        }

        for (const TerrainWeightMergeLayer& layer : editLayers) {
            if (!layer.visible) {
                continue;
            }

            const bool weightsEnabled = layer.alpha > 0.0f;
            for (usize target = 0; target < paintLayerCount; ++target) {
                const bool hole = paintLayers[target].hole;
                if (!hole && !weightsEnabled) {
                    next[target] = previous[target];
                    continue;
                }

                WeightEditStep step;
                step.paintLayers = paintLayers;
                step.planes = layer.planes;
                step.previous = previous;
                step.vertex = vertex;
                step.editAlpha = hole ? HoleEditLayerAlpha : layer.alpha;
                next[target] = MergeWeightTexel(step, target);
            }

            for (usize target = 0; target < paintLayerCount; ++target) {
                previous[target] = next[target];
            }
        }

        FinalizeBlendedWeights(paintLayers, previous);
        for (usize target = 0; target < paintLayerCount; ++target) {
            output[target * vertexCount + vertex] = WeightToByte(previous[target]);
        }
    }

    return Result<void>::Success();
}

} // namespace rocks
