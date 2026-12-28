// 영역 상자를 놓는 규칙(Docs/Design/Terrain 8.9.7절).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../World/TerrainLayerWeights.h"
#include "../World/TerrainSculptAccess.h"
#include "../World/TerrainStrokeValues.h"

#include <Core/Error.h>
#include <Core/Math/MathUtility.h>
#include <Terrain/TerrainAllocator.h>
#include <Terrain/TerrainHeightCodec.h>
#include <Terrain/World/TerrainInfo.h>
#include <Terrain/World/TerrainSelection.h>
#include <Terrain/World/TerrainWorldSubsystem.h>
#include <TerrainTools/Edit/TerrainDiscardChangeSink.h>
#include <TerrainTools/Region/TerrainRegionFrame.h>
#include <TerrainTools/Region/TerrainRegionPlacement.h>
#include <TerrainTools/Sculpt/TerrainLayerHeights.h>
#include <TerrainTools/World/TerrainBrushSpace.h>
#include <TerrainTools/World/TerrainWorldEdit.h>
#include <World/World.h>

namespace rocks {

namespace {

// 상자의 바닥과 천장이 땅에서 떨어지는 로컬 높이다(UE MarginZ).
constexpr double RegionPlacementMargin = 3.0;
constexpr double RegionPlacementQuarter = 90.0;

IntRect RegionPlacementClip(const IntRect& rect, const IntRect& extent) noexcept {
    const IntRect clipped(
        IntVec2(math::Max(rect.min.x, extent.min.x), math::Max(rect.min.y, extent.min.y)),
        IntVec2(math::Min(rect.max.x, extent.max.x), math::Min(rect.max.y, extent.max.y)));
    return clipped.IsEmpty() ? IntRect{} : clipped;
}

double RegionPlacementSnap(double value, double interval) noexcept {
    return math::Floor(value / interval + 0.5) * interval;
}

} // namespace

IntRect TerrainRegionPlacement::DefaultVertices(const TerrainBrushSpace& space) noexcept {
    const IntRect& extent = space.extent;
    const int32 half = space.quads / 2;
    // extent의 폭이 int32 안이므로 넘치지 않는다.
    const IntVec2 low(extent.min.x + (extent.max.x - 1 - extent.min.x) / 2 - half,
                      extent.min.y + (extent.max.y - 1 - extent.min.y) / 2 - half);
    return IntRect(low, IntVec2(low.x + space.quads + 1, low.y + space.quads + 1));
}

Result<IntRect> TerrainRegionPlacement::SelectedVertices(const TerrainInfo& info) noexcept {
    using VerticesResult = Result<IntRect>;
    const TerrainSelection& selection = info.Selection();
    IntRect covered;
    if (selection.HasAnyRegion()) {
        Array<IntVec2> tiles(TerrainAllocator());
        if (auto listed = selection.RegionTiles(tiles); !listed) {
            return VerticesResult::Failure(listed.Error());
        }

        const int32 side = selection.ComponentSizeQuads();
        Array<float> values(TerrainAllocator());
        for (const IntVec2 tile : tiles) {
            if (auto copied = selection.CopyTile(tile, values); !copied) {
                return VerticesResult::Failure(copied.Error());
            }

            for (usize index = 0; index < values.Size(); ++index) {
                if (values[index] > 0.0f) {
                    const int32 place = static_cast<int32>(index);
                    TerrainStrokeValues::Include(covered, IntVec2(tile.x * side + place % side,
                                                                  tile.y * side + place / side));
                }
            }
        }

        return VerticesResult::Success(covered);
    }

    Array<ObjectHandle> components(TerrainAllocator());
    if (auto listed = selection.SelectedComponents(components); !listed) {
        return VerticesResult::Failure(listed.Error());
    }

    const int32 quads = info.ComponentSizeQuads();
    for (const ObjectHandle component : components) {
        if (const Optional<IntVec2> key = info.ComponentKey(component); key.HasValue()) {
            const IntVec2 low(key->x * quads, key->y * quads);
            TerrainStrokeValues::Include(covered, low);
            TerrainStrokeValues::Include(covered, IntVec2(low.x + quads, low.y + quads));
        }
    }

    return VerticesResult::Success(covered);
}

Result<TerrainRegionBox> TerrainRegionPlacement::Fit(World& world, const Guid& terrainGuid,
                                                     const Guid& layerGuid,
                                                     const IntRect& vertices) noexcept {
    using FitResult = Result<TerrainRegionBox>;
    if (vertices.IsEmpty()) {
        return FitResult::Failure(ErrorCode::InvalidArgument);
    }

    auto* subsystem = world.GetSubsystem<TerrainWorldSubsystem>();
    const Optional<TerrainBrushSpace> space = subsystem != nullptr
                                                  ? TerrainBrushSpace::Of(*subsystem, terrainGuid)
                                                  : Optional<TerrainBrushSpace>();
    const IntRect held = space ? RegionPlacementClip(vertices, space->extent) : IntRect{};
    if (held.IsEmpty()) {
        return FitResult::Failure(ErrorCode::NotFound);
    }

    TerrainDiscardChangeSink discard;
    auto opened =
        TerrainWorldEdit::Open(world, terrainGuid, TerrainSculptAccess::Inclusive(held), discard);
    if (!opened) {
        return FitResult::Failure(opened.Error());
    }

    auto heights = TerrainLayerHeights::Read(opened.Value(), layerGuid, held, false);
    if (!heights) {
        return FitResult::Failure(heights.Error());
    }

    const bool hasGaps = heights.Value().HasGaps();
    uint16 low = 0xFFFF;
    uint16 high = 0;
    bool hasVertex = false;
    for (int32 y = held.min.y; y < held.max.y; ++y) {
        for (int32 x = held.min.x; x < held.max.x; ++x) {
            if (!hasGaps || TerrainLayerWeights::HasVertex(opened.Value(), IntVec2(x, y))) {
                const uint16 height = heights.Value().Before(x, y);
                low = math::Min(low, height);
                high = math::Max(high, height);
                hasVertex = true;
            }
        }
    }

    if (!hasVertex) {
        return FitResult::Failure(ErrorCode::NotFound);
    }

    const double bottom =
        static_cast<double>(TerrainHeightCodec::ToLocalHeight(low)) - RegionPlacementMargin;
    const double top =
        static_cast<double>(TerrainHeightCodec::ToLocalHeight(high)) + RegionPlacementMargin;
    const double spacing = space->VertexSpacing();
    TerrainRegionBox box;
    box.location = space->toWorld.TransformPoint(
        Vec3d((static_cast<double>(vertices.min.x) + vertices.max.x - 1.0) * 0.5,
              (static_cast<double>(vertices.min.y) + vertices.max.y - 1.0) * 0.5, bottom));
    box.size = Vec3d((static_cast<double>(vertices.max.x) - vertices.min.x) * spacing,
                     (static_cast<double>(vertices.max.y) - vertices.min.y) * spacing,
                     (top - bottom) * math::Abs(space->toWorld.scale.z));
    return FitResult::Success(box);
}

Result<TerrainRegionBox> TerrainRegionPlacement::Snap(const TerrainRegionBox& box,
                                                      const TerrainBrushSpace& space,
                                                      int32 interval) noexcept {
    using SnapResult = Result<TerrainRegionBox>;
    auto framed = TerrainRegionFrame::Of(box, space);
    if (interval < 1 || !framed) {
        return SnapResult::Failure(ErrorCode::InvalidArgument);
    }

    const TerrainRegionFrame& frame = framed.Value();
    TerrainRegionBox snapped = box;
    snapped.yaw = RegionPlacementSnap(math::UnwindDegrees(box.yaw), RegionPlacementQuarter);
    // 90도나 270도면 상자의 Y가 지형의 X를 따른다.
    const bool isTurned = math::Abs(math::Abs(snapped.yaw) - RegionPlacementQuarter) < 1.0;
    const double halfX = ((isTurned ? frame.size.y : frame.size.x) - 1.0) * 0.5;
    const double halfY = ((isTurned ? frame.size.x : frame.size.y) - 1.0) * 0.5;
    const double step = static_cast<double>(interval);
    snapped.location = space.toWorld.TransformPoint(
        Vec3d(RegionPlacementSnap(frame.center.x - halfX, step) + halfX,
              RegionPlacementSnap(frame.center.y - halfY, step) + halfY, frame.baseHeight));
    return SnapResult::Success(snapped);
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
