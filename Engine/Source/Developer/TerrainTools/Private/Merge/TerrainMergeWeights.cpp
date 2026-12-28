// 칠 layer weight CPU 병합(Docs/Design/Terrain 5.1절 4·5.3절 3 — UE MergeEditLayerPS·
// PerformFinalWeightBlendingPS·PackWeightmapPS, LandscapeEditLayersWeightmaps.usf:140–420)과 최종
// 정규화 없는 중간 병합(5.5절 TN2d2b2 — UE 선택 렌더·BlitWeightChannelsToUint8).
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
// 중간 병합의 8 bit 값은 16 bit 값 · 255 / 65535(내림)다(UE BlitWeightChannelsToUint8 —
// LandscapeUtilsPrivate.cpp:171).
constexpr uint32 WeightByteMax = 255;
constexpr uint32 WeightWordMax = 65535;

// 구멍 layer는 edit layer alpha 대신 1을 쓴다(UE GetDefaultAdditiveBlendParams).
constexpr float HoleEditLayerAlpha = 1.0f;
// edit layer weight alpha 범위다(UE WeightmapAlpha ClampMin·ClampMax — LandscapeEditLayer.h).
constexpr float MinWeightLayerAlpha = 0.0f;
constexpr float MaxWeightLayerAlpha = 1.0f;
// 정점을 이 수만큼 덩이로 묶어 칠 layer 평면마다 돈다(덩이 작업 공간이 L1 cache에 들고, 흔한
// 경우의 안쪽 고리가 벡터화된다 — Terrain 12.5절 측정).
constexpr usize WeightChunkVertices = 256;
// 작업 공간은 덩이의 앞 값과 새 값, 두 벌이다.
constexpr usize WeightScratchPlaneCount = 2;

// edit layer 하나가 칠 layer 하나에 준 정점 값이다(UE CurrentLayerWeightSample을 푼 값).
struct WeightCurrentSample {
    float weight = 0.0f;
    float alpha = 1.0f;
    uint8 flags = TerrainAlphaCodec::FlagAdditive;
};

// 한 정점에서 edit layer 하나를 섞을 때의 입력이다. previous는 덩이 작업 공간이고 칠 layer t의
// 앞 값은 previous[t · WeightChunkVertices + local]이다.
struct WeightEditStep {
    Span<const TerrainPaintLayerBlend> paintLayers;
    Span<const TerrainWeightMergePlane> planes;
    Span<const uint16> previous;
    usize vertex = 0;
    usize local = 0;
    float editAlpha = 1.0f;
};

uint16 PreviousWeight(const WeightEditStep& step, usize target) noexcept {
    return step.previous[target * WeightChunkVertices + step.local];
}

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

// AlphaBlend 마커의 lerp·min·max다(UE usf:278–289·324–335 — 마커 0은 부르는 쪽이 다룬다).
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

// 앞 값을 그대로 두는 방식인지다.
bool KeepsPreviousWeight(TerrainWeightBlendMode blendMode) noexcept {
    return blendMode == TerrainWeightBlendMode::Passthrough ||
           blendMode == TerrainWeightBlendMode::Excluded;
}

// 구멍 layer는 늘 더하기로 섞는다(UE). 제외와 바꾸기만 구멍에서도 그 뜻대로다.
TerrainWeightBlendMode PaintLayerBlendMode(const TerrainPaintLayerBlend& paintLayer,
                                           const TerrainWeightMergePlane& plane) noexcept {
    const bool isKept = plane.blendMode == TerrainWeightBlendMode::Excluded ||
                        plane.blendMode == TerrainWeightBlendMode::Replace;
    return paintLayer.hole && !isKept ? TerrainWeightBlendMode::Additive : plane.blendMode;
}

// other번 칠 layer가 output의 묶음에 드는지다. 이 edit layer가 제외하거나 바꾸는 것은 들지 않는다.
bool IsInWeightGroup(const WeightEditStep& step, const TerrainPaintLayerBlend& output,
                     usize other) noexcept {
    const TerrainWeightBlendMode blendMode = step.planes[other].blendMode;
    return blendMode != TerrainWeightBlendMode::Excluded &&
           blendMode != TerrainWeightBlendMode::Replace &&
           InSamePremultipliedGroup(output, step.paintLayers[other]);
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
        if (!IsInWeightGroup(step, output, other)) {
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

    const float previous = ReadMergedWeight(PreviousWeight(step, target));
    if (!needsNonAdditiveStep) {
        return PremultipliedWeightBlend(previous, targetWeight, groupSum, step.editAlpha);
    }

    // 둘째 단계: 각 칠 layer 값을 다시 구해 그 합으로 나눈다. 특이 섞기는 edit layer alpha 없이 칠
    // layer alpha만 쓴다(UE usf:264–294).
    targetWeight = 0.0f;
    float adjustedSum = 0.0f;
    for (usize other = 0; other < step.paintLayers.Size(); ++other) {
        if (!IsInWeightGroup(step, output, other)) {
            continue;
        }

        const WeightCurrentSample sample = ReadCurrentWeight(step.planes[other], step.vertex);
        const float otherPrevious = ReadMergedWeight(PreviousWeight(step, other));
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
    const TerrainWeightBlendMode blendMode = PaintLayerBlendMode(paintLayer, plane);
    const float previous = ReadMergedWeight(PreviousWeight(step, target));
    if (KeepsPreviousWeight(blendMode)) {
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

// alpha 평면이 없고 묶음 섞기도 아닌 칠 layer 하나를 덩이 전체에 섞는다(MergeWeightTexel의 더하기·
// 빼기 갈래와 같은 식 — alpha 1·표지 더하기라 finalAlpha = editAlpha · 1 = editAlpha). weights가
// null이면 평면이 없는 것(weight 0)이다. 안쪽 고리는 정점마다 같은 식이라 벡터화된다.
template <bool Subtract>
void MergeOpaqueWeightChunk(const uint16* previous, const uint8* weights, float editAlpha,
                            usize count, uint16* next) noexcept {
    for (usize local = 0; local < count; ++local) {
        float weight = 0.0f;
        if (weights != nullptr) {
            const uint32 expanded = static_cast<uint32>(weights[local]) * WeightByteExpand;
            weight = static_cast<float>(expanded) / WeightFullScale;
        }

        const float before = ReadMergedWeight(previous[local]);
        const float result = Subtract ? before - weight * editAlpha : before + weight * editAlpha;
        next[local] = PackMergedWeight(result);
    }
}

// UE PackWeightmapPS: UnpackWeight 값을 RGBA8 unorm으로 쓴다(floor(clamp(f) · 255 + 0.5)).
uint8 WeightToByte(uint16 value) noexcept {
    return terrain_shader_math::UnormToByte(ReadMergedWeight(value));
}

// 병합 결과 8 bit를 쓰는 방식이다. 16 bit로 묶은 값에서 나온다.
enum class WeightOutputKind : uint8 {
    // UE PackWeightmapPS 8 bit(반올림 — MergeWeights).
    Final,
    // UE 선택 렌더 읽기 BlitWeightChannelsToUint8(16 bit · 255 / 65535 내림 —
    // MergeIntermediateWeights).
    Intermediate,
    // 최종 정규화 없이 반올림한다(MergeUnfinishedWeights).
    Unfinished,
};

// 16 bit로 묶은 병합 weight를 kind 방식으로 8 bit로 바꾼다.
uint8 WeightWordToByte(uint16 packed, WeightOutputKind kind) noexcept {
    if (kind != WeightOutputKind::Intermediate) {
        return WeightToByte(packed);
    }

    return static_cast<uint8>(static_cast<uint32>(packed) * WeightByteMax / WeightWordMax);
}

// 모든 edit layer 뒤 FinalWeightBlending 정규화(UE PerformFinalWeightBlendingPS — usf:355–394)와 8
// bit 쓰기를 덩이 하나에 한다. 정점마다 합은 칠 layer 번호 순서로 더한다. 덩이 작업 공간은
// previous[t · WeightChunkVertices + local]이고 결과는 output[t · vertexCount + first + local]이다.
// 8 bit 변환과 정규화는 kind를 따른다.
void FinalizeWeightChunk(Span<const TerrainPaintLayerBlend> paintLayers, const uint16* previous,
                         usize first, usize count, usize vertexCount, Span<uint8> output,
                         WeightOutputKind kind) noexcept {
    float blendedSums[WeightChunkVertices];
    for (usize local = 0; local < count; ++local) {
        blendedSums[local] = 0.0f;
    }

    for (usize target = 0; target < paintLayers.Size(); ++target) {
        if (!paintLayers[target].IsFinalWeightBlended()) {
            continue;
        }

        const uint16* plane = previous + target * WeightChunkVertices;
        for (usize local = 0; local < count; ++local) {
            blendedSums[local] += ReadMergedWeight(plane[local]);
        }
    }

    for (usize target = 0; target < paintLayers.Size(); ++target) {
        const bool blended =
            kind != WeightOutputKind::Unfinished && paintLayers[target].IsFinalWeightBlended();
        const uint16* plane = previous + target * WeightChunkVertices;
        uint8* bytes = output.Data() + target * vertexCount + first;
        for (usize local = 0; local < count; ++local) {
            float weight = ReadMergedWeight(plane[local]);
            if (blended && blendedSums[local] > 0.0f) {
                weight = math::Clamp(weight / blendedSums[local], 0.0f, 1.0f);
            }

            bytes[local] = WeightWordToByte(PackMergedWeight(weight), kind);
        }
    }
}

// 덩이의 값을 weights로 바꾼다. 8 bit로 같은 정점은 앞의 16 bit 값 그대로다. 견주는 반올림은
// MergeUnfinishedWeights와 같아야 한다: brush가 받은 입력이 그 값이다.
void ReplaceWeightChunk(const uint16* previous, const uint8* weights, usize count,
                        uint16* next) noexcept {
    for (usize local = 0; local < count; ++local) {
        const uint8 weight = weights[local];
        next[local] = WeightToByte(previous[local]) == weight
                          ? previous[local]
                          : static_cast<uint16>(weight * WeightByteExpand);
    }
}

// edit layer 하나를 덩이에 섞는다: previous(앞 값)에서 next(새 값)를 칠 layer 평면마다 채운다.
void MergeEditLayerChunk(Span<const TerrainPaintLayerBlend> paintLayers,
                         const TerrainWeightMergeLayer& layer, Span<const uint16> previous,
                         usize first, usize count, Span<uint16> next) noexcept {
    const bool weightsEnabled = layer.alpha > 0.0f;
    for (usize target = 0; target < paintLayers.Size(); ++target) {
        const TerrainPaintLayerBlend& paintLayer = paintLayers[target];
        const uint16* targetPrevious = previous.Data() + target * WeightChunkVertices;
        uint16* targetNext = next.Data() + target * WeightChunkVertices;
        if (!paintLayer.hole && !weightsEnabled &&
            layer.planes[target].blendMode != TerrainWeightBlendMode::Replace) {
            for (usize local = 0; local < count; ++local) {
                targetNext[local] = targetPrevious[local];
            }

            continue;
        }

        const float editAlpha = paintLayer.hole ? HoleEditLayerAlpha : layer.alpha;
        const TerrainWeightMergePlane& plane = layer.planes[target];
        const TerrainWeightBlendMode blendMode = PaintLayerBlendMode(paintLayer, plane);
        if (blendMode == TerrainWeightBlendMode::Replace) {
            ReplaceWeightChunk(targetPrevious, plane.weights.Data() + first, count, targetNext);
            continue;
        }

        if (!KeepsPreviousWeight(blendMode) && plane.alpha.IsEmpty() &&
            !paintLayer.IsPremultipliedAlphaBlended()) {
            const uint8* weights = plane.weights.IsEmpty() ? nullptr : plane.weights.Data() + first;
            if (blendMode == TerrainWeightBlendMode::Subtractive) {
                MergeOpaqueWeightChunk<true>(targetPrevious, weights, editAlpha, count, targetNext);
            } else {
                MergeOpaqueWeightChunk<false>(targetPrevious, weights, editAlpha, count,
                                              targetNext);
            }

            continue;
        }

        WeightEditStep step;
        step.paintLayers = paintLayers;
        step.planes = layer.planes;
        step.previous = previous;
        step.editAlpha = editAlpha;
        for (usize local = 0; local < count; ++local) {
            step.vertex = first + local;
            step.local = local;
            targetNext[local] = MergeWeightTexel(step, target);
        }
    }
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
            (plane.blendMode == TerrainWeightBlendMode::Replace &&
             (plane.weights.IsEmpty() || !plane.alpha.IsEmpty())) ||
            static_cast<uint8>(plane.blendMode) >
                static_cast<uint8>(TerrainWeightBlendMode::Replace)) {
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

// weight 병합 함수 셋의 본체다(검사·오류는 셋이 같다).
Result<void> MergeWeightsAs(Span<const TerrainPaintLayerBlend> paintLayers,
                            Span<const TerrainWeightMergeLayer> editLayers, usize vertexCount,
                            Span<uint8> output, WeightOutputKind kind) noexcept {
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

    // 덩이의 앞 값·새 값(칠 layer마다 정점 WeightChunkVertices개, 16 bit)이다.
    constexpr usize ScratchPerPaintLayer = WeightChunkVertices * WeightScratchPlaneCount;
    if (paintLayerCount > NumericLimits<usize>::Max() / ScratchPerPaintLayer) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    Array<uint16> scratch(TerrainAllocator());
    if (auto resized = scratch.TryResize(paintLayerCount * ScratchPerPaintLayer); !resized) {
        return resized;
    }

    const usize planeValues = paintLayerCount * WeightChunkVertices;
    Span<uint16> previous = scratch.View().Slice(0, planeValues);
    Span<uint16> next = scratch.View().Slice(planeValues, planeValues);
    for (usize first = 0; first < vertexCount; first += WeightChunkVertices) {
        const usize count = math::Min(WeightChunkVertices, vertexCount - first);
        for (uint16& value : previous) {
            value = 0;
        }

        for (const TerrainWeightMergeLayer& layer : editLayers) {
            if (!layer.visible) {
                continue;
            }

            MergeEditLayerChunk(paintLayers, layer, previous, first, count, next);
            const Span<uint16> merged = next;
            next = previous;
            previous = merged;
        }

        FinalizeWeightChunk(paintLayers, previous.Data(), first, count, vertexCount, output, kind);
    }

    return Result<void>::Success();
}

} // namespace

Result<void> TerrainMerge::MergeWeights(Span<const TerrainPaintLayerBlend> paintLayers,
                                        Span<const TerrainWeightMergeLayer> editLayers,
                                        usize vertexCount, Span<uint8> output) noexcept {
    return MergeWeightsAs(paintLayers, editLayers, vertexCount, output, WeightOutputKind::Final);
}

Result<void> TerrainMerge::MergeIntermediateWeights(Span<const TerrainPaintLayerBlend> paintLayers,
                                                    Span<const TerrainWeightMergeLayer> editLayers,
                                                    usize vertexCount,
                                                    Span<uint8> output) noexcept {
    return MergeWeightsAs(paintLayers, editLayers, vertexCount, output,
                          WeightOutputKind::Intermediate);
}

Result<void> TerrainMerge::MergeUnfinishedWeights(Span<const TerrainPaintLayerBlend> paintLayers,
                                                  Span<const TerrainWeightMergeLayer> editLayers,
                                                  usize vertexCount, Span<uint8> output) noexcept {
    return MergeWeightsAs(paintLayers, editLayers, vertexCount, output,
                          WeightOutputKind::Unfinished);
}

} // namespace rocks
