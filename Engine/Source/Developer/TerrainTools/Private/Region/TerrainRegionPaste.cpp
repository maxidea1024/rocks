// 복사한 지형 붙이기(Docs/Design/Terrain 8.9.7절).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../TerrainToolsLog.h"
#include "../World/TerrainLayerWeights.h"
#include "../World/TerrainSculptAccess.h"
#include "../World/TerrainStrokeValues.h"
#include "TerrainRegionTaps.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Guid.h>
#include <Core/Math/MathUtility.h>
#include <Terrain/TerrainEngineAssetIds.h>
#include <Terrain/TerrainHeightCodec.h>
#include <Terrain/World/TerrainInfo.h>
#include <Terrain/World/TerrainMergeKind.h>
#include <TerrainTools/Region/TerrainRegionClip.h>
#include <TerrainTools/Region/TerrainRegionFrame.h>
#include <TerrainTools/Region/TerrainRegionPaste.h>
#include <TerrainTools/Sculpt/TerrainLayerHeights.h>
#include <TerrainTools/World/TerrainBrushSpace.h>
#include <TerrainTools/World/TerrainSculptValues.h>
#include <TerrainTools/World/TerrainStrokeBrush.h>
#include <TerrainTools/World/TerrainWorldEdit.h>
#include <World/World.h>

namespace rocks {

namespace {

constexpr double RegionPasteMaxWeight = 255.0;

Result<IntRect> RegionPasteFailed(const Guid& terrain, StringView what, ErrorCode error) noexcept {
    Log::Error(LogTerrainTools, "Terrain {Terrain} region paste could not {What}: {Error}", terrain,
               what, ErrorCodeName(error));
    return Result<IntRect>::Failure(error);
}

bool RegionPasteKnows(const TerrainInfo& info, const AssetId& layerInfo) noexcept {
    if (layerInfo == EngineTerrainHoleLayerId) {
        return true;
    }

    for (usize index = 0; index < info.LayerCount(); ++index) {
        if (info.LayerAt(index).layerInfo == layerInfo) {
            return true;
        }
    }

    return false;
}

double RegionPasteRound(double value, double maximum) noexcept {
    return math::Floor(math::Clamp(value, 0.0, maximum) + 0.5);
}

// 붙이기 한 번의 값이다. amounts는 Raise와 Lower가 막은 정점에서 0이 된다.
class RegionPasteJob {
public:
    RegionPasteJob(TerrainWorldEdit& edit, const Guid& layerGuid, const TerrainRegionClip& clip,
                   const TerrainRegionPasteOptions& options, const TerrainRegionFrame& frame,
                   TerrainBrushValues& amounts) noexcept
        : edit_(edit), layerGuid_(layerGuid), clip_(clip), options_(options), frame_(frame),
          amounts_(amounts), samples_(IntVec2(0, 0), clip.samples) {
    }

    Result<IntRect> Heights() noexcept {
        auto heights = TerrainLayerHeights::Read(edit_, layerGuid_, amounts_.bounds, false);
        if (!heights) {
            return Result<IntRect>::Failure(heights.Error());
        }

        TerrainHeightGrid& grid = heights.Value().Grid();
        Each([&](IntVec2 vertex, float& amount) noexcept {
            const uint16 before = grid.At(vertex.x, vertex.y);
            const double wanted = Mix(vertex, static_cast<double>(before),
                                      [&](usize sample) noexcept { return SampleHeight(sample); });
            const double target = RegionPasteRound(wanted, TerrainHeightCodec::MaxValue);
            const double current = static_cast<double>(before);
            const bool isBlocked =
                (options_.mode == TerrainPasteMode::Raise && !(target > current)) ||
                (options_.mode == TerrainPasteMode::Lower && !(target < current));
            if (isBlocked) {
                amount = 0.0f;
                return;
            }

            grid.At(vertex.x, vertex.y) = static_cast<uint16>(
                RegionPasteRound(current + (target - current) * static_cast<double>(amount),
                                 TerrainHeightCodec::MaxValue));
        });
        return heights.Value().Write(edit_);
    }

    Result<IntRect> Weights(const TerrainRegionClipLayer& layer) noexcept {
        auto weights =
            TerrainLayerWeights::Read(edit_, layerGuid_, layer.layerInfo, amounts_.bounds);
        if (!weights) {
            return Result<IntRect>::Failure(weights.Error());
        }

        Each([&](IntVec2 vertex, float& amount) noexcept {
            uint8& weight = weights.Value().At(vertex.x, vertex.y);
            const double current = static_cast<double>(weight);
            const double target =
                RegionPasteRound(Mix(vertex, current,
                                     [&](usize sample) noexcept {
                                         return layer.weights.IsEmpty()
                                                    ? 0.0
                                                    : static_cast<double>(layer.weights[sample]);
                                     }),
                                 RegionPasteMaxWeight);
            weight = static_cast<uint8>(RegionPasteRound(
                current + (target - current) * static_cast<double>(amount), RegionPasteMaxWeight));
        });
        return weights.Value().Write(edit_);
    }

private:
    // 붓이 듣는 정점마다 change(정점, 양)를 부른다.
    template <typename Change>
    void Each(Change&& change) noexcept {
        float* amount = amounts_.values.Data();
        for (int32 y = amounts_.bounds.min.y; y < amounts_.bounds.max.y; ++y) {
            for (int32 x = amounts_.bounds.min.x; x < amounts_.bounds.max.x; ++x, ++amount) {
                if (*amount > 0.0f) {
                    change(IntVec2(x, y), *amount);
                }
            }
        }
    }

    // 지금 값에서 네 샘플의 값으로 그 샘플의 비율만큼 옮긴 값이다.
    template <typename Read>
    double Mix(IntVec2 vertex, double current, Read&& read) const noexcept {
        const TerrainRegionTaps taps = TerrainRegionTaps::At(
            frame_.SampleAt(Vec2d(static_cast<double>(vertex.x), static_cast<double>(vertex.y)),
                            clip_.samples),
            samples_);
        double value = current;
        for (usize index = 0; index < taps.count; ++index) {
            const usize sample = clip_.IndexOf(taps.cells[index].x, taps.cells[index].y);
            const double ratio = static_cast<double>(clip_.RatioAt(sample));
            if (ratio > 0.0) {
                value += (read(sample) - current) * (ratio * taps.weights[index]);
            }
        }

        return value;
    }

    // 16 bit 높이의 눈금으로 잰 샘플의 높이다. 자르지 않는다.
    double SampleHeight(usize sample) const noexcept {
        const double fitted = (static_cast<double>(clip_.heights[sample]) - options_.heights.base) *
                              options_.heights.scale;
        return frame_.ToLocalHeight(fitted) *
                   static_cast<double>(TerrainHeightCodec::InverseHeightScale) +
               static_cast<double>(TerrainHeightCodec::MidValue);
    }

    TerrainWorldEdit& edit_;
    const Guid& layerGuid_;
    const TerrainRegionClip& clip_;
    const TerrainRegionPasteOptions& options_;
    const TerrainRegionFrame& frame_;
    TerrainBrushValues& amounts_;
    const IntRect samples_;
};

Result<void> RegionPasteMerges(World& world, const Guid& terrain, const IntRect& changed,
                               TerrainMergeKind kind) noexcept {
    return changed.IsEmpty() ? Result<void>::Success()
                             : TerrainSculptAccess::RequestMerges(world, terrain, changed, kind);
}

} // namespace

Result<IntRect>
PasteTerrainRegion(World& world, const Guid& terrainGuid, const Guid& layerGuid,
                   const TerrainRegionClip& clip, const TerrainRegionPasteOptions& options,
                   const TerrainSculptValues& values, const TerrainStrokeBrush& brush,
                   Span<const TerrainBrushPosition> positions, TerrainChangeSink& sink) noexcept {
    using PasteResult = Result<IntRect>;
    if (clip.heights.IsEmpty() || !math::IsFinite(options.heights.base) ||
        !math::IsFinite(options.heights.scale)) {
        return PasteResult::Failure(ErrorCode::InvalidArgument);
    }

    if (auto checked = TerrainSculptAccess::Check(world, terrainGuid, layerGuid); !checked) {
        return PasteResult::Failure(checked.Error());
    }

    TerrainStrokeBrush used = brush;
    used.region = options.box;
    TerrainStrokeValues stroke;
    if (auto made = stroke.Evaluate(world, terrainGuid, values, used, positions, true); !made) {
        return PasteResult::Failure(made.Error());
    }

    TerrainBrushValues& amounts = stroke.amounts;
    if (amounts.IsEmpty()) {
        return PasteResult::Success(IntRect{});
    }

    auto framed = TerrainRegionFrame::Of(options.box, *stroke.space);
    if (!framed) {
        return PasteResult::Failure(framed.Error());
    }

    if (brush.kind != TerrainBrushKind::Region) {
        for (float& amount : amounts.values) {
            amount = math::Min(amount * values.strength, 1.0f);
        }
    }

    // 여는 동안 색인이 사라진 component를 지울 수 있어 먼저 고른다.
    Array<const TerrainRegionClipLayer*> layers(TerrainAllocator());
    for (const TerrainRegionClipLayer& layer : clip.layers) {
        if (!RegionPasteKnows(*stroke.space->info, layer.layerInfo)) {
            continue;
        }

        if (auto added = layers.TryPushBack(&layer); !added) {
            return PasteResult::Failure(added.Error());
        }
    }

    IntRect changedHeights;
    IntRect changedWeights;
    {
        auto opened = TerrainWorldEdit::Open(world, terrainGuid,
                                             TerrainSculptAccess::Inclusive(amounts.bounds), sink);
        if (!opened) {
            return RegionPasteFailed(terrainGuid, "open the terrain", opened.Error());
        }

        RegionPasteJob job(opened.Value(), layerGuid, clip, options, framed.Value(), amounts);
        auto heights = job.Heights();
        if (!heights) {
            return RegionPasteFailed(terrainGuid, "change the heights", heights.Error());
        }

        changedHeights = heights.Value();
        for (const TerrainRegionClipLayer* layer : layers) {
            auto weights = job.Weights(*layer);
            if (!weights) {
                return RegionPasteFailed(terrainGuid, "change the layer weights", weights.Error());
            }

            changedWeights = TerrainStrokeValues::Unite(changedWeights, weights.Value());
        }
    }

    auto requested =
        RegionPasteMerges(world, terrainGuid, changedHeights, TerrainMergeKind::Heightmap);
    if (requested) {
        requested =
            RegionPasteMerges(world, terrainGuid, changedWeights, TerrainMergeKind::Weightmap);
    }

    if (!requested) {
        return RegionPasteFailed(terrainGuid, "request the merge of a changed component",
                                 requested.Error());
    }

    return PasteResult::Success(TerrainStrokeValues::Unite(changedHeights, changedWeights));
}

usize CountMissingTerrainRegionLayers(const TerrainInfo& info,
                                      const TerrainRegionClip& clip) noexcept {
    usize missing = 0;
    for (const TerrainRegionClipLayer& layer : clip.layers) {
        // 칠이 없는 layer는 붙지 않아도 달라지는 것이 없다.
        if (!layer.weights.IsEmpty() && !RegionPasteKnows(info, layer.layerInfo)) {
            ++missing;
        }
    }

    return missing;
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
