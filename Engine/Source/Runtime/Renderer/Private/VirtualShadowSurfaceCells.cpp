#include <Renderer/VirtualShadowSurfaceCells.h>

#include "RowInstances.h"

#include <Core/Math/MathUtility.h>
#include <Core/Math/Vector2.h>
#include <RenderData/MaterialEnums.h>
#include <Renderer/RenderMaterialTable.h>
#include <Renderer/RenderScene.h>
#include <Renderer/Renderer.h>
#include <Renderer/VirtualShadowCoarsePages.h>
#include <Renderer/VirtualShadowDetail.h>
#include <Renderer/VirtualShadowMapList.h>
#include <Renderer/VirtualShadowProjection.h>
#include <Renderer/VirtualShadowScreen.h>
#include <Shared/VirtualShadowLayout.h>

namespace rocks::render {

namespace virtual_shadow_surface_cells {

namespace layout = virtual_shadow_layout;

// 맵 한 변의 칸 수다.
constexpr int32 MapCells = layout::VirtualShadowMapTexels / layout::VirtualShadowMaskCellTexels;
// 상자들의 칸을 이 폭의 타일마다 모은다. 상자의 수와 상관없이 표시의 수가 정해진다.
constexpr int32 TileCells = 64;
constexpr int32 TileSide = MapCells / TileCells;
// 끝이 없는 상자의 반폭(cm)이다.
constexpr double Endless = 1.0e15;
// 셰이더가 단정밀도로 잰 거리와의 상대 차이다.
constexpr double DistanceSlack = 1.0e-4;

// 양 끝을 포함하는 칸 사각형이다. 비었으면 low가 high보다 크다.
struct CellRect {
    int32 low[2] = {MapCells, MapCells};
    int32 high[2] = {-1, -1};

    bool IsEmpty() const noexcept {
        return low[0] > high[0] || low[1] > high[1];
    }

    void Add(const CellRect& other) noexcept {
        for (uint32 axis = 0; axis < 2; ++axis) {
            low[axis] = math::Min(low[axis], other.low[axis]);
            high[axis] = math::Max(high[axis], other.high[axis]);
        }
    }
};

// 카메라에서 상자까지의 가장 짧은 거리와 가장 먼 거리다.
struct DistanceRange {
    double nearest = 0.0;
    double farthest = 0.0;
};

DistanceRange DistancesOf(const VirtualShadowSurfaceBox& box, const Vec3d& camera) noexcept {
    const Vec3d offset = box.center - camera;
    const auto gap = [](double center, double extent) noexcept {
        return math::Max(math::Abs(center) - extent, 0.0);
    };
    const Vec3d near(gap(offset.x, box.extent.x), gap(offset.y, box.extent.y),
                     gap(offset.z, box.extent.z));
    const Vec3d far(math::Abs(offset.x) + box.extent.x, math::Abs(offset.y) + box.extent.y,
                    math::Abs(offset.z) + box.extent.z);
    return {near.Length() * (1.0 - DistanceSlack), far.Length() * (1.0 + DistanceSlack)};
}

// 화소가 읽는 단계다. 셰이더의 VirtualShadowClipmapStep과 같은 식이고, 맵의 범위로 자르기 전이다.
int32 LevelAt(const VirtualShadowMap& map, bool orthographic, double distance) noexcept {
    return orthographic ? VirtualShadowOrthoClipmapLevelAt(distance, map.detailBias, 0.0, 0.0)
                        : VirtualShadowClipmapLevelAt(distance, map.detailBias);
}

// 한 맵에서 상자를 칸으로 옮긴다.
class MapProjection {
public:
    MapProjection(const VirtualShadowMap& map, const VirtualShadowScreen& screen) noexcept
        : map_(&map), texelSize_(VirtualShadowTexelSize(map.projection, 1.0)) {
        // 반투명은 광선을 쏘지 않고 한 번 읽는다. 각반지름이 0일 때의 폭이면 된다.
        reach_ = VirtualShadowMaskReachOf(0.0, texelSize_, screen).radius;
        // 이 단계를 읽는 점은 카메라에서 이 거리 안에 있다.
        const double around =
            math::Min(VirtualShadowClipmapRadius(map.level) / texelSize_, WholeMap) + reach_;
        const Vec2d camera = TexelOf(screen.camera);
        low_ = Vec2d(camera.x - around, camera.y - around);
        high_ = Vec2d(camera.x + around, camera.y + around);
    }

    CellRect CellsOf(const VirtualShadowSurfaceBox& box) const noexcept {
        const Vec2d center = TexelOf(box.center);
        const double wideX = WidthAlong(map_->projection.axisX, box.extent);
        const double wideY = WidthAlong(map_->projection.axisY, box.extent);
        CellRect rect;
        rect.low[0] = CellAt(math::Max(center.x - wideX, low_.x));
        rect.low[1] = CellAt(math::Max(center.y - wideY, low_.y));
        rect.high[0] = CellAt(math::Min(center.x + wideX, high_.x));
        rect.high[1] = CellAt(math::Min(center.y + wideY, high_.y));
        const bool outside = center.x - wideX > high_.x || center.x + wideX < low_.x ||
                             center.y - wideY > high_.y || center.y + wideY < low_.y;
        return outside ? CellRect{} : rect;
    }

private:
    static constexpr double WholeMap = layout::VirtualShadowMapTexels;

    Vec2d TexelOf(const Vec3d& position) const noexcept {
        return VirtualShadowTexelOf(VirtualShadowClipOf(map_->projection, position));
    }

    double WidthAlong(const Vec3d& axis, const Vec3d& extent) const noexcept {
        const double width = math::Abs(axis.x) * extent.x + math::Abs(axis.y) * extent.y +
                             math::Abs(axis.z) * extent.z;
        return width / texelSize_ + reach_;
    }

    static int32 CellAt(double texel) noexcept {
        return math::FloorToInt32(math::Clamp(texel, 0.0, WholeMap - 1.0) /
                                  layout::VirtualShadowMaskCellTexels);
    }

    const VirtualShadowMap* map_;
    double texelSize_ = 1.0;
    double reach_ = 0.0;
    // 카메라 둘레의 texel 범위다.
    Vec2d low_;
    Vec2d high_;
};

// 맵 하나에서 켤 칸이다.
class CellTiles {
public:
    void Add(const CellRect& rect) noexcept {
        if (rect.IsEmpty()) {
            return;
        }

        for (int32 y = rect.low[1] / TileCells; y <= rect.high[1] / TileCells; ++y) {
            for (int32 x = rect.low[0] / TileCells; x <= rect.high[0] / TileCells; ++x) {
                CellRect part;
                part.low[0] = math::Max(rect.low[0], x * TileCells);
                part.low[1] = math::Max(rect.low[1], y * TileCells);
                part.high[0] = math::Min(rect.high[0], x * TileCells + TileCells - 1);
                part.high[1] = math::Min(rect.high[1], y * TileCells + TileCells - 1);
                tiles_[y][x].Add(part);
            }
        }
    }

    // 가로로 이어진 타일은 표시 하나로 합친다.
    Result<void> AppendTo(uint32 map, Array<VirtualShadowCellMark>& cells) const noexcept {
        for (const auto& row : tiles_) {
            CellRect run;
            for (const CellRect& tile : row) {
                const bool joins = !tile.IsEmpty() && !run.IsEmpty() &&
                                   run.high[0] + 1 == tile.low[0] && run.low[1] == tile.low[1] &&
                                   run.high[1] == tile.high[1];
                if (joins) {
                    run.high[0] = tile.high[0];
                    continue;
                }

                if (auto pushed = Push(map, run, cells); !pushed) {
                    return pushed;
                }

                run = tile;
            }

            if (auto pushed = Push(map, run, cells); !pushed) {
                return pushed;
            }
        }

        return Result<void>::Success();
    }

private:
    static Result<void> Push(uint32 map, const CellRect& rect,
                             Array<VirtualShadowCellMark>& cells) noexcept {
        if (rect.IsEmpty()) {
            return Result<void>::Success();
        }

        return cells.TryPushBack(VirtualShadowCellMark{
            map, static_cast<uint32>(rect.low[0]), static_cast<uint32>(rect.low[1]),
            static_cast<uint32>(rect.high[0]), static_cast<uint32>(rect.high[1])});
    }

    CellRect tiles_[TileSide][TileSide];
};

// 빛을 받지 않는 것이 분명한 머티리얼만 거짓이다.
bool ReceivesLight(const RenderMaterialTable& materials, RenderMaterialId id) noexcept {
    constexpr uint32 Unlit = 1u << static_cast<uint32>(ShadingModel::Unlit);
    const RenderMaterial* const material = materials.Find(id);
    return material == nullptr || material->traits.shadingModels != Unlit;
}

// 행이 이 화면에서 빛을 받는 반투명을 그리는가다.
bool DrawsLitTranslucency(const RenderScene& scene, const RenderMaterialTable& materials,
                          const DrawRows& rows, uint32 row) noexcept {
    for (RowLods lods(rows, row); !lods.IsDone(); lods.Next()) {
        for (const DrawItemKey& item : scene.LodDrawItems(row, lods.Current().order)) {
            if (item.pass == MeshPass::Translucent && ReceivesLight(materials, item.material)) {
                return true;
            }
        }
    }

    return false;
}

} // namespace virtual_shadow_surface_cells

Result<void> AppendTranslucentShadowBoxes(const RenderScene& scene,
                                          const RenderMaterialTable& materials,
                                          const RenderViewResult& view,
                                          Array<VirtualShadowSurfaceBox>& boxes) noexcept {
    using namespace virtual_shadow_surface_cells;
    const DrawRows rows = view.VisibleDrawRows();
    for (const uint32 row : rows.rows) {
        if ((scene.Flags(row) & RenderInstanceNoMainPass) != 0 ||
            !DrawsLitTranslucency(scene, materials, rows, row)) {
            continue;
        }

        const BoxSphereBounds<double>& bounds = scene.WorldBounds(row);
        const Vec3d extent =
            scene.HasUnboundedWorldOffset(row) ? Vec3d::Splat(Endless) : bounds.boxExtent;
        if (auto pushed = boxes.TryPushBack({bounds.origin, extent}); !pushed) {
            return pushed;
        }
    }

    for (const TerrainDrawItem& item : view.terrainBatchDraws) {
        if (item.pass != MeshPass::Translucent || !ReceivesLight(materials, item.material)) {
            continue;
        }

        const BoxSphereBounds<double>& bounds = scene.Terrains().Desc(item.row).bounds;
        if (auto pushed = boxes.TryPushBack({bounds.origin, bounds.boxExtent}); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

Result<void> AppendVirtualShadowSurfaceCells(const VirtualShadowMapList& maps, uint32 number,
                                             const VirtualShadowScreen& screen,
                                             Span<const VirtualShadowSurfaceBox> boxes,
                                             Array<VirtualShadowCellMark>& cells) noexcept {
    using namespace virtual_shadow_surface_cells;
    const Span<const VirtualShadowMap> list = maps.Maps();
    for (uint32 index = 0; !boxes.IsEmpty() && index < list.Size(); ++index) {
        const VirtualShadowMap& map = list[index];
        if (!map.clipmap || map.idle || map.view != number || !CullsByVirtualShadowMask(map)) {
            continue;
        }

        // 첫 단계는 그보다 가까운 점도 읽는다.
        const bool isFirst =
            index == 0 || !list[index - 1].clipmap || list[index - 1].stepsLeft == 0;
        const MapProjection projection(map, screen);
        CellTiles tiles;
        for (const VirtualShadowSurfaceBox& box : boxes) {
            const DistanceRange range = DistancesOf(box, screen.camera);
            const int32 finest = LevelAt(map, screen.orthographic, range.nearest);
            const int32 coarsest = LevelAt(map, screen.orthographic, range.farthest);
            if (finest <= map.level && (isFirst || coarsest >= map.level)) {
                tiles.Add(projection.CellsOf(box));
            }
        }

        if (auto added = tiles.AppendTo(index, cells); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::render
