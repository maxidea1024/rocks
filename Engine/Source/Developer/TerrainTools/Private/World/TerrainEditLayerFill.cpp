// 칠 layer 하나로 채우기(Docs/Design/Terrain 8.10.4절).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../TerrainToolsLog.h"
#include "TerrainEditLayerOpsShared.h"

#include <Base/NumericLimits.h>
#include <Core/Containers/Array.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Guid.h>
#include <Core/Move.h>
#include <Terrain/Edit/TerrainComponentEditData.h>
#include <Terrain/Edit/TerrainEditLayerData.h>
#include <Terrain/Edit/TerrainEditLayerWeights.h>
#include <Terrain/TerrainAllocator.h>
#include <Terrain/World/TerrainMergeKind.h>
#include <TerrainTools/Edit/TerrainChangeRecord.h>
#include <TerrainTools/Edit/TerrainChangeSink.h>
#include <TerrainTools/World/TerrainEditLayerOps.h>
#include <TerrainTools/World/TerrainWorldEdit.h>
#include <World/World.h>

namespace rocks {

namespace {

constexpr uint8 LayerFillWeight = NumericLimits<uint8>::Max();

// 채울 component 하나다. plane이 목록 길이면 made를 끝에 붙인다.
struct LayerFillChange {
    usize component = 0;
    usize layer = 0;
    usize plane = 0;
    TerrainEditLayerWeights made;
};

void LayerFillValues(Span<uint8> weights) noexcept {
    for (uint8& weight : weights) {
        weight = LayerFillWeight;
    }
}

bool LayerFillIsFull(const TerrainEditLayerWeights& plane) noexcept {
    for (const uint8 weight : plane.weights) {
        if (weight != LayerFillWeight) {
            return false;
        }
    }

    return true;
}

// component의 변경을 만든다. 이미 가득 찼으면 거짓이다. 평면이 없으면 채운
// 평면과 붙일 자리를 미리 확보해 바꾸는 단계가 실패하지 않게 한다.
Result<bool> LayerFillPrepare(TerrainComponentEditData& data, const Guid& layer,
                              const AssetId& layerInfo, LayerFillChange& change) noexcept {
    auto position = data.FindLayerIndex(layer);
    if (!position) {
        // 묶음 열기가 모든 component의 layer 항목을 확인했다.
        return Result<bool>::Failure(ErrorCode::InvalidArgument);
    }

    change.layer = position.Value();
    TerrainEditLayerData& entry = data.layers[change.layer];
    change.plane = entry.FindWeightsIndex(layerInfo);
    if (change.plane < entry.weights.Size()) {
        return Result<bool>::Success(!LayerFillIsFull(entry.weights[change.plane]));
    }

    change.made.layerInfo = layerInfo;
    if (auto sized = change.made.weights.TryResize(data.VertexCount()); !sized) {
        return Result<bool>::Failure(sized.Error());
    }

    LayerFillValues(change.made.weights.View());
    if (auto reserved = entry.weights.TryEnsureCapacity(entry.weights.Size() + 1); !reserved) {
        return Result<bool>::Failure(reserved.Error());
    }

    return Result<bool>::Success(true);
}

} // namespace

Result<bool> FillTerrainEditLayerPaintLayer(World& world, ObjectHandle terrain, const Guid& layer,
                                            const AssetId& layerInfo,
                                            TerrainChangeSink& sink) noexcept {
    constexpr StringView operation("paint layer fill");
    TerrainLayerOpsStack stack;
    if (auto opened = TerrainLayerOpsOpenPaintLayer(world, terrain, layer, layerInfo, stack);
        !opened) {
        return Result<bool>::Failure(opened.Error());
    }

    // 편집 소스는 EditObjects를 거치지 않으므로 편집 진입을 직접 본다.
    if (auto entered = world.Objects().CheckEditEntry(world.Access()); !entered) {
        return Result<bool>::Failure(entered.Error());
    }

    {
        auto opened = TerrainLayerOpsOpenEdit(world, stack, operation, sink);
        if (!opened) {
            return Result<bool>::Failure(opened.Error());
        }

        TerrainWorldEdit& edit = opened.Value();
        Array<LayerFillChange> changes(TerrainAllocator());
        for (usize index = 0; index < edit.ComponentCount(); ++index) {
            LayerFillChange change;
            change.component = index;
            auto needed = LayerFillPrepare(edit.EditData(index), layer, layerInfo, change);
            if (!needed) {
                return Result<bool>::Failure(TerrainLayerOpsFailed(
                    stack.terrainGuid, operation, "prepare the filled weights", needed.Error()));
            }

            if (!needed.Value()) {
                continue;
            }

            if (auto added = changes.TryPushBack(Move(change)); !added) {
                return Result<bool>::Failure(TerrainLayerOpsFailed(
                    stack.terrainGuid, operation, "list the filled weights", added.Error()));
            }
        }

        if (changes.IsEmpty()) {
            return Result<bool>::Success(false);
        }

        const int32 quads = edit.ComponentSizeQuads();
        Array<uint8> zeros(TerrainAllocator());
        usize bytes = 0;
        for (const LayerFillChange& change : changes) {
            const TerrainComponentEditData& data = edit.EditData(change.component);
            const TerrainEditLayerData& entry = data.layers[change.layer];
            TerrainChangeRecord record;
            record.componentIndex = static_cast<int32>(change.component);
            record.component = edit.ComponentAt(change.component);
            record.layerGuid = layer;
            record.plane = TerrainChangePlane::Weights;
            record.layerInfo = layerInfo;
            record.localRect = {IntVec2(0, 0), IntVec2(quads, quads)};
            record.planeIndex = change.plane;
            record.planeExisted = change.plane < entry.weights.Size();
            if (record.planeExisted) {
                record.before8 = entry.weights[change.plane].weights.View();
            } else {
                if (auto sized = zeros.TryResize(data.VertexCount()); !sized) {
                    return Result<bool>::Failure(TerrainLayerOpsFailed(
                        stack.terrainGuid, operation, "record the weights", sized.Error()));
                }

                record.before8 = zeros.View();
            }

            bytes += record.before8.Size() * sizeof(uint8);
            if (auto recorded = sink.RecordChange(record); !recorded) {
                return Result<bool>::Failure(TerrainLayerOpsFailed(
                    stack.terrainGuid, operation, "record the weights", recorded.Error()));
            }
        }

        // 기록이 모두 끝났다. 예산을 넘었으면 알린다.
        const usize budget = sink.SnapshotBudgetBytes();
        if (bytes > budget) {
            Log::Warning(LogTerrainTools,
                         "Terrain {Terrain} edit layer {Layer} {Operation} records {Bytes} bytes, "
                         "more than the undo budget of {Budget} bytes; it may not be undoable",
                         stack.terrainGuid, layer, operation, bytes, budget);
        }

        for (LayerFillChange& change : changes) {
            TerrainEditLayerData& entry = edit.EditData(change.component).layers[change.layer];
            if (change.plane < entry.weights.Size()) {
                LayerFillValues(entry.weights[change.plane].weights.View());
            } else {
                (void)entry.weights.TryPushBack(Move(change.made)); // 자리를 확보했다
            }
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
