#include <Renderer/PolyteViewRows.h>

#include <Renderer/GpuScene.h>
#include <Renderer/InstanceBatches.h>
#include <Renderer/PolyteRowSource.h>
#include <Renderer/RenderScene.h>
#include <Renderer/TerrainLod.h>
#include <Shared/PolyteCullLayout.h>

namespace rocks::render {

namespace polyte_view_rows_file {

// 보통 메시의 velocity 묶음과 같은 판정이다(AppendInstanceBatches).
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
    if (auto reserved = out.meshRows.TryEnsureCapacity(inputs.visibleRows.Size()); !reserved) {
        return reserved;
    }

    PolyteBinSet usedBins(out.bins.GetAllocator());
    if (source.IsActive()) {
        if (auto reset = usedBins.Reset(source.Bins()); !reset) {
            return reset;
        }
    }

    for (const uint32 row : inputs.visibleRows) {
        const bool hidden = (inputs.scene->Flags(row) & RenderInstanceNoMainPass) != 0;
        PolyteCullCandidate candidate;
        candidate.row = hidden ? NoGpuSceneRow : source.GpuRowOf(row);
        if (candidate.row == NoGpuSceneRow) {
            (void)out.meshRows.TryPushBack(row);
            continue;
        }

        if (inputs.scene->OcclusionExempt(row)) {
            candidate.row |= polyte_layout::PolyteAlwaysVisible;
        }

        if (WritesVelocity(inputs, row)) {
            candidate.row |= polyte_layout::PolyteWritesVelocity;
            out.writesVelocity = true;
        }

        if (auto pushed = out.candidates.TryPushBack(candidate); !pushed) {
            out.Clear();
            return pushed;
        }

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
