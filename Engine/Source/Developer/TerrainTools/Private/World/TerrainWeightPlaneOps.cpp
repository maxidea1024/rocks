// 칠 layer 하나의 weight 평면을 모든 edit layer에서 옮기거나 뺀다(Docs/Design/Terrain 8.10.4절).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../TerrainToolsLog.h"
#include "TerrainEditLayerOpsShared.h"
#include "TerrainWeightPlaneOps.h"

#include <Base/NumericLimits.h>
#include <Core/Assert.h>
#include <Core/Containers/Array.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Guid.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Terrain/Edit/TerrainComponentEditData.h>
#include <Terrain/Edit/TerrainEditLayerData.h>
#include <Terrain/Edit/TerrainEditLayerWeights.h>
#include <Terrain/TerrainAllocator.h>
#include <Terrain/World/TerrainInfo.h>
#include <Terrain/World/TerrainMergeKind.h>
#include <Terrain/World/TerrainWorldSubsystem.h>
#include <TerrainTools/Edit/TerrainChangeRecord.h>
#include <TerrainTools/Edit/TerrainChangeSink.h>
#include <TerrainTools/Edit/TerrainWeightPlaneRecord.h>
#include <TerrainTools/Spline/TerrainSplineLayerUpdate.h>
#include <TerrainTools/World/TerrainWorldEdit.h>
#include <World/World.h>

namespace rocks {

namespace {

// 바꿀 평면 하나다. target이 있으면 그 평면에 더하고 뺀다.
struct WeightPlaneChange {
    usize component = 0;
    usize layer = 0;
    usize plane = 0;
    usize target = 0;
    bool isAdded = false;
};

usize WeightPlaneBytes(const TerrainEditLayerWeights& plane) noexcept {
    return plane.weights.Size() * sizeof(uint8) + plane.alpha.Size() * sizeof(uint16);
}

// 평면 하나의 기록을 넘긴다. bytes에 기록이 쥘 byte를 더한다.
Result<void> WeightPlaneRecord(TerrainWorldEdit& edit, const WeightPlaneChange& change,
                               const AssetId& from, const AssetId& to, TerrainChangeSink& sink,
                               usize& bytes) noexcept {
    const TerrainEditLayerData& layer = edit.EditData(change.component).layers[change.layer];
    const TerrainEditLayerWeights& plane = layer.weights[change.plane];
    if (change.isAdded) {
        const int32 quads = edit.ComponentSizeQuads();
        const TerrainEditLayerWeights& target = layer.weights[change.target];
        TerrainChangeRecord record;
        record.componentIndex = static_cast<int32>(change.component);
        record.component = edit.ComponentAt(change.component);
        record.layerGuid = layer.layerGuid;
        record.plane = TerrainChangePlane::Weights;
        record.layerInfo = to;
        record.localRect = {IntVec2(0, 0), IntVec2(quads, quads)};
        record.before8 = target.weights.View();
        record.planeIndex = change.target;
        bytes += target.weights.Size() * sizeof(uint8);
        if (auto recorded = sink.RecordChange(record); !recorded) {
            return recorded;
        }
    }

    const bool isRemoved = change.isAdded || to.IsNull();
    TerrainWeightPlaneRecord record;
    record.component = edit.ComponentAt(change.component);
    record.layerGuid = layer.layerGuid;
    record.planeIndex = change.plane;
    record.layerInfo = from;
    record.replacement = isRemoved ? AssetId{} : to;
    record.removed = isRemoved ? &plane : nullptr;
    bytes += isRemoved ? WeightPlaneBytes(plane) : 0;
    return sink.RecordWeightPlane(record);
}

// 평면 하나를 바꾼다. 할당하지 않으므로 실패할 수 없다.
void WeightPlaneApply(TerrainWorldEdit& edit, const WeightPlaneChange& change,
                      const AssetId& to) noexcept {
    TerrainEditLayerData& layer = edit.EditData(change.component).layers[change.layer];
    if (!change.isAdded && !to.IsNull()) {
        layer.weights[change.plane].layerInfo = to;
        return;
    }

    if (change.isAdded) {
        const TerrainEditLayerWeights& plane = layer.weights[change.plane];
        TerrainEditLayerWeights& target = layer.weights[change.target];
        for (usize index = 0; index < target.weights.Size(); ++index) {
            const int32 sum = static_cast<int32>(target.weights[index]) + plane.weights[index];
            target.weights[index] =
                static_cast<uint8>(math::Min(sum, static_cast<int32>(NumericLimits<uint8>::Max())));
        }
    }

    const bool isErased = static_cast<bool>(layer.weights.TryRemoveAt(change.plane));
    ROCKS_ASSERT(isErased);
    (void)isErased;
}

} // namespace

Result<bool> TerrainMoveWeightPlanes(World& world, const TerrainLayerOpsStack& stack,
                                     const AssetId& from, const AssetId& to,
                                     TerrainChangeSink& sink, StringView operation) noexcept {
    // 편집 소스는 EditObjects를 거치지 않으므로 편집 진입을 직접 본다.
    if (auto entered = world.Objects().CheckEditEntry(world.Access()); !entered) {
        return Result<bool>::Failure(entered.Error());
    }

    TerrainWorldSubsystem* const subsystem = world.GetSubsystem<TerrainWorldSubsystem>();
    const TerrainInfo* const info =
        subsystem != nullptr ? subsystem->FindInfo(stack.terrainGuid) : nullptr;
    if (info == nullptr) {
        return Result<bool>::Failure(ErrorCode::NotFound);
    }

    auto splineLayer = TerrainSplineLayerUpdate::FindLayer(world, info->Owner());
    if (!splineLayer) {
        return Result<bool>::Failure(TerrainLayerOpsFailed(
            stack.terrainGuid, operation, "find the spline layer", splineLayer.Error()));
    }

    // spline layer의 weight는 spline에서 다시 만든다(8.12.3절). 여기서 옮기면 갱신이 바꾼 뒤에
    // undo의 기록과 어긋난다.
    if (splineLayer.Value()) {
        (void)subsystem->RequestSplineUpdate(stack.terrainGuid);
    }

    {
        auto opened = TerrainLayerOpsOpenEdit(world, stack, operation, sink);
        if (!opened) {
            return Result<bool>::Failure(opened.Error());
        }

        TerrainWorldEdit& edit = opened.Value();
        Array<WeightPlaneChange> changes(TerrainAllocator());
        for (usize component = 0; component < edit.ComponentCount(); ++component) {
            const TerrainComponentEditData& data = edit.EditData(component);
            for (usize layer = 0; layer < data.layers.Size(); ++layer) {
                const TerrainEditLayerData& entry = data.layers[layer];
                if (splineLayer.Value() && entry.layerGuid == *splineLayer.Value()) {
                    continue;
                }

                WeightPlaneChange change;
                change.component = component;
                change.layer = layer;
                change.plane = entry.FindWeightsIndex(from);
                if (change.plane == entry.weights.Size()) {
                    continue;
                }

                change.target = to.IsNull() ? entry.weights.Size() : entry.FindWeightsIndex(to);
                change.isAdded = change.target < entry.weights.Size();
                if (auto added = changes.TryPushBack(change); !added) {
                    return Result<bool>::Failure(TerrainLayerOpsFailed(
                        stack.terrainGuid, operation, "list the changed weights", added.Error()));
                }
            }
        }

        if (changes.IsEmpty()) {
            return Result<bool>::Success(false);
        }

        usize bytes = 0;
        for (const WeightPlaneChange& change : changes) {
            if (auto recorded = WeightPlaneRecord(edit, change, from, to, sink, bytes); !recorded) {
                return Result<bool>::Failure(TerrainLayerOpsFailed(
                    stack.terrainGuid, operation, "record the changed weights", recorded.Error()));
            }
        }

        // 기록이 모두 끝났다. 예산을 넘었으면 알린다.
        const usize budget = sink.SnapshotBudgetBytes();
        if (bytes > budget) {
            Log::Warning(LogTerrainTools,
                         "Terrain {Terrain} {Operation} records {Bytes} bytes, more than the undo "
                         "budget of {Budget} bytes; it may not be undoable",
                         stack.terrainGuid, operation, bytes, budget);
        }

        for (const WeightPlaneChange& change : changes) {
            WeightPlaneApply(edit, change, to);
        }
    }

    if (auto requested =
            TerrainLayerOpsRequestMerge(world, stack, operation, TerrainMergeKind::Weightmap);
        !requested) {
        return Result<bool>::Failure(requested.Error());
    }

    return Result<bool>::Success(true);
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
