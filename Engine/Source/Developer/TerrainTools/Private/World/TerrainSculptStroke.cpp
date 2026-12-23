// 붓 도구의 적용 한 번(Docs/Design/Terrain 8.9.2절).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../TerrainToolsLog.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Guid.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Transform.h>
#include <Core/Move.h>
#include <Terrain/TerrainHeightCodec.h>
#include <Terrain/World/TerrainInfo.h>
#include <Terrain/World/TerrainMergeKind.h>
#include <Terrain/World/TerrainWorldSubsystem.h>
#include <TerrainTools/Brush/TerrainBrushValues.h>
#include <TerrainTools/Brush/TerrainCircleBrush.h>
#include <TerrainTools/Edit/TerrainEditData.h>
#include <TerrainTools/Sculpt/TerrainLayerHeights.h>
#include <TerrainTools/Sculpt/TerrainSculpt.h>
#include <TerrainTools/World/TerrainBrushSpace.h>
#include <TerrainTools/World/TerrainSculptStroke.h>
#include <TerrainTools/World/TerrainStrokeBrush.h>
#include <TerrainTools/World/TerrainToolLayer.h>
#include <TerrainTools/World/TerrainWorldEdit.h>
#include <World/World.h>

namespace rocks {

// 적용 한 번이 보는 지형의 자리와 크기다.
struct TerrainSculptStroke::Frame {
    TerrainWorldSubsystem* subsystem = nullptr;
    TerrainBrushSpace space;
};

namespace {

// 붓 사각형보다 더 읽는 둘레다. 법선과 저역 통과 필터가 쓴다.
constexpr int32 SculptMargin = 1;

Result<IntRect> SculptFailed(const Guid& terrain, StringView what, ErrorCode error) noexcept {
    Log::Error(LogTerrainTools, "Terrain {Terrain} sculpt stroke could not {What}: {Error}",
               terrain, what, ErrorCodeName(error));
    return Result<IntRect>::Failure(error);
}

TerrainVertexRect SculptInclusive(const IntRect& rect) noexcept {
    return {rect.min, IntVec2(rect.max.x - 1, rect.max.y - 1)};
}

} // namespace

TerrainSculptStroke::TerrainSculptStroke(TerrainSculptTool tool, const Guid& terrainGuid,
                                         const Guid& layerGuid) noexcept
    : tool_(tool), terrainGuid_(terrainGuid), layerGuid_(layerGuid) {
}

Result<IntRect> TerrainSculptStroke::Apply(World& world, const TerrainSculptValues& values,
                                           const TerrainStrokeBrush& brush,
                                           Span<const TerrainBrushPosition> positions,
                                           double seconds, TerrainChangeSink& sink) noexcept {
    using ApplyResult = Result<IntRect>;
    if (!values.IsValid() || !math::IsFinite(seconds)) {
        return ApplyResult::Failure(ErrorCode::InvalidArgument);
    }

    // 편집 소스는 EditObjects를 거치지 않으므로 편집 진입을 직접 본다.
    if (auto entered = world.Objects().CheckEditEntry(world.Access()); !entered) {
        return ApplyResult::Failure(entered.Error());
    }

    auto refusal = CheckTerrainToolLayer(world, terrainGuid_, layerGuid_);
    if (!refusal) {
        return ApplyResult::Failure(refusal.Error());
    }

    if (refusal.Value() != TerrainEditLayerRefusal::None) {
        return ApplyResult::Failure(ErrorCode::PermissionDenied);
    }

    // 위 검사가 subsystem과 지형이 있음을 확인했다.
    Frame frame;
    frame.subsystem = world.GetSubsystem<TerrainWorldSubsystem>();
    const Optional<TerrainBrushSpace> space = TerrainBrushSpace::Of(*frame.subsystem, terrainGuid_);
    if (!space) {
        return ApplyResult::Failure(ErrorCode::NotFound);
    }

    frame.space = *space;
    const double spacing = space->VertexSpacing();
    if (!(spacing > 0.0)) {
        return ApplyResult::Failure(ErrorCode::InvalidArgument);
    }

    TerrainCircleBrush circle;
    circle.radius = static_cast<float>(static_cast<double>(values.brushRadius) / spacing);
    circle.falloff = values.brushFalloff;
    circle.shape = values.brushShape;
    TerrainBrushValues amounts;
    if (auto evaluated = brush.Evaluate(circle, positions, *space, amounts); !evaluated) {
        return ApplyResult::Failure(evaluated.Error());
    }

    if (values.usesRegion) {
        if (auto masked = amounts.ApplyMask(space->info->Selection(), values.invertsRegion);
            !masked) {
            return ApplyResult::Failure(masked.Error());
        }
    }

    if (amounts.IsEmpty()) {
        return ApplyResult::Success(IntRect{});
    }

    auto changed = ApplyBrush(world, values, frame, amounts, positions, seconds, sink);
    if (!changed || changed.Value().IsEmpty()) {
        return changed;
    }

    // 병합은 component마다 예약한다. 겹친 정점을 가진 이웃도 값이 바뀌었다.
    const TerrainVertexRect vertices = SculptInclusive(changed.Value());
    const IntVec2 first = TerrainWorldEdit::FirstKey(vertices, space->quads);
    const IntVec2 last = TerrainWorldEdit::LastKey(vertices, space->quads);
    for (int32 y = first.y; y <= last.y; ++y) {
        for (int32 x = first.x; x <= last.x; ++x) {
            const ObjectHandle component = space->info->FindComponent(IntVec2(x, y));
            if (component.IsNull()) {
                continue;
            }

            auto requested =
                frame.subsystem->RequestMerge(terrainGuid_, component, TerrainMergeKind::Heightmap);
            if (!requested) {
                return SculptFailed(terrainGuid_, "request the merge of a changed component",
                                    requested.Error());
            }
        }
    }

    return changed;
}

Result<IntRect> TerrainSculptStroke::ApplyBrush(World& world, const TerrainSculptValues& values,
                                                const Frame& frame, const TerrainBrushValues& brush,
                                                Span<const TerrainBrushPosition> positions,
                                                double seconds, TerrainChangeSink& sink) noexcept {
    const IntRect rect(
        IntVec2(brush.bounds.min.x - SculptMargin, brush.bounds.min.y - SculptMargin),
        IntVec2(brush.bounds.max.x + SculptMargin, brush.bounds.max.y + SculptMargin));
    auto opened = TerrainWorldEdit::Open(world, terrainGuid_, SculptInclusive(rect), sink);
    if (!opened) {
        return SculptFailed(terrainGuid_, "open the terrain", opened.Error());
    }

    TerrainWorldEdit& edit = opened.Value();
    if (tool_ == TerrainSculptTool::Flatten) {
        auto prepared = PrepareFlatten(edit, values, frame, positions[0].position);
        if (!prepared) {
            return SculptFailed(terrainGuid_, "read the height to flatten to", prepared.Error());
        }

        if (!prepared.Value()) {
            return Result<IntRect>::Success(IntRect{});
        }
    }

    const bool readsBelow =
        tool_ == TerrainSculptTool::Smooth || tool_ == TerrainSculptTool::Flatten;
    auto heights =
        TerrainLayerHeights::Read(edit, layerGuid_, rect, readsBelow && values.combinesLayers);
    if (!heights) {
        return SculptFailed(terrainGuid_, "read the heights", heights.Error());
    }

    const Vec3d& scale = frame.space.toWorld.scale;
    TerrainHeightGrid& grid = heights.Value().Grid();
    Result<void> sculpted = Result<void>::Success();
    switch (tool_) {
    case TerrainSculptTool::Sculpt: {
        const bool isLowering = positions[positions.Size() - 1].isInverted;
        const float amount =
            TerrainSculpt::RaiseAmount(values.strength, values.brushRadius, scale.z, seconds);
        if (values.usesClay) {
            sculpted = TerrainSculpt::RaiseClay(brush, amount, isLowering, scale, grid);
        } else {
            TerrainSculpt::Raise(brush, amount, isLowering, grid);
        }

        break;
    }
    case TerrainSculptTool::Erase:
        TerrainSculpt::Erase(brush, values.strength, grid);
        break;
    case TerrainSculptTool::Smooth:
        sculpted =
            values.smoothsDetail
                ? TerrainSculpt::SmoothDetail(brush, values.strength, values.detailScale, grid)
                : TerrainSculpt::Smooth(brush, values.strength, values.smoothRadius, grid);
        break;
    case TerrainSculptTool::Flatten: {
        TerrainFlattenRule rule;
        rule.mode = values.flattenMode;
        rule.interval = values.terraceInterval;
        rule.smoothness = values.terraceSmoothness;
        rule.scaleZ = scale.z;
        rule.originZ = frame.space.toWorld.translation.z;
        TerrainSculpt::Flatten(brush, values.strength, rule, *flatten_, grid);
        break;
    }
    case TerrainSculptTool::Noise:
        TerrainSculpt::AddNoise(
            brush, TerrainSculpt::NoiseAmount(values.strength, values.brushRadius, scale.z),
            values.noiseMode, values.noiseScale, grid);
        break;
    }

    if (!sculpted) {
        return SculptFailed(terrainGuid_, "compute the new heights", sculpted.Error());
    }

    auto written = heights.Value().Write(edit);
    return written ? Move(written)
                   : SculptFailed(terrainGuid_, "write the new heights", written.Error());
}

Result<bool> TerrainSculptStroke::PrepareFlatten(const TerrainWorldEdit& edit,
                                                 const TerrainSculptValues& values,
                                                 const Frame& frame,
                                                 const Vec2d& position) noexcept {
    using FlattenResult = Result<bool>;
    if (values.usesFlattenHeight) {
        const double scaleZ = frame.space.toWorld.scale.z;
        if (scaleZ == 0.0) {
            return FlattenResult::Success(false);
        }

        const double local =
            (static_cast<double>(values.flattenHeight) - frame.space.toWorld.translation.z) /
            scaleZ;
        flatten_ = TerrainFlattenTarget::FromHeight(
            TerrainHeightCodec::FromLocalHeight(static_cast<float>(local)));
        return FlattenResult::Success(true);
    }

    if (flatten_.HasValue() && !values.picksEachTime) {
        return FlattenResult::Success(true);
    }

    // 지형 밖의 자리에는 읽을 높이가 없다. 정수로 바꾸기 전에 거른다.
    const IntRect& extent = frame.space.extent;
    const bool isOnTerrain = position.x >= static_cast<double>(extent.min.x) &&
                             position.y >= static_cast<double>(extent.min.y) &&
                             position.x <= static_cast<double>(extent.max.x - 1) &&
                             position.y <= static_cast<double>(extent.max.y - 1);
    if (!isOnTerrain) {
        return FlattenResult::Success(false);
    }

    // 자리를 둘러싼 칸을 읽는다. 자리가 빈 칸과의 경계 위면 component가 있는 쪽 칸을 쓴다.
    const IntVec2 cell(math::FloorToInt32(position.x), math::FloorToInt32(position.y));
    const IntVec2 cells[] = {cell, IntVec2(cell.x - 1, cell.y), IntVec2(cell.x, cell.y - 1),
                             IntVec2(cell.x - 1, cell.y - 1)};
    for (const IntVec2& low : cells) {
        const bool holdsPosition = position.x <= static_cast<double>(low.x) + 1.0 &&
                                   position.y <= static_cast<double>(low.y) + 1.0;
        if (!holdsPosition) {
            continue;
        }

        TerrainHeightGrid corners;
        if (auto reset = corners.Reset(IntRect(low, IntVec2(low.x + 2, low.y + 2))); !reset) {
            return FlattenResult::Failure(reset.Error());
        }

        // 합쳐 계산할 때의 기준은 모든 layer를 합친 최종 높이다.
        const TerrainVertexRect vertices = SculptInclusive(corners.bounds);
        auto read = values.combinesLayers
                        ? edit.Data().ReadMergedHeights(vertices, corners.heights.View())
                        : edit.Data().ReadHeights(layerGuid_, vertices, corners.heights.View());
        if (!read) {
            return FlattenResult::Failure(read.Error());
        }

        if (read.Value().skippedVertices == 0) {
            flatten_ = TerrainFlattenTarget::FromVertices(corners, position, values.followsSlope);
            return FlattenResult::Success(true);
        }
    }

    return FlattenResult::Success(false);
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
