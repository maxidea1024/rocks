#include <Renderer/PostVisualizeLocalExposure.h>

#include <Core/Math/MathUtility.h>
#include <Core/Text/StringBuilder.h>
#include <Platform/PlatformMath.h>

namespace rocks::render {

namespace {

// 이름 글자 하나의 서식 버퍼(UE FString::Printf — 가장 긴 이름 "Local Exposure (H=… / S=…)")다.
constexpr usize LocalExposureLabelBytes = 96;

double VisualizeSaturate(double value) noexcept {
    return value < 0.0 ? 0.0 : (value > 1.0 ? 1.0 : value);
}

} // namespace

LocalExposureVisualizationMode ClampLocalExposureVisualizationMode(int32 value) noexcept {
    const int32 clamped = value < 0 ? 0
                                    : (value >= LocalExposureVisualizationModeCount
                                           ? LocalExposureVisualizationModeCount - 1
                                           : value);
    return static_cast<LocalExposureVisualizationMode>(clamped);
}

uint32 LocalExposureOverviewTiles(bool fusion, Span<LocalExposureOverviewTile> out) noexcept {
    using Mode = LocalExposureVisualizationMode;
    const LocalExposureOverviewTile bilateral[] = {{0, Mode::LocalExposure},
                                                   {3, Mode::Thresholds},
                                                   {12, Mode::BaseLuminance},
                                                   {13, Mode::DetailLuminance}};
    const LocalExposureOverviewTile fused[] = {
        {0, Mode::LocalExposure}, {3, Mode::Thresholds},        {12, Mode::FusionShadows},
        {13, Mode::FusionBase},   {14, Mode::FusionHighlights}, {15, Mode::FusionWeights}};
    const Span<const LocalExposureOverviewTile> tiles =
        fusion ? Span<const LocalExposureOverviewTile>(fused, 6)
               : Span<const LocalExposureOverviewTile>(bilateral, 4);
    const usize count = tiles.Size() < out.Size() ? tiles.Size() : out.Size();
    for (usize index = 0; index < count; ++index) {
        out[index] = tiles[index];
    }

    return static_cast<uint32>(count);
}

IntVec2 LocalExposureOverviewTileTextureSize(IntVec2 renderSize) noexcept {
    const int32 side = VisualizeBufferTilesPerSide;
    return IntVec2((renderSize.x + side - 1) / side, (renderSize.y + side - 1) / side);
}

IntVec2 VisualizeBufferTileSize(IntVec2 outputSize) noexcept {
    return IntVec2(outputSize.x / VisualizeBufferTilesPerSide,
                   outputSize.y / VisualizeBufferTilesPerSide);
}

uint32 AddLocalExposureOverviewLabels(PostCanvasText& canvas, IntVec2 outputSize,
                                      const LocalExposureParameters& local) noexcept {
    LocalExposureOverviewTile tiles[LocalExposureOverviewMaxTiles];
    const uint32 count =
        LocalExposureOverviewTiles(local.fusion, Span<LocalExposureOverviewTile>(tiles));
    const IntVec2 tileSize = VisualizeBufferTileSize(outputSize);
    uint32 added = 0;
    for (uint32 index = 0; index < count; ++index) {
        char storage[LocalExposureLabelBytes];
        FixedStringBuilder label{Span<char>(storage)};
        bool formatted = true;
        switch (tiles[index].mode) {
        case LocalExposureVisualizationMode::LocalExposure:
            formatted = label
                            .TryAppendFormat("Local Exposure (H={:.2f} / S={:.2f})",
                                             static_cast<float>(local.highlightContrast),
                                             static_cast<float>(local.shadowContrast))
                            .IsOk();
            break;
        case LocalExposureVisualizationMode::Thresholds:
            formatted = label
                            .TryAppendFormat("Thresholds (H={:.2f} / S={:.2f})",
                                             static_cast<float>(local.highlightThreshold),
                                             static_cast<float>(local.shadowThreshold))
                            .IsOk();
            break;
        case LocalExposureVisualizationMode::BaseLuminance:
            formatted = label.TryAppendFormat("Base Luminance").IsOk();
            break;
        case LocalExposureVisualizationMode::DetailLuminance:
            formatted = label.TryAppendFormat("Detail Luminance").IsOk();
            break;
        case LocalExposureVisualizationMode::FusionShadows:
            formatted = label.TryAppendFormat("Shadows").IsOk();
            break;
        case LocalExposureVisualizationMode::FusionBase:
            formatted = label.TryAppendFormat("Base").IsOk();
            break;
        case LocalExposureVisualizationMode::FusionHighlights:
            formatted = label.TryAppendFormat("Highlights").IsOk();
            break;
        case LocalExposureVisualizationMode::FusionWeights:
            formatted = label.TryAppendFormat("Weights").IsOk();
            break;
        case LocalExposureVisualizationMode::Overview:
        case LocalExposureVisualizationMode::ValidLookup:
            break;
        }

        if (!formatted || label.ByteCount() == 0) {
            continue;
        }

        const int32 tileX = static_cast<int32>(tiles[index].index) % VisualizeBufferTilesPerSide;
        const int32 tileY = static_cast<int32>(tiles[index].index) / VisualizeBufferTilesPerSide;
        if (canvas.AddShadowedString(VisualizeBufferLabelX + tileX * tileSize.x,
                                     (tileY + 1) * tileSize.y - VisualizeBufferLabelRise,
                                     label.View(), VisualizeBufferLabelColor)) {
            ++added;
        }
    }

    return added;
}

double VisualizeBufferBorderDistance(IntVec2 pixel, IntVec2 tileSize) noexcept {
    const int32 inset = VisualizeBufferBorderInset;
    // UE ComputeDistanceToRect(Pos, LeftTop, Extent): RightBottom = LeftTop + Extent − 1.
    const int32 leftTop[2] = {inset, inset};
    const int32 rightBottom[2] = {inset + (tileSize.x - 2 * inset) - 1,
                                  inset + (tileSize.y - 2 * inset) - 1};
    const int32 position[2] = {pixel.x, pixel.y};
    double squared = 0.0;
    for (uint32 axis = 0; axis < 2; ++axis) {
        const int32 after = position[axis] - rightBottom[axis];
        const int32 before = leftTop[axis] - position[axis];
        const int32 rel = (after > 0 ? after : 0) + (before > 0 ? before : 0);
        squared += static_cast<double>(rel) * static_cast<double>(rel);
    }

    return platform::PlatformMath::Sqrt(squared);
}

void VisualizeBufferBlendFactors(double distance, double& colorScale, double& alpha) noexcept {
    const double fade = static_cast<double>(VisualizeBufferBorderFade);
    const double inset = static_cast<double>(VisualizeBufferBorderInset);
    const double borderFactor = VisualizeSaturate(distance - fade);
    colorScale = 1.0 - borderFactor;
    alpha = (1.0 - VisualizeSaturate((distance - fade) * 0.5)) * (1.0 - borderFactor) *
            (1.0 - VisualizeSaturate(distance - inset));
}

} // namespace rocks::render
