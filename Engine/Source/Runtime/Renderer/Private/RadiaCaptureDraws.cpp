#include <Renderer/RadiaCaptureDraws.h>

#include <Core/Containers/Span.h>
#include <Renderer/GpuScene.h>
#include <Renderer/PolyteRowSource.h>
#include <Renderer/RadiaScene.h>
#include <Renderer/Renderer.h>
#include <Renderer/RenderScene.h>
#include <Renderer/VisibleInstances.h>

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

    const auto instanceOf = [&](uint32 capture) noexcept {
        return radiaScene.MeshCards(radiaScene.Card(captures[capture].card).meshCards).instance;
    };
    out.captures.Sort([&](uint32 a, uint32 b) noexcept {
        const SceneInstance left = instanceOf(a);
        const SceneInstance right = instanceOf(b);
        if (left.row != right.row) {
            return left.row < right.row;
        }

        return left.slot != right.slot ? left.slot < right.slot : a < b;
    });

    for (uint32 index = 0; index < out.captures.Size(); ++index) {
        const SceneInstance instance = instanceOf(out.captures[index]);
        if (!out.rows.IsEmpty() && out.rows.Last().instance == instance) {
            ++out.rows.Last().captureCount;
            continue;
        }

        RadiaCaptureRow row;
        row.instance = instance;
        row.firstCapture = index;
        row.captureCount = 1;
        if (auto pushed = out.rows.TryPushBack(row); !pushed) {
            return pushed;
        }
    }

    PolyteBinSet bins(scratch);
    uint32 polytePages = 0;
    VisibleInstances only(scratch);
    for (RadiaCaptureRow& row : out.rows) {
        const uint32 gpuRow = SceneInstanceGpuRow(gpuScene, row.instance);
        const bool usesPolyte =
            polyte != nullptr && gpuRow != NoGpuSceneRow && polyte->Draws(row.instance.row);
        if (usesPolyte && row.captureCount <= maxPolytePages - polytePages) {
            polytePages += row.captureCount;
            row.polyte = true;
            row.gpuRow = gpuRow;
            row.firstBin = static_cast<uint32>(out.bins.Size());
            if (auto reset = bins.Reset(polyte->Bins()); !reset) {
                return reset;
            }

            bins.Add(polyte->BinsOf(row.instance.row));
            if (auto appended = bins.AppendTo(polyte->Bins(), out.bins); !appended) {
                return appended;
            }

            row.binCount = static_cast<uint32>(out.bins.Size()) - row.firstBin;
            continue;
        }

        row.firstBatch = static_cast<uint32>(out.batches.Size());
        row.pending = gpuRow == NoGpuSceneRow;
        // 묶음은 카드의 인스턴스만 그린다.
        if (auto chosen = only.SetOnly(row.instance.row, row.instance.slot); !chosen) {
            return chosen;
        }

        auto skipped = AppendInstanceBatches(
            scene, gpuScene, DrawRows(Span<const uint32>(&row.instance.row, 1), &only),
            MeshPass::BasePass, DefaultMaxInstanceIndices, scratch, out.indices, out.batches);
        if (!skipped) {
            return Result<void>::Failure(skipped.Error());
        }

        out.skipped += skipped.Value();
        row.batchCount = static_cast<uint32>(out.batches.Size()) - row.firstBatch;
    }

    return Result<void>::Success();
}

} // namespace rocks::render
