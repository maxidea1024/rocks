#include <Renderer/RadiaCaptureDraws.h>

#include <Core/Containers/Span.h>
#include <Renderer/GpuScene.h>
#include <Renderer/PolyteRowSource.h>
#include <Renderer/RadiaScene.h>
#include <Renderer/Renderer.h>
#include <Renderer/RenderScene.h>
#include <Renderer/RenderTerrainTable.h>
#include <Renderer/TerrainDraws.h>
#include <Renderer/VisibleInstances.h>

namespace rocks::render {

namespace {

// 지형 component 하나를 가장 고운 LOD로 그리는 묶음을 넣는다. 아직 그릴 수 없으면 pending이다.
Result<void> AppendTerrainCardBatch(const RenderTerrainTable& table,
                                    const RadiaCaptureTerrain& terrain, RadiaCaptureRow& row,
                                    RadiaCaptureDraws& out) noexcept {
    if (terrain.materials == nullptr || terrain.lodBlock == NoRadiaTerrainLodBlock) {
        row.pending = true;
        return Result<void>::Success();
    }

    TerrainDrawItem item;
    const TerrainMaterialOutcome outcome =
        ChooseTerrainCardItem(table, *terrain.materials, row.instance.row, item);
    row.pending = outcome == TerrainMaterialOutcome::Wait;
    if (outcome != TerrainMaterialOutcome::Draw) {
        return Result<void>::Success();
    }

    if (out.indices.Size() >= DefaultMaxInstanceIndices) {
        ++out.skipped;
        return Result<void>::Success();
    }

    InstanceBatch batch;
    batch.pass = item.pass;
    batch.cull = item.cull;
    batch.material = item.material;
    batch.offset = static_cast<uint32>(out.indices.Size());
    batch.count = 1;
    batch.terrainRow = item.row;
    batch.terrainLod = item.lod;
    batch.terrainLodBlock = terrain.lodBlock;
    if (auto pushed = out.batches.TryPushBack(batch); !pushed) {
        return pushed;
    }

    return out.indices.TryPushBack(table.GpuRow(item.row));
}

} // namespace

Result<void> BuildRadiaCaptureDraws(const RadiaScene& radiaScene, const RenderScene& scene,
                                    const GpuScene& gpuScene, const PolyteRowSource* polyte,
                                    Allocator& scratch, RadiaCaptureDraws& out,
                                    uint32 maxPolytePages,
                                    const RadiaCaptureTerrain& terrain) noexcept {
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

    const auto ownerOf = [&](uint32 capture) noexcept -> const RadiaMeshCards& {
        return radiaScene.MeshCards(radiaScene.Card(captures[capture].card).meshCards);
    };
    out.captures.Sort([&](uint32 a, uint32 b) noexcept {
        const RadiaMeshCards& ownerA = ownerOf(a);
        const RadiaMeshCards& ownerB = ownerOf(b);
        if (ownerA.terrain != ownerB.terrain) {
            return ownerB.terrain;
        }

        const SceneInstance& left = ownerA.instance;
        const SceneInstance& right = ownerB.instance;
        if (left.row != right.row) {
            return left.row < right.row;
        }

        return left.slot != right.slot ? left.slot < right.slot : a < b;
    });

    for (uint32 index = 0; index < out.captures.Size(); ++index) {
        const RadiaMeshCards& owner = ownerOf(out.captures[index]);
        if (!out.rows.IsEmpty() && out.rows.Last().instance == owner.instance &&
            out.rows.Last().terrain == owner.terrain) {
            ++out.rows.Last().captureCount;
            continue;
        }

        RadiaCaptureRow row;
        row.instance = owner.instance;
        row.terrain = owner.terrain;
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
        if (row.terrain) {
            row.firstBatch = static_cast<uint32>(out.batches.Size());
            if (auto added = AppendTerrainCardBatch(scene.Terrains(), terrain, row, out); !added) {
                return added;
            }

            row.batchCount = static_cast<uint32>(out.batches.Size()) - row.firstBatch;
            continue;
        }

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
            MeshPass::BasePass, DefaultMaxInstanceIndices, scratch, out.indices, out.batches, false,
            nullptr, 0, nullptr, 0, nullptr, 0, true);
        if (!skipped) {
            return Result<void>::Failure(skipped.Error());
        }

        out.skipped += skipped.Value();
        row.batchCount = static_cast<uint32>(out.batches.Size()) - row.firstBatch;
    }

    return Result<void>::Success();
}

} // namespace rocks::render
