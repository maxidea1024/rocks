// edit layer Clear(Docs/Design/Terrain 5.5절 TN2d2b1).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../TerrainToolsLog.h"
#include "TerrainEditLayerOpsShared.h"

#include <Base/Guid.h>
#include <Base/NumericLimits.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Guid.h>
#include <Core/Move.h>
#include <Core/Text/NameComponent.h>
#include <Core/Text/NamePool.h>
#include <Core/Text/String.h>
#include <Meta/TypeSchema.h>
#include <Object/EditObjects.h>
#include <Object/PropertyPath.h>
#include <Object/RuntimeTypeOps.h>
#include <Object/TypeLease.h>
#include <Terrain/Actors/Terrain.generated.h>
#include <Terrain/Components/TerrainComponent.generated.h>
#include <Terrain/Edit/TerrainComponentEditData.h>
#include <Terrain/Edit/TerrainEditLayerData.h>
#include <Terrain/EditLayers/TerrainEditLayer.generated.h>
#include <Terrain/EditLayers/TerrainSplineLayer.generated.h>
#include <Terrain/TerrainAllocator.h>
#include <Terrain/TerrainEngineAssetIds.h>
#include <Terrain/TerrainHeightCodec.h>
#include <Terrain/TerrainSettings.h>
#include <Terrain/World/TerrainMergeKind.h>
#include <Terrain/World/TerrainWorldSubsystem.h>
#include <TerrainTools/Edit/TerrainChangeSink.h>
#include <TerrainTools/Edit/TerrainLayerEntryRecord.h>
#include <TerrainTools/World/TerrainEditLayerOps.h>
#include <TerrainTools/World/TerrainWorldEdit.h>
#include <World/World.h>

namespace rocks {

namespace {

// Clear 거부다(UE CanEditLayer 순서 — 숨김, 잠김, spline 전용, 편집 도구 미지원).
Result<TerrainEditLayerRefusal>
TerrainLayerOpsClearRefusal(World& world, const TerrainLayerOpsStack& stack) noexcept {
    using RefusalResult = Result<TerrainEditLayerRefusal>;
    const ObjectHandle handle = stack.layers[stack.target];
    auto facts = TerrainLayerOpsReadFacts(world, handle);
    if (!facts) {
        return RefusalResult::Failure(facts.Error());
    }

    if (!facts.Value().visible) {
        return RefusalResult::Success(TerrainEditLayerRefusal::Hidden);
    }

    if (facts.Value().locked) {
        return RefusalResult::Success(TerrainEditLayerRefusal::Locked);
    }

    auto type = world.Objects().AcquireType(world.Access(), handle);
    if (!type) {
        return RefusalResult::Failure(type.Error());
    }

    if (type.Value().IsA(GeneratedType<TerrainSplineLayer>::Id())) {
        return RefusalResult::Success(TerrainEditLayerRefusal::ReservedForSplines);
    }

    if (!facts.Value().editingTools) {
        return RefusalResult::Success(TerrainEditLayerRefusal::EditingUnsupported);
    }

    return RefusalResult::Success(TerrainEditLayerRefusal::None);
}

// Clear 거부를 알린다(UE CanEditLayer·CanEditTargetLayer 이유 글 — 5.5절 TN2d2b1 표).
Result<bool> TerrainLayerOpsRefuseClear(World& world, const TerrainLayerOpsStack& stack,
                                        const Guid& layer,
                                        TerrainEditLayerRefusal refusal) noexcept {
    switch (refusal) {
    case TerrainEditLayerRefusal::Hidden:
        return TerrainLayerOpsRefuse(stack, layer,
                                     "Painting or sculpting in a hidden layer is not allowed.");
    case TerrainEditLayerRefusal::Locked:
        return TerrainLayerOpsRefuse(
            stack, layer,
            "This layer is locked. You must unlock it before you can work on this layer.");
    case TerrainEditLayerRefusal::ReservedForSplines:
        return TerrainLayerOpsRefuse(stack, layer, "This layer is reserved for terrain splines.");
    case TerrainEditLayerRefusal::NoLayerInfo:
        return TerrainLayerOpsRefuse(
            stack, layer,
            "This layer has no layer info assigned yet. You must create or "
            "assign a layer info before you can paint this layer.");
    case TerrainEditLayerRefusal::EditingUnsupported: {
        StringView typeName;
        auto type = world.Objects().AcquireType(world.Access(), stack.layers[stack.target]);
        if (type) {
            typeName = TerrainLayerOpsTypeBaseName(type.Value());
        } else {
            Log::Error(LogTerrainTools,
                       "Terrain {Terrain} edit layer {Layer} type cannot be read: {Error}",
                       stack.terrainGuid, layer, ErrorCodeName(type.Error()));
        }

        Log::Warning(LogTerrainTools,
                     "This layer's type ({Type}) doesn't support direct editing. (terrain "
                     "{Terrain}, edit layer {Layer})",
                     typeName, stack.terrainGuid, layer);
        return Result<bool>::Failure(ErrorCode::InvalidArgument);
    }
    default:
        break;
    }

    // Clear 질의가 내지 않는 값이다(계약 위반 — 그래도 거부로 끝낸다).
    Log::Error(LogTerrainTools, "Terrain {Terrain} edit layer {Layer} clear got refusal {Refusal}",
               stack.terrainGuid, layer, static_cast<uint32>(refusal));
    return Result<bool>::Failure(ErrorCode::InvalidArgument);
}

// Clear가 지우는 것이다(칠 layer 하나면 paintLayer, 아니면 targets).
struct TerrainLayerOpsClearRequest {
    TerrainEditLayerClearTargets targets = TerrainEditLayerClearTargets::None;
    const AssetId* paintLayer = nullptr;
};

bool TerrainLayerOpsClearsHeights(const TerrainLayerOpsClearRequest& request) noexcept {
    return request.paintLayer == nullptr &&
           HasTerrainEditLayerClearTarget(request.targets, TerrainEditLayerClearTargets::Heightmap);
}

bool TerrainLayerOpsClearsWeights(const TerrainLayerOpsClearRequest& request,
                                  const AssetId& layerInfo) noexcept {
    if (request.paintLayer != nullptr) {
        return layerInfo == *request.paintLayer;
    }

    const TerrainEditLayerClearTargets target = layerInfo == EngineTerrainHoleLayerId
                                                    ? TerrainEditLayerClearTargets::Visibility
                                                    : TerrainEditLayerClearTargets::Weightmap;
    return HasTerrainEditLayerClearTarget(request.targets, target);
}

// 지우면 항목이 바뀌는지다(이미 지워진 component는 건너뛴다).
bool TerrainLayerOpsClearChanges(const TerrainEditLayerData& entry,
                                 const TerrainLayerOpsClearRequest& request) noexcept {
    if (TerrainLayerOpsClearsHeights(request)) {
        for (const uint16 height : entry.heights) {
            if (height != TerrainHeightCodec::DefaultHeight) {
                return true;
            }
        }
    }

    for (const TerrainEditLayerWeights& weights : entry.weights) {
        if (TerrainLayerOpsClearsWeights(request, weights.layerInfo)) {
            return true;
        }
    }

    return false;
}

// 지운 항목이다(복제 뒤 높이를 32768로, 지울 weight 평면을 alpha 평면과 함께 뺀다).
Result<TerrainEditLayerData>
TerrainLayerOpsClearedEntry(const TerrainEditLayerData& entry,
                            const TerrainLayerOpsClearRequest& request) noexcept {
    auto cloned = entry.TryClone();
    if (!cloned) {
        return cloned;
    }

    TerrainEditLayerData& cleared = cloned.Value();
    if (TerrainLayerOpsClearsHeights(request)) {
        for (uint16& height : cleared.heights) {
            height = TerrainHeightCodec::DefaultHeight;
        }
    }

    for (usize index = cleared.weights.Size(); index > 0; --index) {
        if (TerrainLayerOpsClearsWeights(request, cleared.weights[index - 1].layerInfo)) {
            if (auto removed = cleared.weights.TryRemoveAt(index - 1); !removed) {
                return Result<TerrainEditLayerData>::Failure(removed.Error());
            }
        }
    }

    return cloned;
}

// 바꿀 component 하나다(맞바꾼 뒤 cleared는 원래 항목을 쥔다).
struct TerrainLayerOpsClearChange {
    usize component = 0;
    usize position = 0;
    TerrainEditLayerData cleared;
};

// Clear 본체다(5.5절 TN2d2b1 "바꿔 넣기"): 지운 항목을 모두 만든 뒤 sink에 기록하고, 기록이 모두
// 성공하면 항목 내용을 맞바꾼다. 바뀌면 merge 병합을 예약한다.
Result<bool> TerrainLayerOpsClear(World& world, const TerrainLayerOpsStack& stack,
                                  const Guid& layer, const TerrainLayerOpsClearRequest& request,
                                  TerrainChangeSink& sink, StringView operation,
                                  TerrainMergeKind merge) noexcept {
    // 편집 원천은 EditObjects를 거치지 않으므로 편집 진입을 직접 본다.
    if (auto entered = world.Objects().CheckEditEntry(world.Access()); !entered) {
        return Result<bool>::Failure(entered.Error());
    }

    auto opened = TerrainWorldEdit::Open(world, stack.terrainGuid, sink);
    if (!opened) {
        Log::Error(LogTerrainTools,
                   "Terrain {Terrain} edit layer {Operation} could not open the terrain edit "
                   "data: {Error}",
                   stack.terrainGuid, operation, ErrorCodeName(opened.Error()));
        return Result<bool>::Failure(opened.Error());
    }

    TerrainWorldEdit& edit = opened.Value();
    Array<TerrainLayerOpsClearChange> changes(TerrainAllocator());
    if (auto reserved = changes.TryReserve(edit.ComponentCount()); !reserved) {
        Log::Error(LogTerrainTools,
                   "Terrain {Terrain} edit layer {Operation} could not reserve its change "
                   "list: {Error}",
                   stack.terrainGuid, operation, ErrorCodeName(reserved.Error()));
        return Result<bool>::Failure(reserved.Error());
    }

    usize bytes = 0;
    for (usize index = 0; index < edit.ComponentCount(); ++index) {
        const TerrainComponentEditData& data = edit.EditData(index);
        auto position = data.FindLayerIndex(layer);
        if (!position) {
            // 묶음 열기(TerrainEditData::Create)가 모든 component의 layer 항목을 확인했다.
            const IntVec2 key = edit.ComponentKey(index);
            Log::Error(LogTerrainTools,
                       "Terrain {Terrain} component at grid key ({X}, {Y}) has no data for edit "
                       "layer {Layer}",
                       stack.terrainGuid, key.x, key.y, layer);
            return Result<bool>::Failure(ErrorCode::InvalidArgument);
        }

        const TerrainEditLayerData& entry = data.layers[position.Value()];
        if (!TerrainLayerOpsClearChanges(entry, request)) {
            continue;
        }

        auto cleared = TerrainLayerOpsClearedEntry(entry, request);
        if (!cleared) {
            Log::Error(LogTerrainTools,
                       "Terrain {Terrain} edit layer {Operation} could not prepare the cleared "
                       "data: {Error}",
                       stack.terrainGuid, operation, ErrorCodeName(cleared.Error()));
            return Result<bool>::Failure(cleared.Error());
        }

        bytes += TerrainLayerOpsEntryBytes(entry) + TerrainLayerOpsEntryBytes(cleared.Value());
        (void)changes.TryPushBack(
            TerrainLayerOpsClearChange{index, position.Value(), Move(cleared.Value())});
    }

    if (changes.IsEmpty()) {
        return Result<bool>::Success(false);
    }

    for (const TerrainLayerOpsClearChange& change : changes) {
        const TerrainComponentEditData& data = edit.EditData(change.component);
        TerrainLayerEntryRecord record;
        record.component = edit.ComponentAt(change.component);
        record.layerGuid = layer;
        record.position = change.position;
        record.change = TerrainLayerEntryChange::Removed;
        record.removed = &data.layers[change.position];
        if (auto recorded = TerrainLayerOpsRecordEntry(sink, stack, operation, record); !recorded) {
            return Result<bool>::Failure(recorded.Error());
        }

        record.change = TerrainLayerEntryChange::Added;
        record.removed = nullptr;
        record.added = &change.cleared;
        if (auto recorded = TerrainLayerOpsRecordEntry(sink, stack, operation, record); !recorded) {
            return Result<bool>::Failure(recorded.Error());
        }
    }

    // 기록이 모두 끝났다. 예산을 넘었으면 알린다(기록이 실패한 조작에는 남기지 않는다).
    const usize budget = sink.SnapshotBudgetBytes();
    if (bytes > budget) {
        Log::Warning(LogTerrainTools,
                     "Terrain {Terrain} edit layer {Layer} {Operation} records {Bytes} bytes, more "
                     "than the undo budget of {Budget} bytes; it may not be undoable",
                     stack.terrainGuid, layer, operation, bytes, budget);
    }

    // 항목 내용을 맞바꾼다(할당 없음 — 실패할 수 없다).
    for (TerrainLayerOpsClearChange& change : changes) {
        TerrainEditLayerData& entry = edit.EditData(change.component).layers[change.position];
        TerrainEditLayerData previous = Move(entry);
        entry = Move(change.cleared);
        change.cleared = Move(previous);
    }

    if (auto requested = TerrainLayerOpsRequestMerge(world, stack, operation, merge); !requested) {
        return Result<bool>::Failure(requested.Error());
    }

    return Result<bool>::Success(true);
}

} // namespace

Result<TerrainEditLayerRefusal> CanClearTerrainEditLayer(World& world, ObjectHandle terrain,
                                                         const Guid& layer) noexcept {
    TerrainLayerOpsStack stack;
    if (auto opened = TerrainLayerOpsOpen(world, terrain, layer, stack); !opened) {
        return Result<TerrainEditLayerRefusal>::Failure(opened.Error());
    }

    return TerrainLayerOpsClearRefusal(world, stack);
}

Result<TerrainEditLayerRefusal>
CanClearTerrainEditLayerPaintLayer(World& world, ObjectHandle terrain, const Guid& layer,
                                   const AssetId& layerInfo) noexcept {
    TerrainLayerOpsStack stack;
    if (auto opened = TerrainLayerOpsOpen(world, terrain, layer, stack); !opened) {
        return Result<TerrainEditLayerRefusal>::Failure(opened.Error());
    }

    auto refusal = TerrainLayerOpsClearRefusal(world, stack);
    if (!refusal || refusal.Value() != TerrainEditLayerRefusal::None) {
        return refusal;
    }

    return Result<TerrainEditLayerRefusal>::Success(
        layerInfo.IsNull() ? TerrainEditLayerRefusal::NoLayerInfo : TerrainEditLayerRefusal::None);
}

Result<bool> ClearTerrainEditLayer(World& world, ObjectHandle terrain, const Guid& layer,
                                   TerrainEditLayerClearTargets targets,
                                   TerrainChangeSink& sink) noexcept {
    TerrainLayerOpsStack stack;
    if (auto opened = TerrainLayerOpsOpen(world, terrain, layer, stack); !opened) {
        return Result<bool>::Failure(opened.Error());
    }

    auto refusal = TerrainLayerOpsClearRefusal(world, stack);
    if (!refusal) {
        return Result<bool>::Failure(refusal.Error());
    }

    if (refusal.Value() != TerrainEditLayerRefusal::None) {
        return TerrainLayerOpsRefuseClear(world, stack, layer, refusal.Value());
    }

    if (!IsValidTerrainEditLayerClearTargets(targets)) {
        Log::Error(LogTerrainTools,
                   "Terrain {Terrain} edit layer {Layer} clear needs one or more known targets "
                   "(got {Targets})",
                   stack.terrainGuid, layer, static_cast<uint32>(targets));
        return Result<bool>::Failure(ErrorCode::InvalidArgument);
    }

    TerrainLayerOpsClearRequest request;
    request.targets = targets;
    return TerrainLayerOpsClear(world, stack, layer, request, sink, "clear",
                                TerrainMergeKind::Heightmap | TerrainMergeKind::Weightmap);
}

Result<bool> ClearTerrainEditLayerPaintLayer(World& world, ObjectHandle terrain, const Guid& layer,
                                             const AssetId& layerInfo,
                                             TerrainChangeSink& sink) noexcept {
    TerrainLayerOpsStack stack;
    if (auto opened = TerrainLayerOpsOpen(world, terrain, layer, stack); !opened) {
        return Result<bool>::Failure(opened.Error());
    }

    auto refusal = TerrainLayerOpsClearRefusal(world, stack);
    if (!refusal) {
        return Result<bool>::Failure(refusal.Error());
    }

    TerrainEditLayerRefusal reason = refusal.Value();
    if (reason == TerrainEditLayerRefusal::None && layerInfo.IsNull()) {
        reason = TerrainEditLayerRefusal::NoLayerInfo;
    }

    if (reason != TerrainEditLayerRefusal::None) {
        return TerrainLayerOpsRefuseClear(world, stack, layer, reason);
    }

    TerrainLayerOpsClearRequest request;
    request.paintLayer = &layerInfo;
    return TerrainLayerOpsClear(world, stack, layer, request, sink, "paint layer clear",
                                TerrainMergeKind::Weightmap);
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
