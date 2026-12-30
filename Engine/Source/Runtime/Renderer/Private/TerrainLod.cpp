#include <Renderer/TerrainLod.h>

#include <Core/Math/MathUtility.h>
#include <Platform/PlatformMath.h>
#include <Renderer/RenderTerrainTable.h>
#include <Task/ParallelFor.h>

namespace rocks::render {

float ComputeBoundsScreenRadiusSquared(const Vec3d& boundsOrigin, double sphereRadius,
                                       const Vec3d& viewOrigin, const Mat4d& viewToClip) noexcept {
    // 정사영이면 원근 축소를 무시한다(viewToClip[2][3]이 0).
    const Vec3d offset = boundsOrigin - viewOrigin;
    const float distanceSquared =
        static_cast<float>(Dot(offset, offset)) * static_cast<float>(viewToClip.At(2, 3));
    // view 배율을 반영한 투영 배수다.
    const float screenMultiple = math::Max(0.5f * static_cast<float>(viewToClip.At(0, 0)),
                                           0.5f * static_cast<float>(viewToClip.At(1, 1)));
    return math::Square(screenMultiple * static_cast<float>(sphereRadius)) /
           math::Max(1.0f, distanceSquared);
}

float ComputeTerrainLodFromScreenSize(const TerrainRenderDesc& desc,
                                      float screenSizeSquared) noexcept {
    if (screenSizeSquared <= desc.lastLodScreenSizeSquared) {
        return static_cast<float>(desc.lastLodIndex);
    }

    if (screenSizeSquared > desc.lod1ScreenSizeSquared) {
        return (desc.lod0ScreenSizeSquared -
                math::Min(screenSizeSquared, desc.lod0ScreenSizeSquared)) /
               (desc.lod0ScreenSizeSquared - desc.lod1ScreenSizeSquared);
    }

    // 1 + log_{분포²}(LOD1² / s)다(UE FMath::LogX).
    return 1.0f + platform::PlatformMath::Log(desc.lod1ScreenSizeSquared / screenSizeSquared) /
                      platform::PlatformMath::Log(desc.lodOnePlusDistributionScalarSquared);
}

float ComputeTerrainLodForView(const TerrainRenderDesc& desc, const Vec3d& viewOrigin,
                               const Mat4d& viewToClip, TerrainLodOverrides overrides) noexcept {
    // 뒤가 이긴다: component → system → view(UE ComputeLODForView).
    int32 forced = overrides.system >= 0 ? overrides.system : desc.forcedLod;
    forced = overrides.view >= 0 ? overrides.view : forced;
    forced = math::Min(forced, desc.lastLodIndex);
    float lod = static_cast<float>(forced);
    if (forced < 0) {
        const float screenSizeSquared = ComputeBoundsScreenRadiusSquared(
            desc.bounds.origin, desc.bounds.sphereRadius, viewOrigin, viewToClip);
        lod = ComputeTerrainLodFromScreenSize(desc, screenSizeSquared);
    }

    return math::Max(lod, 0.0f);
}

void FillTerrainLodBlock(const RenderTerrainTable& table, const Vec3d& viewOrigin,
                         const Mat4d& viewToClip, TerrainLodOverrides overrides,
                         Span<float> block) noexcept {
    if (block.Size() != table.LodCellCount()) {
        return;
    }

    for (float& cell : block) {
        cell = TerrainMissingLod;
    }

    FillTerrainLodRows(table, viewOrigin, viewToClip, overrides, 0, table.RowCount(), block);
}

void FillTerrainLodRows(const RenderTerrainTable& table, const Vec3d& viewOrigin,
                        const Mat4d& viewToClip, TerrainLodOverrides overrides, uint32 rowBegin,
                        uint32 rowEnd, Span<float> block) noexcept {
    if (block.Size() != table.LodCellCount()) {
        return;
    }

    const uint32 end = math::Min(rowEnd, table.RowCount());
    for (uint32 row = rowBegin; row < end; ++row) {
        const uint32 cell = table.LodCell(row);
        if (cell != NoTerrainLodCell) {
            block[cell] =
                ComputeTerrainLodForView(table.Desc(row), viewOrigin, viewToClip, overrides);
        }
    }
}

Result<void> FillTerrainLodBlockParallel(const RenderTerrainTable& table, const Vec3d& viewOrigin,
                                         const Mat4d& viewToClip, TerrainLodOverrides overrides,
                                         WorkerScheduler& scheduler, Allocator& scratch,
                                         Span<float> block) noexcept {
    if (block.Size() != table.LodCellCount()) {
        return Result<void>::Success();
    }

    for (float& cell : block) {
        cell = TerrainMissingLod;
    }

    ParallelForOptions options;
    options.minBatchSize = TerrainLodMinBatchRows;
    return ParallelFor(
        scheduler, scratch, table.RowCount(),
        [&table, &viewOrigin, &viewToClip, overrides, block](usize begin, usize end) noexcept {
            FillTerrainLodRows(table, viewOrigin, viewToClip, overrides, static_cast<uint32>(begin),
                               static_cast<uint32>(end), block);
        },
        options);
}

uint32 TerrainDrawLod(const TerrainRenderDesc& desc, float cell) noexcept {
    const float last = static_cast<float>(desc.lastLodIndex);
    const float clamped = math::Max(0.0f, math::Min(cell, last));
    return static_cast<uint32>(math::Floor(clamped));
}

} // namespace rocks::render
