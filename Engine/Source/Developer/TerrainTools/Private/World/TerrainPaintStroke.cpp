// 칠하기 붓의 적용 한 번(Docs/Design/Terrain 8.10.2절).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Edit/TerrainEditWeightReader.h"
#include "../Edit/TerrainGridReading.h"
#include "../TerrainToolsLog.h"
#include "TerrainLayerAllowListKeep.h"
#include "TerrainLayerWeights.h"
#include "TerrainPaintBlock.h"
#include "TerrainPaintStart.h"
#include "TerrainSculptAccess.h"
#include "TerrainStrokeValues.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Guid.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Terrain/World/TerrainMergeKind.h>
#include <TerrainTools/Paint/TerrainPaint.h>
#include <TerrainTools/Sculpt/TerrainFlattenRule.h>
#include <TerrainTools/Sculpt/TerrainFlattenTarget.h>
#include <TerrainTools/Sculpt/TerrainHeightGrid.h>
#include <TerrainTools/Sculpt/TerrainSculpt.h>
#include <TerrainTools/World/TerrainPaintStroke.h>
#include <TerrainTools/World/TerrainPaintValues.h>
#include <TerrainTools/World/TerrainSculptValues.h>
#include <TerrainTools/World/TerrainStrokeBrush.h>
#include <TerrainTools/World/TerrainWorldEdit.h>
#include <World/World.h>

namespace rocks {

namespace {

constexpr float PaintStrokeMaxWeight = static_cast<float>(TerrainPaint::MaxWeight);
// Smooth가 붓 사각형보다 더 읽는 둘레다. 저역 통과 필터가 쓴다.
constexpr int32 PaintStrokeMargin = 1;

Result<IntRect> PaintFailed(const Guid& terrain, StringView what, ErrorCode error) noexcept {
    Log::Error(LogTerrainTools, "Terrain {Terrain} paint stroke could not {What}: {Error}", terrain,
               what, ErrorCodeName(error));
    return Result<IntRect>::Failure(error);
}

// 붓 값이 0보다 큰 정점마다 change(정점, 붓 값, weight)를 부른다.
template <typename Change>
void PaintForEach(const TerrainBrushValues& amounts, TerrainLayerWeights& weights,
                  Change&& change) noexcept {
    for (int32 y = amounts.bounds.min.y; y < amounts.bounds.max.y; ++y) {
        for (int32 x = amounts.bounds.min.x; x < amounts.bounds.max.x; ++x) {
            const float amount = amounts.At(x, y);
            if (amount > 0.0f) {
                change(IntVec2(x, y), amount, weights.At(x, y));
            }
        }
    }
}

IntRect PaintExpanded(const IntRect& rect, int32 margin) noexcept {
    return IntRect(IntVec2(rect.min.x - margin, rect.min.y - margin),
                   IntVec2(rect.max.x + margin, rect.max.y + margin));
}

// 도구 식이 고친 격자를 weight로 되돌린다.
void PaintTake(const TerrainBrushValues& amounts, const TerrainHeightGrid& grid,
               TerrainLayerWeights& weights) noexcept {
    PaintForEach(amounts, weights, [&](IntVec2 vertex, float, uint8& weight) noexcept {
        weight = static_cast<uint8>(
            math::Min(static_cast<int32>(grid.At(vertex.x, vertex.y)), TerrainPaint::MaxWeight));
    });
}

// weight에는 World 높이의 계단이 없다. 다른 방식은 Both로 본다.
TerrainFlattenMode PaintFlattenMode(TerrainFlattenMode mode) noexcept {
    return mode == TerrainFlattenMode::Raise || mode == TerrainFlattenMode::Lower
               ? mode
               : TerrainFlattenMode::Both;
}

void PaintNoise(const TerrainSculptValues& shared, const TerrainPaintValues& paint,
                const TerrainBrushValues& amounts, float curvedStrength, float plainStrength,
                TerrainLayerWeights& weights) noexcept {
    PaintForEach(amounts, weights, [&](IntVec2 vertex, float amount, uint8& weight) noexcept {
        const float sample = TerrainSculpt::SampleNoise(vertex.x, vertex.y, shared.noiseScale);
        weight = paint.usesTargetValue
                     ? TerrainPaint::ApproachNoise(weight, sample, paint.targetValue,
                                                   amount * plainStrength, shared.noiseMode)
                     : TerrainPaint::AddNoise(weight, sample,
                                              amount * curvedStrength * PaintStrokeMaxWeight,
                                              shared.noiseMode);
    });
}

} // namespace

TerrainPaintStroke::TerrainPaintStroke(TerrainPaintTool tool, const Guid& terrainGuid,
                                       const Guid& layerGuid, const AssetId& layerInfo) noexcept
    : tool_(tool), terrainGuid_(terrainGuid), layerGuid_(layerGuid), layerInfo_(layerInfo) {
}

TerrainPaintStroke::~TerrainPaintStroke() noexcept = default;

Result<void> TerrainPaintStroke::SetPeers(Span<const AssetId> layers) noexcept {
    peers_.Clear();
    return peers_.TryAppend(layers);
}

Result<IntRect> TerrainPaintStroke::Apply(World& world, const TerrainSculptValues& shared,
                                          const TerrainPaintValues& paint,
                                          const TerrainStrokeBrush& brush,
                                          Span<const TerrainBrushPosition> positions,
                                          bool isExclusive, TerrainChangeSink& sink) noexcept {
    using ApplyResult = Result<IntRect>;
    if (!paint.IsValid() || layerInfo_.IsNull()) {
        return ApplyResult::Failure(ErrorCode::InvalidArgument);
    }

    if (auto checked = TerrainSculptAccess::Check(world, terrainGuid_, layerGuid_); !checked) {
        return ApplyResult::Failure(checked.Error());
    }

    TerrainStrokeValues stroke;
    if (auto made =
            stroke.Evaluate(world, terrainGuid_, paint.BrushValues(shared), brush, positions, true);
        !made) {
        return ApplyResult::Failure(made.Error());
    }

    if (stroke.amounts.IsEmpty()) {
        return ApplyResult::Success(IntRect{});
    }

    const bool usesAllowList = paint.restriction == TerrainPaintingRestriction::AllowList;
    Array<ObjectHandle> painted(TerrainAllocator());
    if (usesAllowList) {
        if (auto found = FindTerrainLayerPainted(world, terrainGuid_, stroke.amounts.bounds,
                                                 layerGuid_, layerInfo_, painted);
            !found) {
            return PaintFailed(terrainGuid_, "find the painted components", found.Error());
        }
    }

    auto changed = ApplyBrush(world, shared, paint, stroke, positions, isExclusive, sink);
    if (!changed || changed.Value().IsEmpty()) {
        return changed;
    }

    if (usesAllowList) {
        if (auto kept = KeepTerrainLayerAllowed(world, terrainGuid_, changed.Value(), layerGuid_,
                                                layerInfo_, painted.View());
            !kept) {
            return PaintFailed(terrainGuid_, "add the layer to the layer allow lists",
                               kept.Error());
        }
    }

    if (auto requested = TerrainSculptAccess::RequestMerges(world, terrainGuid_, changed.Value(),
                                                            TerrainMergeKind::Weightmap);
        !requested) {
        return PaintFailed(terrainGuid_, "request the merge of a changed component",
                           requested.Error());
    }

    return changed;
}

Result<IntRect> TerrainPaintStroke::ApplyBrush(World& world, const TerrainSculptValues& shared,
                                               const TerrainPaintValues& paint,
                                               const TerrainStrokeValues& stroke,
                                               Span<const TerrainBrushPosition> positions,
                                               bool isExclusive, TerrainChangeSink& sink) noexcept {
    const TerrainBrushPosition& latest = positions[positions.Size() - 1];
    const Strength strength{TerrainPaint::Strength(paint.strength, rules_.strengthGamma) *
                                latest.pressure,
                            paint.strength * latest.pressure};
    if (!(strength.curved > 0.0f)) {
        return Result<IntRect>::Success(IntRect{});
    }

    const IntRect& bounds = stroke.amounts.bounds;
    const int32 margin = tool_ == TerrainPaintTool::Smooth ? PaintStrokeMargin : 0;
    auto opened = TerrainWorldEdit::Open(
        world, terrainGuid_, TerrainSculptAccess::Inclusive(PaintExpanded(bounds, margin)), sink);
    if (!opened) {
        return PaintFailed(terrainGuid_, "open the terrain", opened.Error());
    }

    TerrainWorldEdit& edit = opened.Value();
    const bool lowersPeers = tool_ == TerrainPaintTool::Paint && isExclusive && !latest.isInverted;
    // 첫 칸이 고른 layer이고 나머지는 함께 내릴 layer다.
    Array<TerrainLayerWeights> layers(TerrainAllocator());
    const usize count = 1 + (lowersPeers ? peers_.Size() : 0);
    if (auto reserved = layers.TryReserve(count); !reserved) {
        return PaintFailed(terrainGuid_, "read the layer weights", reserved.Error());
    }

    for (usize index = 0; index < count; ++index) {
        auto read = TerrainLayerWeights::Read(edit, layerGuid_,
                                              index == 0 ? layerInfo_ : peers_[index - 1], bounds);
        if (!read) {
            return PaintFailed(terrainGuid_, "read the layer weights", read.Error());
        }

        (void)layers.TryPushBack(Move(read.Value())); // 자리를 확보했다
    }

    if (tool_ == TerrainPaintTool::Paint) {
        if (auto painted = Paint(paint, stroke, strength.curved, latest.isInverted, layers.View());
            !painted) {
            return PaintFailed(terrainGuid_, "compute the new weights", painted.Error());
        }
    } else {
        auto reshaped =
            Reshape(edit, shared, paint, stroke, strength, positions[0].position, layers[0]);
        if (!reshaped) {
            return PaintFailed(terrainGuid_, "compute the new weights", reshaped.Error());
        }

        if (!reshaped.Value()) {
            return Result<IntRect>::Success(IntRect{});
        }
    }

    // 고른 layer가 막힌 component에서는 함께 내릴 layer도 그대로 둔다. 내리기만 하면 아무것도
    // 칠하지 않은 채 있던 칠이 사라진다.
    auto blocked = TerrainPaintBlock::Find(world, edit, layerGuid_, layerInfo_, paint.restriction);
    if (!blocked) {
        return PaintFailed(terrainGuid_, "read the painting restriction", blocked.Error());
    }

    IntRect changed;
    for (TerrainLayerWeights& layer : layers) {
        blocked.Value().Restore(edit, layer);
        auto written = layer.Write(edit);
        if (!written) {
            return PaintFailed(terrainGuid_, "write the new weights", written.Error());
        }

        changed = TerrainStrokeValues::Unite(changed, written.Value());
    }

    return Result<IntRect>::Success(changed);
}

Result<void> TerrainPaintStroke::Paint(const TerrainPaintValues& paint,
                                       const TerrainStrokeValues& stroke, float strength,
                                       bool isLowering, Span<TerrainLayerWeights> layers) noexcept {
    // UE처럼 목표 값을 쓰면 느린 시작이 없다.
    const bool isSlow = rules_.slowsStart && !paint.usesTargetValue;
    if (isSlow) {
        while (starts_.Size() < layers.Size()) {
            auto start = UniquePtr<TerrainPaintStart>::TryMake(TerrainAllocator());
            if (!start) {
                return Result<void>::Failure(start.Error());
            }

            if (auto added = starts_.TryPushBack(Move(start.Value())); !added) {
                return added;
            }
        }

        for (usize index = 0; index < layers.Size(); ++index) {
            if (auto covered = starts_[index]->Cover(stroke.amounts.bounds); !covered) {
                return covered;
            }
        }
    }

    const uint8 target = TerrainPaint::TargetWeight(paint.targetValue);
    for (usize index = 0; index < layers.Size(); ++index) {
        const bool lowers = isLowering || index > 0;
        PaintForEach(stroke.amounts, layers[index],
                     [&](IntVec2 vertex, float brush, uint8& weight) noexcept {
                         if (!lowers && paint.usesTargetValue) {
                             weight = TerrainPaint::Approach(weight, target, brush * strength);
                             return;
                         }

                         const uint8 source =
                             isSlow ? starts_[index]->Visit(vertex, weight, brush) : weight;
                         const int32 amount = TerrainPaint::Amount(brush, strength);
                         weight = lowers ? TerrainPaint::Lower(source, weight, amount)
                                         : TerrainPaint::Raise(source, weight, amount);
                     });
    }

    return Result<void>::Success();
}

Result<bool> TerrainPaintStroke::Reshape(const TerrainWorldEdit& edit,
                                         const TerrainSculptValues& shared,
                                         const TerrainPaintValues& paint,
                                         const TerrainStrokeValues& stroke,
                                         const Strength& strength, const Vec2d& pressed,
                                         TerrainLayerWeights& weights) noexcept {
    using ReshapeResult = Result<bool>;
    const TerrainBrushValues& amounts = stroke.amounts;
    if (tool_ == TerrainPaintTool::Noise) {
        PaintNoise(shared, paint, amounts, strength.curved, strength.plain, weights);
        return ReshapeResult::Success(true);
    }

    const bool isFlatten = tool_ == TerrainPaintTool::Flatten;
    if (isFlatten) {
        auto prepared = PrepareFlatten(edit, stroke, pressed);
        if (!prepared || !prepared.Value()) {
            return prepared;
        }
    }

    // 높이와 같은 식을 쓴다. weight를 높이 격자에 담아 넘긴다.
    TerrainHeightGrid grid;
    const TerrainEditWeightReader reader(edit, layerGuid_, layerInfo_);
    if (auto read = ReadTerrainGrid(
            edit, reader, PaintExpanded(amounts.bounds, isFlatten ? 0 : PaintStrokeMargin), grid);
        !read) {
        return read;
    }

    Result<void> made = Result<void>::Success();
    if (isFlatten) {
        TerrainFlattenRule rule;
        rule.mode = PaintFlattenMode(shared.flattenMode);
        TerrainSculpt::Flatten(amounts, strength.curved, rule,
                               TerrainFlattenTarget::FromHeight(*flatten_), grid);
    } else {
        made = shared.smoothsDetail
                   ? TerrainSculpt::SmoothDetail(amounts, strength.curved, shared.detailScale, grid)
                   : TerrainSculpt::Smooth(amounts, strength.curved, shared.smoothRadius, grid);
    }

    if (!made) {
        return ReshapeResult::Failure(made.Error());
    }

    PaintTake(amounts, grid, weights);
    return ReshapeResult::Success(true);
}

Result<bool> TerrainPaintStroke::PrepareFlatten(const TerrainWorldEdit& edit,
                                                const TerrainStrokeValues& stroke,
                                                const Vec2d& pressed) noexcept {
    if (flatten_.HasValue()) {
        return Result<bool>::Success(true);
    }

    TerrainHeightGrid corners;
    const TerrainEditWeightReader reader(edit, layerGuid_, layerInfo_);
    auto read = ReadTerrainGridCorners(reader, stroke.space->extent, pressed, corners);
    if (read && read.Value()) {
        flatten_ =
            static_cast<uint8>(TerrainFlattenTarget::FromVertices(corners, pressed, false).height);
    }

    return read;
}

Result<void> TerrainPaintStroke::FindComponents(World& world, const TerrainSculptValues& shared,
                                                const TerrainPaintValues& paint,
                                                const TerrainStrokeBrush& brush,
                                                Span<const TerrainBrushPosition> positions,
                                                Array<ObjectHandle>& out) const noexcept {
    out.Clear();
    if (!paint.IsValid()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    TerrainStrokeValues stroke;
    auto made =
        stroke.Evaluate(world, terrainGuid_, paint.BrushValues(shared), brush, positions, true);
    return made ? stroke.FindComponents(out) : Move(made);
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
