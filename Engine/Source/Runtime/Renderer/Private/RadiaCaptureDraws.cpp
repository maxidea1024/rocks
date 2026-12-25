#include <Renderer/RadiaCaptureDraws.h>

#include <Core/Containers/Span.h>
#include <Renderer/GpuScene.h>
#include <Renderer/PolyteRowSource.h>
#include <Renderer/RadiaScene.h>
#include <Renderer/Renderer.h>
#include <Renderer/RenderScene.h>

namespace rocks::render {

Result<void> BuildRadiaCaptureDraws(const RadiaScene& radiaScene, const RenderScene& scene,
                                    const GpuScene& gpuScene, const PolyteRowSource* polyte,
                                    Allocator& scratch, RadiaCaptureDraws& out,
                                    uint32 maxPolytePages) noexcept {
    out.captures.Clear();
    out.rows.Clear();
    out.indices.Clear();
    out.batches.Clear();
    out.bins.Clear();
    out.skipped = 0;
    const Span<const RadiaCapture> captures = radiaScene.SurfaceCache().Captures();
    if (auto reserved = out.captures.TryReserve(captures.Size()); !reserved) {
        return reserved;
    }

    for (uint32 index = 0; index < captures.Size(); ++index) {
        (void)out.captures.TryPushBack(index);
    }

    const auto rowOf = [&](uint32 capture) noexcept {
        return radiaScene.MeshCards(radiaScene.Card(captures[capture].card).meshCards).sceneRow;
    };
    out.captures.Sort([&](uint32 a, uint32 b) noexcept {
        const uint32 rowA = rowOf(a);
        const uint32 rowB = rowOf(b);
        return rowA != rowB ? rowA < rowB : a < b;
    });

    for (uint32 index = 0; index < out.captures.Size(); ++index) {
        const uint32 sceneRow = rowOf(out.captures[index]);
        if (!out.rows.IsEmpty() && out.rows.Last().sceneRow == sceneRow) {
            ++out.rows.Last().captureCount;
            continue;
        }

        RadiaCaptureRow row;
        row.sceneRow = sceneRow;
        row.firstCapture = index;
        row.captureCount = 1;
        if (auto pushed = out.rows.TryPushBack(row); !pushed) {
            return pushed;
        }
    }

    PolyteBinSet bins(scratch);
    uint32 polytePages = 0;
    for (RadiaCaptureRow& row : out.rows) {
        const uint32 polyteRow = polyte != nullptr ? polyte->GpuRowOf(row.sceneRow) : NoGpuSceneRow;
        if (polyteRow != NoGpuSceneRow && row.captureCount <= maxPolytePages - polytePages) {
            polytePages += row.captureCount;
            row.polyte = true;
            row.gpuRow = polyteRow;
            row.firstBin = static_cast<uint32>(out.bins.Size());
            if (auto reset = bins.Reset(polyte->Bins()); !reset) {
                return reset;
            }

            bins.Add(polyte->BinsOf(row.sceneRow));
            if (auto appended = bins.AppendTo(polyte->Bins(), out.bins); !appended) {
                return appended;
            }

            row.binCount = static_cast<uint32>(out.bins.Size()) - row.firstBin;
            continue;
        }

        row.firstBatch = static_cast<uint32>(out.batches.Size());
        row.pending = gpuScene.GpuRowOf(row.sceneRow) == NoGpuSceneRow;
        auto skipped = AppendInstanceBatches(scene, gpuScene, Span<const uint32>(&row.sceneRow, 1),
                                             MeshPass::BasePass, DefaultMaxInstanceIndices, scratch,
                                             out.indices, out.batches);
        if (!skipped) {
            return Result<void>::Failure(skipped.Error());
        }

        out.skipped += skipped.Value();
        row.batchCount = static_cast<uint32>(out.batches.Size()) - row.firstBatch;
    }

    return Result<void>::Success();
}

} // namespace rocks::render
