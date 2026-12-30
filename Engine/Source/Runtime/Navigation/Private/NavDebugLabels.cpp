#include "NavDebugLabels.h"

#include "NavBoundsTiles.h"
#include "NavCoordinates.h"
#include "NavDebugLift.h"
#include "NavDebugUnits.h"
#include "NavMeshState.h"

#include <Core/Containers/Array.h>
#include <Core/Math/MathUtility.h>
#include <Core/Text/NamePool.h>
#include <Core/Text/StringBuilder.h>
#include <Navigation/NavDebugGeometry.h>
#include <Navigation/NavDebugGeometryOptions.h>
#include <World/Navigation/NavLocation.h>
#include <Navigation/NavMesh.h>
#include <Navigation/NavigationAllocator.h>
#include <World/Debug/DebugTextBatch.h>

// navmesh의 글자다(Docs/Design/Navigation 9.7절). 내용은 UE NavMeshRenderingComponent.cpp와 같다.
namespace rocks::navigation {

namespace {

// 다각형 하나의 네 줄이 넉넉히 드는 크기다.
constexpr usize LabelBytes = 256;
// tile 글자의 자리를 찾는 수평 범위(tile 폭의 비율)다. 가운데 바로 아래부터 찾는다(UE).
constexpr double TileLabelReaches[] = {0.01, 0.5};

// navmesh 하나의 글자를 넣는다.
class NavMeshLabeler {
public:
    NavMeshLabeler(NavMesh& navMesh, const NavDebugLabelOptions& labels,
                   const NavDebugDrawOptions& drawing, const Vec3d& viewer,
                   DebugTextBatch& out) noexcept
        : navMesh_(navMesh), state_(*NavMeshInternal::StateOf(navMesh)), labels_(labels),
          distance_(drawing.distance), viewer_(viewer), lift_(DebugLift(navMesh, drawing.offset)),
          out_(out), geometry_(NavigationAllocator()) {
    }

    Result<void> Add() noexcept {
        Array<NavTileCoord> tiles(NavigationAllocator());
        if (auto listed = navMesh_.AppendTileCoordsNear(viewer_, distance_, tiles); !listed) {
            return listed;
        }

        for (const NavTileCoord tile : tiles) {
            if (out_.IsFull()) {
                break;
            }

            AddTile(tile);
            if (labels_.WantsPolygons()) {
                if (auto added = AddPolygons(tile); !added) {
                    return added;
                }
            }
        }

        return Result<void>::Success();
    }

    // 글자를 붙인 다각형의 area 번호와 이름을 줄로 내고 빈 줄로 끝낸다.
    void AddAreaLines(NamePool* names) noexcept {
        bool titled = false;
        for (usize area = 0; area < NavMaxAreas; ++area) {
            if (!seenAreas_[area]) {
                continue;
            }

            if (!titled) {
                titled = true;
                out_.AddLine("Areas:");
            }

            char buffer[LabelBytes];
            FixedStringBuilder line(buffer);
            line.AppendFormat("  {}", area);
            const NavAreaTable& areas = navMesh_.Areas();
            if (names != nullptr && areas.IsDefined(area) &&
                !areas.Definition(area).name.IsNone()) {
                if (Result<NameLease> name = names->Acquire(areas.Definition(area).name)) {
                    line.AppendFormat(": {}", name.Value().View());
                }
            }

            out_.AddLine(line.View());
        }

        if (titled) {
            out_.AddLine("");
        }
    }

private:
    bool IsNear(const Vec3d& point) const noexcept {
        return math::Square(point.x - viewer_.x) + math::Square(point.y - viewer_.y) <=
               math::Square(distance_);
    }

    void AddLabel(const Vec3d& point, StringView text) noexcept {
        if (IsNear(point)) {
            out_.AddLabel(point + lift_, text);
        }
    }

    // tile 상자의 윗면 가운데에서 아래로 가장 가까운 면이다. 없으면 윗면 가운데 그대로다.
    Vec3d TileLabelLocation(const dtMeshTile& tile) noexcept {
        const Vec3d a = FromRecastPoint(tile.header->bmin, state_.origin);
        const Vec3d b = FromRecastPoint(tile.header->bmax, state_.origin);
        const Vec3d top((a.x + b.x) * 0.5, (a.y + b.y) * 0.5, math::Max(a.z, b.z));
        const double height = math::Abs(b.z - a.z);
        for (const double reach : TileLabelReaches) {
            const double side = static_cast<double>(state_.plan.tileWidth) * reach;
            if (const Result<NavLocation> found =
                    navMesh_.ProjectPoint(top, Vec3d(side, side, height))) {
                return found.Value().location;
            }
        }

        return top;
    }

    void AddTile(NavTileCoord coord) noexcept {
        const uint64* buildTime =
            labels_.buildTimes ? state_.tileBuildNanoseconds.Find(TileKeyOf(coord)) : nullptr;
        const dtMeshTile* tile = state_.mesh->getTileAt(coord.x, coord.y, 0);
        if ((!labels_.tiles && buildTime == nullptr) || tile == nullptr) {
            return;
        }

        const Vec3d location = TileLabelLocation(*tile);
        char buffer[LabelBytes];
        FixedStringBuilder text(buffer);
        if (labels_.tiles) {
            text.AppendFormat("({},{})", coord.x, coord.y);
        }

        if (buildTime != nullptr) {
            text.AppendFormat("{}{:.2f} ms", text.View().IsEmpty() ? "" : "\n",
                              static_cast<double>(*buildTime) / NanosecondsPerMillisecond);
        }

        AddLabel(location, text.View());
    }

    Result<void> AddPolygons(NavTileCoord coord) noexcept {
        NavDebugGeometryOptions parts;
        parts.triangles = false;
        parts.polyEdges = false;
        parts.boundaryEdges = false;
        parts.links = false;
        geometry_.Clear();
        if (auto extracted = navMesh_.AppendDebugGeometry(coord, parts, geometry_); !extracted) {
            return extracted;
        }

        for (const NavDebugPolygon& polygon : geometry_.polygons) {
            AddPolygon(polygon);
        }

        return Result<void>::Success();
    }

    void AddPolygon(const NavDebugPolygon& polygon) noexcept {
        const NavAreaTable& areas = navMesh_.Areas();
        char buffer[LabelBytes];
        FixedStringBuilder text(buffer);
        const auto startLine = [&]() noexcept {
            if (!text.View().IsEmpty()) {
                text.Append("\n");
            }
        };
        if (labels_.polygonIndices) {
            text.AppendFormat("Index Tile/Poly: [{} : {}]", polygon.tile, polygon.index);
        }

        if (labels_.polygonCosts) {
            startLine();
            text.AppendFormat("Cost Default/Fixed: [{:.3f} : {:.3f}]",
                              static_cast<double>(areas.TravelCost(polygon.area)),
                              static_cast<double>(areas.EnteringCost(polygon.area)));
        }

        if (labels_.polygonFlags) {
            startLine();
            text.AppendFormat("Flags Poly/Area: [{:#x} : {:#x}]", polygon.flags,
                              areas.Flags(polygon.area));
        }

        if (labels_.polygonAreas) {
            startLine();
            text.AppendFormat("AreaID: {}", polygon.area);
            seenAreas_[polygon.area] = seenAreas_[polygon.area] || IsNear(polygon.center);
        }

        AddLabel(polygon.center, text.View());
    }

    NavMesh& navMesh_;
    const NavMesh::State& state_;
    const NavDebugLabelOptions& labels_;
    double distance_;
    Vec3d viewer_;
    Vec3d lift_;
    DebugTextBatch& out_;
    NavDebugGeometry geometry_;
    bool seenAreas_[NavMaxAreas] = {};
};

} // namespace

Result<void> AddNavMeshLabels(NavMesh& navMesh, const NavDebugLabelOptions& labels,
                              const NavDebugDrawOptions& drawing, NamePool* names,
                              const Vec3d& viewer, DebugTextBatch& out) noexcept {
    // 거리 0은 AppendTileCoordsNear에서 모두라는 뜻이다.
    if (!navMesh.IsValid() || labels.IsEmpty() || drawing.distance <= 0.0) {
        return Result<void>::Success();
    }

    NavMeshLabeler labeler(navMesh, labels, drawing, viewer, out);
    Result<void> added = labeler.Add();
    labeler.AddAreaLines(names);
    return added;
}

} // namespace rocks::navigation
