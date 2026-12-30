// edit layer 조작 파일들이 함께 쓰는 helper(Docs/Design/Terrain 5.5절 TN2d2 세부).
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
#include <Terrain/World/TerrainInfo.h>
#include <Terrain/World/TerrainMergeKind.h>
#include <Terrain/World/TerrainWorldSubsystem.h>
#include <TerrainTools/Edit/TerrainChangeSink.h>
#include <TerrainTools/Edit/TerrainLayerEntryRecord.h>
#include <TerrainTools/World/TerrainEditLayerOps.h>
#include <TerrainTools/World/TerrainWorldEdit.h>
#include <World/World.h>

namespace rocks {

namespace {

TerrainLayerOpsFields TerrainLayerOpsMakeFields() noexcept {
    TerrainLayerOpsFields fields;
    for (const FieldSchema& schema : GeneratedType<Terrain>::Schema().fields) {
        if (StringView(schema.name.Data(), schema.name.Size()) == StringView("editLayers")) {
            fields.editLayers = schema.id;
        }
    }

    for (const FieldSchema& schema : GeneratedType<TerrainEditLayer>::Schema().fields) {
        const StringView name(schema.name.Data(), schema.name.Size());
        if (name == StringView("name")) {
            fields.name = schema.id;
        } else if (name == StringView("visible")) {
            fields.visible = schema.id;
        } else if (name == StringView("locked")) {
            fields.locked = schema.id;
        } else if (name == StringView("heightAlpha")) {
            fields.heightAlpha = schema.id;
        } else if (name == StringView("weightAlpha")) {
            fields.weightAlpha = schema.id;
        } else if (name == StringView("subtractiveLayers")) {
            fields.subtractiveLayers = schema.id;
        }
    }

    const Guid none{};
    fields.complete = fields.editLayers != none && fields.name != none && fields.visible != none &&
                      fields.locked != none && fields.heightAlpha != none &&
                      fields.weightAlpha != none && fields.subtractiveLayers != none;
    return fields;
}

// editLayers 넣기·빼기 쓰기 콜백이다(EditObjects).
// 여러 layer 빼기가 중간에 실패했다(5.5절 "바꾸기 전 확인과 실패"): 뺀 끝 쪽 removed개 handle을
// 앞에서부터 제자리에 다시 넣는다. 다 넣으면 NotWritten, 아니면 Partial과 Error다(error는 빼기
// 실패 오류).
EditWrite TerrainLayerOpsRestoreRemoved(const TerrainLayerOpsListChange& state, ObjectHandle object,
                                        usize removed, ErrorCode error) noexcept {
    World& world = *state.world;
    bool restored = true;
    for (usize slot = state.count - removed; slot < state.count && restored; ++slot) {
        const usize position = state.position + slot;
        FieldValue value(TerrainAllocator());
        value.kind = ValueKind::ObjectReference;
        value.reference = state.stack->layers[position];
        const PathStep at[TerrainLayerOpsPathSteps] = {{TerrainLayerOpsFieldIds().editLayers,
                                                        static_cast<uint32>(position),
                                                        PathSelector::Index}};
        restored =
            static_cast<bool>(PathInsertElement(world.Objects(), world.Access(), object,
                                                PropertyPath{Span<const PathStep>(at)}, &value));
    }

    if (!restored) {
        Log::Error(LogTerrainTools,
                   "Terrain {Terrain} could not restore its edit layer list after a failed removal",
                   state.stack->terrainGuid);
    }

    EditWrite result;
    result.error = error;
    result.changed = !restored;
    result.state = restored ? EditWriteState::NotWritten : EditWriteState::Partial;
    return result;
}

EditWrite TerrainLayerOpsListWrite(void* user, ObjectHandle object, uint32 objectIndex) noexcept {
    (void)objectIndex;
    const auto& state = *static_cast<const TerrainLayerOpsListChange*>(user);
    World& world = *state.world;
    const PathStep steps[TerrainLayerOpsPathSteps] = {{TerrainLayerOpsFieldIds().editLayers,
                                                       static_cast<uint32>(state.position),
                                                       PathSelector::Index}};
    const PropertyPath path{Span<const PathStep>(steps)};
    Result<void> written = Result<void>::Success();
    if (state.insert) {
        FieldValue value(TerrainAllocator());
        value.kind = ValueKind::ObjectReference;
        value.reference = state.inserted;
        written = PathInsertElement(world.Objects(), world.Access(), object, path, &value);
    } else {
        // 끝에서부터 뺀다(앞 원소의 자리가 바뀌지 않는다).
        usize removed = 0;
        for (usize index = state.count; index > 0; --index) {
            const PathStep at[TerrainLayerOpsPathSteps] = {
                {TerrainLayerOpsFieldIds().editLayers,
                 static_cast<uint32>(state.position + index - 1), PathSelector::Index}};
            written = PathRemoveElement(world.Objects(), world.Access(), object,
                                        PropertyPath{Span<const PathStep>(at)});
            if (!written) {
                break;
            }

            ++removed;
        }

        if (!written && removed > 0) {
            return TerrainLayerOpsRestoreRemoved(state, object, removed, written.Error());
        }
    }

    EditWrite result;
    if (!written) {
        result.error = written.Error();
        return result;
    }

    result.state = EditWriteState::Written;
    result.changed = true;
    return result;
}

// Create·Delete가 객체 이름·layer 이름에 붙이는 번호의 최대 자릿수다(usize 10진수).
constexpr usize TerrainLayerOpsMaxDigits = 20;

// 10진수 기수다.
constexpr usize TerrainLayerOpsDecimalBase = 10;

// 객체 이름의 형 조각과 번호 사이 구분자다(`TerrainStandardLayer_0`).
constexpr StringView TerrainLayerOpsObjectNameSeparator("_");

} // namespace

const TerrainLayerOpsFields& TerrainLayerOpsFieldIds() noexcept {
    static const TerrainLayerOpsFields fields = TerrainLayerOpsMakeFields();
    return fields;
}

Result<void> TerrainLayerOpsCheckFields() noexcept {
    if (TerrainLayerOpsFieldIds().complete) {
        return Result<void>::Success();
    }

    Log::Error(LogTerrainTools, "Terrain edit layer operations could not find their reflected "
                                "fields in the generated schema");
    return Result<void>::Failure(ErrorCode::InvalidArgument);
}

Result<void> TerrainLayerOpsRead(World& world, ObjectHandle terrain,
                                 TerrainLayerOpsStack& out) noexcept {
    if (auto fields = TerrainLayerOpsCheckFields(); !fields) {
        return fields;
    }

    auto read = world.With<Terrain>(terrain, [&](Terrain& owner) noexcept -> Result<void> {
        out.terrainGuid = owner.terrainGuid;
        if (auto reserved = out.layers.TryReserve(owner.editLayers.Size()); !reserved) {
            return reserved;
        }

        for (usize index = 0; index < owner.editLayers.Size(); ++index) {
            const ObjectHandle handle = owner.editLayers[index];
            if (handle.IsNull()) {
                Log::Error(LogTerrainTools,
                           "Terrain {Terrain} edit layer {Index} is null and cannot be edited",
                           owner.terrainGuid, index);
                return Result<void>::Failure(ErrorCode::InvalidArgument);
            }

            (void)out.layers.TryPushBack(handle);
        }

        return Result<void>::Success();
    });
    if (!read) {
        return read;
    }

    if (auto reserved = out.guids.TryReserve(out.layers.Size()); !reserved) {
        return reserved;
    }

    for (usize index = 0; index < out.layers.Size(); ++index) {
        auto guid = world.With<TerrainEditLayer>(
            out.layers[index], [](TerrainEditLayer& value) noexcept { return value.guid; });
        if (!guid) {
            Log::Error(LogTerrainTools,
                       "Terrain {Terrain} edit layer {Index} cannot be read and cannot be edited: "
                       "{Error}",
                       out.terrainGuid, index, ErrorCodeName(guid.Error()));
            return Result<void>::Failure(guid.Error());
        }

        (void)out.guids.TryPushBack(guid.Value());
    }

    return Result<void>::Success();
}

Result<void> TerrainLayerOpsOpen(World& world, ObjectHandle terrain, const Guid& layer,
                                 TerrainLayerOpsStack& out) noexcept {
    if (auto read = TerrainLayerOpsRead(world, terrain, out); !read) {
        return read;
    }

    for (usize index = 0; index < out.guids.Size(); ++index) {
        if (out.guids[index] == layer) {
            out.target = index;
            return Result<void>::Success();
        }
    }

    return Result<void>::Failure(ErrorCode::NotFound);
}

Result<TerrainLayerOpsFacts> TerrainLayerOpsReadFacts(World& world, ObjectHandle layer) noexcept {
    return world.With<TerrainEditLayer>(layer, [](TerrainEditLayer& value) noexcept {
        TerrainLayerOpsFacts facts;
        facts.visible = value.visible;
        facts.locked = value.locked;
        facts.editingTools = value.SupportsEditingTools();
        facts.storesData = value.NeedsPersistentTextures();
        facts.collapsesTo = value.SupportsCollapsingTo();
        facts.collapsedAway = value.SupportsBeingCollapsedAway();
        facts.heightAlpha = value.SupportsAlphaForTargetType(TerrainToolTargetType::Heightmap);
        facts.weightAlpha = value.SupportsAlphaForTargetType(TerrainToolTargetType::Weightmap);
        facts.visibilityAlpha = value.SupportsAlphaForTargetType(TerrainToolTargetType::Visibility);
        facts.name = value.name;
        return facts;
    });
}

Result<TerrainEditLayerRefusal>
TerrainLayerOpsLockedRefusal(World& world, const TerrainLayerOpsStack& stack) noexcept {
    auto facts = TerrainLayerOpsReadFacts(world, stack.layers[stack.target]);
    if (!facts) {
        return Result<TerrainEditLayerRefusal>::Failure(facts.Error());
    }

    return Result<TerrainEditLayerRefusal>::Success(
        facts.Value().locked ? TerrainEditLayerRefusal::Locked : TerrainEditLayerRefusal::None);
}

StringView TerrainLayerOpsNameText(World& world, Name name, NameLease& holder) noexcept {
    NamePool* pool = world.Objects().Names();
    if (pool == nullptr) {
        return StringView();
    }

    auto acquired = pool->Acquire(name);
    if (!acquired) {
        return StringView();
    }

    holder = Move(acquired.Value());
    return holder.View();
}

Result<bool> TerrainLayerOpsRefuse(const TerrainLayerOpsStack& stack, const Guid& layer,
                                   StringView reason) noexcept {
    Log::Warning(LogTerrainTools, "{Reason} (terrain {Terrain}, edit layer {Layer})", reason,
                 stack.terrainGuid, layer);
    return Result<bool>::Failure(ErrorCode::InvalidArgument);
}

// 도구가 layer를 고칠 수 없는 까닭을 알린다(UE CanEditLayer·CanEditTargetLayer 이유 글 — 5.5절
// TN2d2b1 표).
ErrorCode TerrainLayerOpsRefuseEdit(World& world, const TerrainLayerOpsStack& stack,
                                    const Guid& layer, TerrainEditLayerRefusal refusal) noexcept {
    switch (refusal) {
    case TerrainEditLayerRefusal::Hidden:
        return TerrainLayerOpsRefuse(stack, layer,
                                     "Painting or sculpting in a hidden layer is not allowed.")
            .Error();
    case TerrainEditLayerRefusal::Locked:
        return TerrainLayerOpsRefuse(
                   stack, layer,
                   "This layer is locked. You must unlock it before you can work on this layer.")
            .Error();
    case TerrainEditLayerRefusal::ReservedForSplines:
        return TerrainLayerOpsRefuse(stack, layer, "This layer is reserved for terrain splines.")
            .Error();
    case TerrainEditLayerRefusal::NoLayerInfo:
        return TerrainLayerOpsRefuse(
                   stack, layer,
                   "This layer has no layer info assigned yet. You must create or "
                   "assign a layer info before you can paint this layer.")
            .Error();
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
        return ErrorCode::InvalidArgument;
    }
    default:
        break;
    }

    // 도구 검사가 내지 않는 값이다(계약 위반 — 그래도 거부로 끝낸다).
    Log::Error(LogTerrainTools, "Terrain {Terrain} edit layer {Layer} edit got refusal {Refusal}",
               stack.terrainGuid, layer, static_cast<uint32>(refusal));
    return ErrorCode::InvalidArgument;
}

Result<void> TerrainLayerOpsOpenPaintLayer(World& world, ObjectHandle terrain, const Guid& layer,
                                           const AssetId& layerInfo,
                                           TerrainLayerOpsStack& out) noexcept {
    if (auto opened = TerrainLayerOpsOpen(world, terrain, layer, out); !opened) {
        return opened;
    }

    auto refusal = TerrainLayerOpsToolRefusal(world, out.layers[out.target]);
    if (!refusal) {
        return Result<void>::Failure(refusal.Error());
    }

    TerrainEditLayerRefusal reason = refusal.Value();
    if (reason == TerrainEditLayerRefusal::None && layerInfo.IsNull()) {
        reason = TerrainEditLayerRefusal::NoLayerInfo;
    }

    return reason == TerrainEditLayerRefusal::None
               ? Result<void>::Success()
               : Result<void>::Failure(TerrainLayerOpsRefuseEdit(world, out, layer, reason));
}

StringView TerrainLayerOpsTypeBaseName(const TypeLease& type) noexcept {
    const TypeSchema& schema = type.Schema();
    Span<const char> base = schema.toolName.Size() != 0 ? schema.toolName : schema.name;
    for (usize index = base.Size(); index > 0; --index) {
        if (base[index - 1] == '.' || base[index - 1] == ':') {
            base = Span<const char>(base.Data() + index, base.Size() - index);
            break;
        }
    }

    return StringView(base.Data(), base.Size());
}

Result<void> TerrainLayerOpsRequestMerge(World& world, const TerrainLayerOpsStack& stack,
                                         StringView operation, TerrainMergeKind kinds) noexcept {
    TerrainWorldSubsystem* subsystem = world.GetSubsystem<TerrainWorldSubsystem>();
    if (subsystem == nullptr) {
        Log::Error(LogTerrainTools,
                   "Terrain {Terrain} edit layer {Operation} could not request a merge: the world "
                   "has no TerrainWorldSubsystem",
                   stack.terrainGuid, operation);
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    auto requested = subsystem->RequestFullMerge(stack.terrainGuid, kinds);
    if (!requested) {
        Log::Error(LogTerrainTools,
                   "Terrain {Terrain} edit layer {Operation} could not request a merge: {Error}",
                   stack.terrainGuid, operation, ErrorCodeName(requested.Error()));
    }

    return requested;
}

Result<void> TerrainLayerOpsRequestPatchMerge(World& world, const TerrainLayerOpsStack& stack,
                                              StringView operation, const Guid& layer) noexcept {
    TerrainWorldSubsystem* subsystem = world.GetSubsystem<TerrainWorldSubsystem>();
    const TerrainInfo* const info =
        subsystem != nullptr ? subsystem->FindInfo(stack.terrainGuid) : nullptr;
    if (info == nullptr) {
        return Result<void>::Failure(TerrainLayerOpsFailed(
            stack.terrainGuid, operation, "find its components", ErrorCode::NotFound));
    }

    Array<ObjectHandle> components(TerrainAllocator());
    ErrorCode failure = ErrorCode::None;
    if (auto listed = info->ComponentsInRowMajorOrder(components); !listed) {
        failure = listed.Error();
    }

    for (const ObjectHandle component : components) {
        auto isApplied = world.With<TerrainComponent>(
            component, [&](TerrainComponent& value) noexcept -> Result<bool> {
                const TerrainComponentEditData* const data = value.EditData();
                bool found = false;
                for (usize index = 0; data != nullptr && index < data->merged.patches.Size();
                     ++index) {
                    found = found || data->merged.patches[index].layer == layer;
                }

                return Result<bool>::Success(found);
            });
        auto requested =
            isApplied && isApplied.Value()
                ? subsystem->RequestMerge(stack.terrainGuid, component,
                                          TerrainMergeKind::Heightmap | TerrainMergeKind::Weightmap)
                : Result<void>::Success();
        if (!isApplied || !requested) {
            failure = !isApplied ? isApplied.Error() : requested.Error();
        }
    }

    return failure == ErrorCode::None
               ? Result<void>::Success()
               : Result<void>::Failure(TerrainLayerOpsFailed(stack.terrainGuid, operation,
                                                             "request a merge", failure));
}

Result<bool> TerrainLayerOpsFinish(World& world, const TerrainLayerOpsStack& stack,
                                   StringView operation, const Result<EditOutcome>& edited,
                                   bool requestsMerge) noexcept {
    if (!edited) {
        return Result<bool>::Failure(edited.Error());
    }

    const EditOutcome& outcome = edited.Value();
    if (outcome.failed != 0 || outcome.partial != 0) {
        const ErrorCode error =
            outcome.firstError == ErrorCode::None ? ErrorCode::InvalidArgument : outcome.firstError;
        Log::Error(LogTerrainTools,
                   "Terrain {Terrain} edit layer {Operation} failed to write: {Error}",
                   stack.terrainGuid, operation, ErrorCodeName(error));
        return Result<bool>::Failure(error);
    }

    const bool changed = outcome.written != 0;
    if (!changed || !requestsMerge) {
        return Result<bool>::Success(changed);
    }

    if (auto requested = TerrainLayerOpsRequestMerge(
            world, stack, operation, TerrainMergeKind::Heightmap | TerrainMergeKind::Weightmap);
        !requested) {
        return Result<bool>::Failure(requested.Error());
    }

    return Result<bool>::Success(true);
}

usize TerrainLayerOpsEntryBytes(const TerrainEditLayerData& entry) noexcept {
    usize bytes = entry.heights.Size() * sizeof(entry.heights[0]) +
                  entry.heightAlpha.Size() * sizeof(entry.heightAlpha[0]);
    for (const TerrainEditLayerWeights& weights : entry.weights) {
        bytes += weights.weights.Size() * sizeof(weights.weights[0]) +
                 weights.alpha.Size() * sizeof(weights.alpha[0]);
    }

    return bytes;
}

usize TerrainLayerOpsDataBytes(const TerrainComponentEditData& data) noexcept {
    const TerrainMergedData& merged = data.merged;
    usize bytes =
        merged.heights.Size() * sizeof(uint16) + merged.normalX.Size() + merged.normalY.Size();
    for (const TerrainMergedWeights& weights : merged.weights) {
        bytes += weights.weights.Size();
    }

    for (const TerrainEditLayerData& layer : data.layers) {
        bytes += TerrainLayerOpsEntryBytes(layer);
    }

    if (data.grass.map) {
        bytes += data.grass.map->MemoryBytes();
    }

    for (const TerrainBrushStageData& stage : merged.brushStages) {
        bytes += sizeof(stage) +
                 (stage.heights.Size() + stage.inputHeights.Size()) * sizeof(stage.heights[0]);
        for (const TerrainBrushStageWeights& weights : stage.weights) {
            bytes += sizeof(weights) + weights.weights.Size() + weights.inputWeights.Size();
        }
    }

    return bytes + merged.patches.Size() * sizeof(TerrainAppliedPatch);
}

Result<void> TerrainLayerOpsRecordEntry(TerrainChangeSink& sink, const TerrainLayerOpsStack& stack,
                                        StringView operation,
                                        const TerrainLayerEntryRecord& record) noexcept {
    auto recorded = sink.RecordLayerEntry(record);
    if (!recorded) {
        Log::Error(LogTerrainTools,
                   "Terrain {Terrain} edit layer {Operation} could not record an edit layer entry "
                   "change: {Error}",
                   stack.terrainGuid, operation, ErrorCodeName(recorded.Error()));
    }

    return recorded;
}

ErrorCode TerrainLayerOpsFailed(const Guid& terrain, StringView operation, StringView what,
                                ErrorCode error) noexcept {
    Log::Error(LogTerrainTools,
               "Terrain {Terrain} edit layer {Operation} could not {What}: {Error}", terrain,
               operation, what, ErrorCodeName(error));
    return error;
}

Result<TerrainWorldEdit> TerrainLayerOpsOpenEdit(World& world, const TerrainLayerOpsStack& stack,
                                                 StringView operation,
                                                 TerrainChangeSink& sink) noexcept {
    auto opened = TerrainWorldEdit::Open(world, stack.terrainGuid, sink);
    if (!opened) {
        Log::Error(LogTerrainTools,
                   "Terrain {Terrain} edit layer {Operation} could not open the terrain edit "
                   "data: {Error}",
                   stack.terrainGuid, operation, ErrorCodeName(opened.Error()));
        return opened;
    }

    const TerrainWorldEdit& edit = opened.Value();
    bool matches = edit.LayerCount() == stack.guids.Size();
    for (usize index = 0; matches && index < stack.guids.Size(); ++index) {
        matches = edit.LayerAt(index).state.layerGuid == stack.guids[index];
    }

    if (!matches) {
        Log::Error(LogTerrainTools,
                   "Terrain {Terrain} edit layer {Operation} found that the terrain edit data does "
                   "not list the edit layers in the order the terrain does",
                   stack.terrainGuid, operation);
        return Result<TerrainWorldEdit>::Failure(ErrorCode::InvalidArgument);
    }

    return opened;
}

Result<void> TerrainLayerOpsCheckOwnerEdit(World& world, ObjectHandle terrain,
                                           const TerrainLayerOpsStack& stack,
                                           StringView operation) noexcept {
    const PathStep steps[TerrainLayerOpsPathSteps] = {{TerrainLayerOpsFieldIds().editLayers}};
    const ObjectHandle objects[] = {terrain};
    auto refused =
        CanEditTargets(world.Objects(), world.Access(), Span<const ObjectHandle>(objects),
                       PropertyPath{Span<const PathStep>(steps)}, EditOrigin::Tool);
    if (!refused) {
        return Result<void>::Failure(refused.Error());
    }

    if (refused.Value() != NoTargetIndex) {
        Log::Warning(LogTerrainTools,
                     "Terrain {Terrain} refuses to change its edit layer list ({Operation})",
                     stack.terrainGuid, operation);
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    return Result<void>::Success();
}

Result<void> TerrainLayerOpsDestroy(World& world, TerrainChangeSink& sink,
                                    const TerrainLayerOpsStack& stack, StringView operation,
                                    Span<const ObjectHandle> objects) noexcept {
    auto destroyed = sink.DestroySubobjects(world, objects);
    if (!destroyed) {
        Log::Error(LogTerrainTools,
                   "Terrain {Terrain} edit layer {Operation} could not destroy the edit layer "
                   "object(s): {Error}",
                   stack.terrainGuid, operation, ErrorCodeName(destroyed.Error()));
    }

    return destroyed;
}

Result<void> TerrainLayerOpsRemoveEntries(World& world, const TerrainLayerOpsStack& stack,
                                          StringView operation, Span<const ObjectHandle> components,
                                          const Guid& layer) noexcept {
    ErrorCode first = ErrorCode::None;
    for (const ObjectHandle component : components) {
        auto removed = world.With<TerrainComponent>(
            component, [&](TerrainComponent& value) noexcept -> Result<void> {
                TerrainComponentEditData* data = value.EditData();
                if (data == nullptr) {
                    return Result<void>::Failure(ErrorCode::InvalidArgument);
                }

                auto taken = data->TryRemoveLayer(layer);
                return taken ? Result<void>::Success() : Result<void>::Failure(taken.Error());
            });
        if (!removed) {
            Log::Error(LogTerrainTools,
                       "Terrain {Terrain} edit layer {Operation} could not remove the data of edit "
                       "layer {Layer} from a component: {Error}",
                       stack.terrainGuid, operation, layer, ErrorCodeName(removed.Error()));
            if (first == ErrorCode::None) {
                first = removed.Error();
            }
        }
    }

    return first == ErrorCode::None ? Result<void>::Success() : Result<void>::Failure(first);
}

Result<void> TerrainLayerOpsChangeList(World& world, ObjectHandle terrain,
                                       const TerrainLayerOpsStack& stack, StringView operation,
                                       TerrainLayerOpsListChange& change) noexcept {
    const PathStep steps[TerrainLayerOpsPathSteps] = {{TerrainLayerOpsFieldIds().editLayers}};
    const EditItem items[] = {
        {PropertyPath{Span<const PathStep>(steps)}, EditChangeKind::Committed}};
    const ObjectHandle objects[] = {terrain};
    const EditRequest request{.objects = Span<const ObjectHandle>(objects),
                              .items = Span<const EditItem>(items),
                              .origin = EditOrigin::Tool};
    change.stack = &stack;
    auto edited =
        EditObjects(world.Objects(), world.Access(), request, &TerrainLayerOpsListWrite, &change);
    ErrorCode error = ErrorCode::None;
    if (!edited) {
        error = edited.Error();
    } else if (edited.Value().written != 1) {
        error = edited.Value().firstError == ErrorCode::None ? ErrorCode::InvalidArgument
                                                             : edited.Value().firstError;
    }

    if (error == ErrorCode::None) {
        return Result<void>::Success();
    }

    Log::Error(LogTerrainTools,
               "Terrain {Terrain} edit layer {Operation} could not change the edit layer list: "
               "{Error}",
               stack.terrainGuid, operation, ErrorCodeName(error));
    return Result<void>::Failure(error);
}

// prefix 뒤에 number를 10진수로 붙인 글을 out에 쓴다(Create 이름 후보).
Result<void> TerrainLayerOpsNumbered(StringView prefix, usize number, String& out) noexcept {
    char digits[TerrainLayerOpsMaxDigits];
    usize count = 0;
    do {
        digits[TerrainLayerOpsMaxDigits - 1 - count] =
            static_cast<char>('0' + number % TerrainLayerOpsDecimalBase);
        number /= TerrainLayerOpsDecimalBase;
        ++count;
    } while (number != 0);

    if (auto assigned = out.TryAssign(prefix); !assigned) {
        return assigned;
    }

    return out.TryAppend(StringView(digits + TerrainLayerOpsMaxDigits - count, count));
}

// 새 layer 객체 이름이다(`<형 조각>_<n>` — UE MakeUniqueObjectName의 클래스 이름·번호). n은
// 0부터 주인 아래 IsNameTaken이 거짓인 첫 수이고, 이름이 MaxNameComponentBytes를 넘지 않게 형
// 조각을 자른다(Component 이름과 같다).
Result<void> TerrainLayerOpsUniqueObjectName(World& world, ObjectHandle outer,
                                             const TypeLease& type, String& out) noexcept {
    const StringView base = TerrainLayerOpsTypeBaseName(type);
    String prefix(TerrainAllocator());
    for (usize number = 0;; ++number) {
        usize digits = 1;
        for (usize rest = number / TerrainLayerOpsDecimalBase; rest != 0;
             rest /= TerrainLayerOpsDecimalBase) {
            ++digits;
        }

        // `_`와 번호 자리를 남긴다.
        const usize room = MaxNameComponentBytes - 1 - digits;
        const usize keep = base.ByteCount() < room ? base.ByteCount() : room;
        if (auto assigned = prefix.TryAssign(base.SliceBytes(0, keep)); !assigned) {
            return assigned;
        }

        if (auto appended = prefix.TryAppend(TerrainLayerOpsObjectNameSeparator); !appended) {
            return appended;
        }

        if (auto made = TerrainLayerOpsNumbered(prefix.View(), number, out); !made) {
            return made;
        }

        auto taken = world.Objects().IsNameTaken(world.Access(), outer, out.View());
        if (!taken) {
            return Result<void>::Failure(taken.Error());
        }

        if (!taken.Value()) {
            return Result<void>::Success();
        }
    }
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
