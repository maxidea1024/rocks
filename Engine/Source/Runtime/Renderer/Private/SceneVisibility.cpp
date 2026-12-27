#include <Renderer/SceneVisibility.h>

#include <Core/Math/IntersectionOverlap.h>
#include <Task/ParallelFor.h>

namespace rocks::render {

bool IsInstanceVisible(const BoxSphereBounds<double>& worldBounds, uint32 flags,
                       const DrawDistanceRange& drawDistance, const RenderView& view) noexcept {
    if ((flags & RenderInstanceVisible) == 0) {
        return false;
    }

    // 카메라 상대 double이다(큰 월드에서 경계 물체를 float 오차로 버리지 않게).
    const Vec3d origin = worldBounds.origin - view.cameraLocation;
    // 그리기 거리: bounds 원점과 카메라 거리(UE SceneVisibility.cpp:1011–1029, fade 없음).
    if (!IsWithinDrawDistance(origin, drawDistance, view.viewDistanceScale)) {
        return false;
    }

    const Box<double> box(origin - worldBounds.boxExtent, origin + worldBounds.boxExtent);
    return Overlap(view.frustum, box) == QueryResult::Hit;
}

Result<void> ComputeVisibleRows(const RenderScene& scene, const RenderView& view,
                                WorkerScheduler& scheduler, Allocator& scratch,
                                Array<uint32>& visibleRows, uint32 hiddenFlags) noexcept {
    visibleRows.Clear();
    const uint32 rows = scene.RowCount();
    Array<uint8> visible(scratch);
    if (auto sized = visible.TryResize(rows); !sized) {
        return sized;
    }

    ParallelForOptions options;
    options.minBatchSize = VisibilityMinBatchRows;
    // 다른 view가 보이라고 해서 장면에 남은 물체다(Docs/Design/VirtualTexture 8.2절 6).
    const VirtualTexturePrimitives* const perView =
        !view.showVirtualTexturePrimitives && scene.VirtualTextureRows().HasShownRows()
            ? &scene.VirtualTextureRows()
            : nullptr;
    auto done = ParallelFor(
        scheduler, scratch, rows,
        [&scene, &view, &visible, hiddenFlags, perView](usize begin, usize end) noexcept {
            for (usize row = begin; row < end; ++row) {
                const uint32 index = static_cast<uint32>(row);
                visible[row] =
                    scene.IsRowAlive(index) && (scene.Flags(index) & hiddenFlags) == 0 &&
                            scene.HasInstances(index) &&
                            (perView == nullptr || !perView->HidesPerView(index)) &&
                            IsInstanceVisible(scene.WorldBounds(index), scene.Flags(index),
                                              scene.DrawDistance(index), view)
                        ? 1
                        : 0;
            }
        },
        options);
    if (!done) {
        return done;
    }

    usize count = 0;
    for (const uint8 flag : visible) {
        count += flag;
    }

    if (auto reserved = visibleRows.TryReserve(count); !reserved) {
        return reserved;
    }

    for (uint32 row = 0; row < rows; ++row) {
        if (visible[row] != 0) {
            (void)visibleRows.TryPushBack(row);
        }
    }

    return Result<void>::Success();
}

Result<void> ComputeVisibleTerrain(const RenderTerrainTable& table, const RenderView& view,
                                   WorkerScheduler& scheduler, Allocator& scratch,
                                   Array<uint32>& visibleRows) noexcept {
    visibleRows.Clear();
    const uint32 rows = table.RowCount();
    Array<uint8> visible(scratch);
    if (auto sized = visible.TryResize(rows); !sized) {
        return sized;
    }

    ParallelForOptions options;
    options.minBatchSize = VisibilityMinBatchRows;
    auto done = ParallelFor(
        scheduler, scratch, rows,
        [&table, &view, &visible](usize begin, usize end) noexcept {
            for (usize row = begin; row < end; ++row) {
                const uint32 index = static_cast<uint32>(row);
                if (!table.IsRowAlive(index) || table.GpuRow(index) == NoTerrainGpuRow ||
                    table.LodCell(index) == NoTerrainLodCell) {
                    visible[row] = 0;
                    continue;
                }

                const TerrainRenderDesc& desc = table.Desc(index);
                const uint32 flags = desc.visibleInMainPass ? RenderInstanceVisible : 0u;
                visible[row] = IsInstanceVisible(desc.bounds, flags,
                                                 DrawDistanceRange{0.0, desc.maxDrawDistance}, view)
                                   ? 1
                                   : 0;
            }
        },
        options);
    if (!done) {
        return done;
    }

    usize count = 0;
    for (const uint8 flag : visible) {
        count += flag;
    }

    if (auto reserved = visibleRows.TryReserve(count); !reserved) {
        return reserved;
    }

    for (uint32 row = 0; row < rows; ++row) {
        if (visible[row] != 0) {
            (void)visibleRows.TryPushBack(row);
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::render
