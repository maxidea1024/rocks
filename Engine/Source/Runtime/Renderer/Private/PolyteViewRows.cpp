#include <Renderer/PolyteViewRows.h>

#include <Renderer/GpuScene.h>
#include <Renderer/InstanceBatches.h>
#include <Renderer/PolyteRowSource.h>
#include <Renderer/RenderScene.h>
#include <Renderer/TerrainLod.h>
#include <Shared/PolyteCullLayout.h>

#include "RowInstances.h"

namespace rocks::render {

namespace polyte_view_rows_file {

// 보통 메시의 velocity 묶음과 같은 판정이다(AppendInstanceBatches). 묶음은 이 답이 참이어도 움직인
// 인스턴스만 쓴다.
bool WritesVelocity(const PolyteViewRowsInputs& inputs, uint32 row) noexcept {
    if (!inputs.velocity || !HasInstanceVelocity(*inputs.scene, row)) {
        return false;
    }

    const InstanceScreenSizeLimit* limit = inputs.sizeLimit;
    if (limit == nullptr) {
        return true;
    }

    const BoxSphereBounds<double>& bounds = inputs.scene->WorldBounds(row);
    return ComputeBoundsScreenRadiusSquared(bounds.origin, bounds.sphereRadius, limit->viewOrigin,
                                            limit->viewToClip) >= limit->minScreenRadiusSquared;
}

} // namespace polyte_view_rows_file

using namespace polyte_view_rows_file;

Result<void> SplitPolyteRows(const PolyteViewRowsInputs& inputs, PolyteViewRows& out) noexcept {
    out.Clear();
    const PolyteRowSource source(*inputs.scene, *inputs.gpuScene, *inputs.meshes, *inputs.polyte);
    if (auto reserved = out.meshRows.TryEnsureCapacity(inputs.visibleRows.rows.Size()); !reserved) {
        return reserved;
    }

    PolyteBinSet usedBins(out.bins.GetAllocator());
    if (source.IsActive()) {
        if (auto reset = usedBins.Reset(source.Bins()); !reset) {
            return reset;
        }
    }

    for (const uint32 row : inputs.visibleRows.rows) {
        const bool hidden = (inputs.scene->Flags(row) & RenderInstanceNoMainPass) != 0;
        if (hidden || !source.Draws(row)) {
            (void)out.meshRows.TryPushBack(row);
            continue;
        }

        const RowInstances drawn(*inputs.scene, *inputs.gpuScene, inputs.visibleRows.instances, row,
                                 0, false);
        const uint32 count = drawn.Count(InstanceFacing::Any);
        if (count == 0) {
            continue;
        }

        if (auto reserved = out.candidates.TryEnsureCapacity(out.candidates.Size() + count);
            !reserved) {
            out.Clear();
            return reserved;
        }

        const uint32 flags =
            inputs.scene->OcclusionExempt(row) ? polyte_layout::PolyteAlwaysVisible : 0u;
        const bool velocity = WritesVelocity(inputs, row);
        drawn.ForEach([&](uint32 gpuRow, bool moving) noexcept {
            const bool writes = velocity && moving;
            (void)out.candidates.TryPushBack(PolyteCullCandidate{
                gpuRow | flags | (writes ? polyte_layout::PolyteWritesVelocity : 0u), 0});
            out.writesVelocity = out.writesVelocity || writes;
        });
        usedBins.Add(source.BinsOf(row));
    }

    if (source.IsActive()) {
        if (auto collected = usedBins.AppendTo(source.Bins(), out.bins); !collected) {
            out.Clear();
            return collected;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::render
