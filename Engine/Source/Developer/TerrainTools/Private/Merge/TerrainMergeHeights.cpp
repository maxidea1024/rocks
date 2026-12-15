// 높이 edit layer CPU 병합(Docs/Design/Terrain 5.1절 3·5.3절 2 — UE MergeEditLayerPS,
// LandscapeEditLayersHeightmaps.usf:99–158).
#include "TerrainMergeSpans.h"
#include "TerrainShaderMath.h"

#include <Core/Assert.h>
#include <Core/Math/MathUtility.h>
#include <Terrain/TerrainHeightCodec.h>
#include <TerrainTools/Merge/TerrainAlphaCodec.h>
#include <TerrainTools/Merge/TerrainMerge.h>

namespace rocks {

namespace {

// LegacyAlphaBlend의 올림·내림 표지다(UE RaiseLower — bit 0 내림, bit 1 올림).
constexpr uint8 LegacyLowerFlag = TerrainAlphaCodec::FlagMin;
constexpr uint8 LegacyRaiseFlag = TerrainAlphaCodec::FlagMax;

bool UsesHeightAlphaPlane(TerrainHeightBlendMode blendMode) noexcept {
    return blendMode != TerrainHeightBlendMode::Additive;
}

// UE GetEnabledTargetTypeMask(LandscapeEditLayer.cpp:346–351): 보이고 높이 alpha가 0이 아닐 때만
// 높이를 섞는다. NaN은 0이 아니라 섞는 쪽이고 검사에서 거부된다.
// edit layer 높이 alpha 범위다(UE HeightmapAlpha ClampMin·ClampMax — LandscapeEditLayer.h).
constexpr float MinHeightLayerAlpha = -1.0f;
constexpr float MaxHeightLayerAlpha = 1.0f;

// NaN도 거짓이다.
bool IsHeightLayerAlphaInRange(float alpha) noexcept {
    return alpha >= MinHeightLayerAlpha && alpha <= MaxHeightLayerAlpha;
}

bool IsHeightLayerEnabled(const TerrainHeightMergeLayer& layer) noexcept {
    return layer.visible && layer.alpha != 0.0f;
}

float BlendRelativeHeight(float previous, float current, uint16 heightAlpha,
                          TerrainHeightBlendMode blendMode, float alpha) noexcept {
    using terrain_shader_math::ShaderLerp;
    switch (blendMode) {
    case TerrainHeightBlendMode::Additive:
        return previous + alpha * current;
    case TerrainHeightBlendMode::LegacyAlphaBlend: {
        const float layerAlpha = TerrainAlphaCodec::UnpackAlpha(heightAlpha);
        const float blended = alpha * current + layerAlpha * previous;
        const uint8 flags = TerrainAlphaCodec::UnpackFlags(heightAlpha);
        const bool lower = (flags & LegacyLowerFlag) != 0;
        const bool raise = (flags & LegacyRaiseFlag) != 0;
        if ((raise && blended > previous) || (lower && blended < previous)) {
            return blended;
        }

        return previous;
    }
    case TerrainHeightBlendMode::AlphaBlend: {
        const float finalAlpha = alpha * TerrainAlphaCodec::UnpackAlpha(heightAlpha);
        const uint8 flags = TerrainAlphaCodec::UnpackFlags(heightAlpha);
        if (flags == TerrainAlphaCodec::FlagAlphaBlend) {
            return ShaderLerp(previous, current, finalAlpha);
        }

        if ((flags & TerrainAlphaCodec::FlagMin) != 0) {
            return ShaderLerp(previous, math::Min(previous, current), finalAlpha);
        }

        if ((flags & TerrainAlphaCodec::FlagMax) != 0) {
            return ShaderLerp(previous, math::Max(previous, current), finalAlpha);
        }

        return previous + current * finalAlpha;
    }
    }

    return previous;
}

} // namespace

uint16 TerrainMerge::BlendHeight(uint16 previous, uint16 current, uint16 heightAlpha,
                                 TerrainHeightBlendMode blendMode, float alpha) noexcept {
    ROCKS_ASSERT(math::IsFinite(alpha));
    const float relativeCurrent = static_cast<float>(current) - TerrainHeightCodec::MidValue;
    const float relativePrevious = static_cast<float>(previous) - TerrainHeightCodec::MidValue;
    float result =
        BlendRelativeHeight(relativePrevious, relativeCurrent, heightAlpha, blendMode, alpha);
    // UE: FinalHeight += MID; clamp(0, MAX); PackHeight = (uint)clamp(round(x), 0, 65535).
    result += TerrainHeightCodec::MidValue;
    result = math::Clamp(result, 0.0f, TerrainHeightCodec::MaxValue);
    const float rounded = math::Clamp(terrain_shader_math::RoundHalfToEven(result), 0.0f,
                                      TerrainHeightCodec::MaxValue);
    return static_cast<uint16>(rounded);
}

Result<void> TerrainMerge::MergeHeights(Span<const TerrainHeightMergeLayer> layers,
                                        Span<uint16> output) noexcept {
    const usize count = output.Size();
    for (const TerrainHeightMergeLayer& layer : layers) {
        if (!IsHeightLayerEnabled(layer)) {
            continue;
        }

        if (!IsHeightLayerAlphaInRange(layer.alpha) || layer.heights.Size() != count ||
            (UsesHeightAlphaPlane(layer.blendMode) && layer.heightAlpha.Size() != count)) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        if (terrain_merge_spans::PlanesOverlap(output, layer.heights) ||
            terrain_merge_spans::PlanesOverlap(output, layer.heightAlpha)) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    }

    for (usize index = 0; index < count; ++index) {
        output[index] = TerrainHeightCodec::DefaultHeight;
    }

    for (const TerrainHeightMergeLayer& layer : layers) {
        if (!IsHeightLayerEnabled(layer)) {
            continue;
        }

        const bool readsAlpha = UsesHeightAlphaPlane(layer.blendMode);
        for (usize index = 0; index < count; ++index) {
            const uint16 heightAlpha = readsAlpha ? layer.heightAlpha[index] : uint16{0};
            output[index] = BlendHeight(output[index], layer.heights[index], heightAlpha,
                                        layer.blendMode, layer.alpha);
        }
    }

    return Result<void>::Success();
}

} // namespace rocks
