// edit layer 목록·속성 조작, Create·Delete, Clear(Docs/Design/Terrain 5.5절 TN2d2 세부·
// TN2d2a3·TN2d2b1).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../TerrainToolsLog.h"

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

// 경로 단계 수다(최상위 필드 하나 — 원소 index는 같은 단계에 둔다).
constexpr usize TerrainLayerOpsPathSteps = 1;

// 조작이 쓰는 필드 id다(처음 부를 때 생성 스키마에서 한 번 만든다).
struct TerrainLayerOpsFields {
    Guid editLayers{};
    Guid name{};
    Guid visible{};
    Guid locked{};
    Guid heightAlpha{};
    Guid weightAlpha{};
    Guid subtractiveLayers{};
    // 위 id를 모두 찾았는지다(생성 스키마 필드 이름이 바뀌면 거짓).
    bool complete = false;
};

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

const TerrainLayerOpsFields& TerrainLayerOpsFieldIds() noexcept {
    static const TerrainLayerOpsFields fields = TerrainLayerOpsMakeFields();
    return fields;
}

// 필드 id를 모두 찾았는지 본다. 못 찾으면 Error와 InvalidArgument다(5.5절 — 불변식 위반).
Result<void> TerrainLayerOpsCheckFields() noexcept {
    if (TerrainLayerOpsFieldIds().complete) {
        return Result<void>::Success();
    }

    Log::Error(LogTerrainTools, "Terrain edit layer operations could not find their reflected "
                                "fields in the generated schema");
    return Result<void>::Failure(ErrorCode::InvalidArgument);
}

// 주인의 edit layer 목록 사본(handle과 GUID — 색인이 같다)과 찾은 layer다.
struct TerrainLayerOpsStack {
    Array<ObjectHandle> layers{TerrainAllocator()};
    Array<Guid> guids{TerrainAllocator()};
    Guid terrainGuid{};
    usize target = 0;
};

// 조작이 보는 layer 값이다.
struct TerrainLayerOpsFacts {
    bool visible = true;
    bool locked = false;
    bool editingTools = false;
    bool collapsesTo = false;
    bool collapsedAway = false;
    bool heightAlpha = false;
    bool weightAlpha = false;
    bool visibilityAlpha = false;
    Name name{};
};

// 주인 editLayers를 읽는다. null 항목은 InvalidArgument, 읽을 수 없는 항목(사라진 handle·다른
// 형)은 그 읽기 오류이고 둘 다 Error 로그다(불변식 위반).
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

// 주인 목록을 읽고 layer(GUID)의 번호를 찾는다. 없는 GUID는 NotFound다.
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
        facts.collapsesTo = value.SupportsCollapsingTo();
        facts.collapsedAway = value.SupportsBeingCollapsedAway();
        facts.heightAlpha = value.SupportsAlphaForTargetType(TerrainToolTargetType::Heightmap);
        facts.weightAlpha = value.SupportsAlphaForTargetType(TerrainToolTargetType::Weightmap);
        facts.visibilityAlpha = value.SupportsAlphaForTargetType(TerrainToolTargetType::Visibility);
        facts.name = value.name;
        return facts;
    });
}

bool TerrainLayerOpsSupportsAlpha(const TerrainLayerOpsFacts& facts,
                                  TerrainToolTargetType type) noexcept {
    switch (type) {
    case TerrainToolTargetType::Heightmap:
        return facts.heightAlpha;
    case TerrainToolTargetType::Weightmap:
        return facts.weightAlpha;
    case TerrainToolTargetType::Visibility:
        return facts.visibilityAlpha;
    }

    return false;
}

// 대상 layer가 잠겼으면 Locked다.
Result<TerrainEditLayerRefusal>
TerrainLayerOpsLockedRefusal(World& world, const TerrainLayerOpsStack& stack) noexcept {
    auto facts = TerrainLayerOpsReadFacts(world, stack.layers[stack.target]);
    if (!facts) {
        return Result<TerrainEditLayerRefusal>::Failure(facts.Error());
    }

    return Result<TerrainEditLayerRefusal>::Success(
        facts.Value().locked ? TerrainEditLayerRefusal::Locked : TerrainEditLayerRefusal::None);
}

Result<TerrainEditLayerRefusal> TerrainLayerOpsRenameRefusal(World& world,
                                                             const TerrainLayerOpsStack& stack,
                                                             Name newName) noexcept {
    auto locked = TerrainLayerOpsLockedRefusal(world, stack);
    if (!locked || locked.Value() != TerrainEditLayerRefusal::None) {
        return locked;
    }

    // UE IsLayerNameUnique는 자기 자신도 센다(같은 이름으로 바꾸기도 거부).
    for (const ObjectHandle handle : stack.layers) {
        auto facts = TerrainLayerOpsReadFacts(world, handle);
        if (!facts) {
            return Result<TerrainEditLayerRefusal>::Failure(facts.Error());
        }

        if (facts.Value().name == newName) {
            return Result<TerrainEditLayerRefusal>::Success(TerrainEditLayerRefusal::NameExists);
        }
    }

    return Result<TerrainEditLayerRefusal>::Success(TerrainEditLayerRefusal::None);
}

Result<TerrainEditLayerRefusal> TerrainLayerOpsAlphaRefusal(World& world,
                                                            const TerrainLayerOpsStack& stack,
                                                            TerrainToolTargetType type) noexcept {
    auto facts = TerrainLayerOpsReadFacts(world, stack.layers[stack.target]);
    if (!facts) {
        return Result<TerrainEditLayerRefusal>::Failure(facts.Error());
    }

    // UE CanSetLayerAlpha는 alpha 지원을 잠금보다 먼저 본다.
    if (!TerrainLayerOpsSupportsAlpha(facts.Value(), type)) {
        return Result<TerrainEditLayerRefusal>::Success(TerrainEditLayerRefusal::AlphaUnsupported);
    }

    return Result<TerrainEditLayerRefusal>::Success(
        facts.Value().locked ? TerrainEditLayerRefusal::Locked : TerrainEditLayerRefusal::None);
}

// 이름 토큰의 표시 문자열이다(읽지 못하면 빈 문자열 — 로그에만 쓴다).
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

// 거부를 알린다: Warning 하나(UE 이유 글)와 InvalidArgument.
Result<bool> TerrainLayerOpsRefuse(const TerrainLayerOpsStack& stack, const Guid& layer,
                                   StringView reason) noexcept {
    Log::Warning(LogTerrainTools, "{Reason} (terrain {Terrain}, edit layer {Layer})", reason,
                 stack.terrainGuid, layer);
    return Result<bool>::Failure(ErrorCode::InvalidArgument);
}

// 형 조각이다(객체 이름·이유 글의 형 이름): 도구 이름, 없으면 C++ 이름이고 한정 이름
// (`rocks::A`)·Sparks 이름(`A.B`)은 마지막 조각이다(World::ComposeComponentName — Component
// 이름과 같은 규칙).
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

// alpha 미지원 거부의 이유 글이다(layer 이름과 종류 이름을 채운다).
Result<bool> TerrainLayerOpsRefuseAlpha(World& world, const TerrainLayerOpsStack& stack,
                                        const Guid& layer) noexcept {
    const ObjectHandle handle = stack.layers[stack.target];
    NameLease holder;
    StringView layerName;
    if (auto facts = TerrainLayerOpsReadFacts(world, handle); facts) {
        layerName = TerrainLayerOpsNameText(world, facts.Value().name, holder);
    }

    StringView typeName;
    auto type = world.Objects().AcquireType(world.Access(), handle);
    if (type) {
        typeName = TerrainLayerOpsTypeBaseName(type.Value());
    } else {
        Log::Error(LogTerrainTools,
                   "Terrain {Terrain} edit layer {Layer} type cannot be read: {Error}",
                   stack.terrainGuid, layer, ErrorCodeName(type.Error()));
    }

    Log::Warning(LogTerrainTools,
                 "Cannot change alpha : the type of layer {Name} ({Type}) doesn't support alpha "
                 "(terrain {Terrain}, edit layer {Layer})",
                 layerName, typeName, stack.terrainGuid, layer);
    return Result<bool>::Failure(ErrorCode::InvalidArgument);
}

// 지형 병합(kinds)을 예약한다. subsystem이 없거나 예약이 실패하면 원인을 적은 Error와 그 오류다.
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

// 편집 결과를 정리한다: 쓰기 실패는 Error 로그와 그 오류, 바뀌었고 결과에 영향을 주면 지형 전체
// 병합을 예약한다. 결과는 바뀌었는지다.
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

// layer 하나의 필드 하나를 value로 쓴다(출처 Tool, 같은 값이면 쓰지 않는다).
Result<EditOutcome> TerrainLayerOpsEditField(World& world, ObjectHandle layer, const Guid& field,
                                             const FieldValue& value) noexcept {
    const PathStep steps[TerrainLayerOpsPathSteps] = {{field}};
    const ObjectHandle objects[] = {layer};
    return EditField(world.Objects(), world.Access(), Span<const ObjectHandle>(objects),
                     PropertyPath{Span<const PathStep>(steps)}, value, EditChangeKind::Committed,
                     EditOrigin::Tool);
}

// Reorder 쓰기 상태다(EditObjects 콜백이 받는다).
struct TerrainLayerOpsReorder {
    World* world = nullptr;
    const TerrainLayerOpsStack* stack = nullptr;
    usize newIndex = 0;
};

// newIndex로 옮긴 뒤 slot 자리의 layer다.
ObjectHandle TerrainLayerOpsReorderedAt(const TerrainLayerOpsReorder& reorder,
                                        usize slot) noexcept {
    const TerrainLayerOpsStack& stack = *reorder.stack;
    if (slot == reorder.newIndex) {
        return stack.layers[stack.target];
    }

    return stack.target < reorder.newIndex ? stack.layers[slot + 1] : stack.layers[slot - 1];
}

EditWrite TerrainLayerOpsReorderWrite(void* user, ObjectHandle object,
                                      uint32 objectIndex) noexcept {
    (void)objectIndex;
    const auto& reorder = *static_cast<const TerrainLayerOpsReorder*>(user);
    World& world = *reorder.world;
    const usize first =
        reorder.stack->target < reorder.newIndex ? reorder.stack->target : reorder.newIndex;
    const usize last =
        reorder.stack->target < reorder.newIndex ? reorder.newIndex : reorder.stack->target;
    FieldValue value(TerrainAllocator());
    value.kind = ValueKind::ObjectReference;
    EditWrite result;
    for (usize slot = first; slot <= last; ++slot) {
        value.reference = TerrainLayerOpsReorderedAt(reorder, slot);
        const PathStep steps[TerrainLayerOpsPathSteps] = {
            {TerrainLayerOpsFieldIds().editLayers, static_cast<uint32>(slot), PathSelector::Index}};
        auto written = PathWrite(world.Objects(), world.Access(), object,
                                 PropertyPath{Span<const PathStep>(steps)}, value);
        if (!written) {
            result.error = written.Error();
            // 쓴 자리를 원래 handle로 거꾸로 되돌린다(5.5절 "바꾸기 전 확인과 실패").
            bool restored = true;
            for (usize back = slot; back > first; --back) {
                value.reference = reorder.stack->layers[back - 1];
                const PathStep restore[TerrainLayerOpsPathSteps] = {
                    {TerrainLayerOpsFieldIds().editLayers, static_cast<uint32>(back - 1),
                     PathSelector::Index}};
                if (!PathWrite(world.Objects(), world.Access(), object,
                               PropertyPath{Span<const PathStep>(restore)}, value)) {
                    restored = false;
                    break;
                }
            }

            if (!restored) {
                Log::Error(LogTerrainTools,
                           "Terrain {Terrain} could not restore its edit layer order after a "
                           "failed reorder",
                           reorder.stack->terrainGuid);
            }

            result.changed = !restored;
            result.state = restored ? EditWriteState::NotWritten : EditWriteState::Partial;
            return result;
        }

        result.changed = true;
    }

    result.state = EditWriteState::Written;
    return result;
}

// 빼기 표지 쓰기 상태다.
struct TerrainLayerOpsSubtractive {
    World* world = nullptr;
    usize position = 0;
    bool insert = false;
    const AssetId* layerInfo = nullptr;
};

EditWrite TerrainLayerOpsSubtractiveWrite(void* user, ObjectHandle object,
                                          uint32 objectIndex) noexcept {
    (void)objectIndex;
    const auto& state = *static_cast<const TerrainLayerOpsSubtractive*>(user);
    World& world = *state.world;
    const PathStep steps[TerrainLayerOpsPathSteps] = {{TerrainLayerOpsFieldIds().subtractiveLayers,
                                                       static_cast<uint32>(state.position),
                                                       PathSelector::Index}};
    const PropertyPath path{Span<const PathStep>(steps)};
    Result<void> written = Result<void>::Success();
    if (state.insert) {
        FieldValue fill(TerrainAllocator());
        fill.kind = ValueKind::SoftObjectReference;
        fill.guid = state.layerInfo->value;
        written = PathInsertElement(world.Objects(), world.Access(), object, path, &fill);
    } else {
        written = PathRemoveElement(world.Objects(), world.Access(), object, path);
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

// 보임 일괄 쓰기 상태다(objects는 stack.layers — 색인이 같다).
struct TerrainLayerOpsVisibility {
    World* world = nullptr;
    // 이 번호만 보인다(TerrainLayerOpsAllVisible이면 모두 보인다).
    usize only = 0;
    // 쓴 layer 색인이다(실패 때 되돌린다 — layer 수만큼 미리 잡아 둔다).
    Array<uint32>* written = nullptr;
};

constexpr usize TerrainLayerOpsAllVisible = NumericLimits<usize>::Max();

bool TerrainLayerOpsWantedVisible(const TerrainLayerOpsVisibility& state, uint32 index) noexcept {
    return state.only == TerrainLayerOpsAllVisible || state.only == index;
}

bool TerrainLayerOpsVisibilityDiffers(void* user, ObjectHandle object,
                                      uint32 objectIndex) noexcept {
    const auto& state = *static_cast<const TerrainLayerOpsVisibility*>(user);
    auto differs =
        state.world->With<TerrainEditLayer>(object, [&](TerrainEditLayer& layer) noexcept {
            return layer.visible != TerrainLayerOpsWantedVisible(state, objectIndex);
        });
    // 판정할 수 없으면 참이다(쓰기가 그 오류를 낸다 — EditDiffersFunction 규칙).
    return !differs || differs.Value();
}

EditWrite TerrainLayerOpsVisibilityWrite(void* user, ObjectHandle object,
                                         uint32 objectIndex) noexcept {
    const auto& state = *static_cast<const TerrainLayerOpsVisibility*>(user);
    World& world = *state.world;
    FieldValue value(TerrainAllocator());
    value.kind = ValueKind::Bool;
    value.boolean = TerrainLayerOpsWantedVisible(state, objectIndex);
    const PathStep steps[TerrainLayerOpsPathSteps] = {{TerrainLayerOpsFieldIds().visible}};
    auto written = PathWrite(world.Objects(), world.Access(), object,
                             PropertyPath{Span<const PathStep>(steps)}, value);
    EditWrite result;
    if (!written) {
        result.error = written.Error();
        return result;
    }

    (void)state.written->TryPushBack(objectIndex);
    result.state = EditWriteState::Written;
    result.changed = true;
    return result;
}

// 보임 되돌리기 상태다(objects는 쓴 layer — 색인은 written의 자리다).
struct TerrainLayerOpsVisibilityRestore {
    const TerrainLayerOpsVisibility* state = nullptr;
};

EditWrite TerrainLayerOpsVisibilityRestoreWrite(void* user, ObjectHandle object,
                                                uint32 objectIndex) noexcept {
    const auto& restore = *static_cast<const TerrainLayerOpsVisibilityRestore*>(user);
    const TerrainLayerOpsVisibility& state = *restore.state;
    World& world = *state.world;
    FieldValue value(TerrainAllocator());
    value.kind = ValueKind::Bool;
    value.boolean = !TerrainLayerOpsWantedVisible(state, (*state.written)[objectIndex]);
    const PathStep steps[TerrainLayerOpsPathSteps] = {{TerrainLayerOpsFieldIds().visible}};
    auto written = PathWrite(world.Objects(), world.Access(), object,
                             PropertyPath{Span<const PathStep>(steps)}, value);
    EditWrite result;
    if (!written) {
        result.error = written.Error();
        return result;
    }

    result.state = EditWriteState::Written;
    result.changed = true;
    return result;
}

// 일부만 쓰고 실패한 보임 일괄 바꾸기를 되돌린다(5.5절 — 되돌리기도 실패하면 Error).
void TerrainLayerOpsRestoreVisibility(World& world, const TerrainLayerOpsStack& stack,
                                      const TerrainLayerOpsVisibility& state,
                                      StringView operation) noexcept {
    Array<ObjectHandle> objects(TerrainAllocator());
    ErrorCode failure = ErrorCode::None;
    if (auto reserved = objects.TryReserve(state.written->Size()); !reserved) {
        failure = reserved.Error();
    } else {
        for (const uint32 index : *state.written) {
            (void)objects.TryPushBack(stack.layers[index]);
        }

        TerrainLayerOpsVisibilityRestore restore;
        restore.state = &state;
        const PathStep steps[TerrainLayerOpsPathSteps] = {{TerrainLayerOpsFieldIds().visible}};
        const EditItem items[] = {
            {PropertyPath{Span<const PathStep>(steps)}, EditChangeKind::Committed}};
        const EditRequest request{.objects = objects.View(),
                                  .items = Span<const EditItem>(items),
                                  .origin = EditOrigin::Tool};
        auto restored = EditObjects(world.Objects(), world.Access(), request,
                                    &TerrainLayerOpsVisibilityRestoreWrite, &restore);
        if (!restored) {
            failure = restored.Error();
        } else if (restored.Value().written != objects.Size()) {
            failure = restored.Value().firstError == ErrorCode::None ? ErrorCode::InvalidArgument
                                                                     : restored.Value().firstError;
        }
    }

    if (failure != ErrorCode::None) {
        Log::Error(LogTerrainTools,
                   "Terrain {Terrain} edit layer {Operation} could not restore visibility after a "
                   "failed write: {Error}",
                   stack.terrainGuid, operation, ErrorCodeName(failure));
    }
}

// 보임 일괄 바꾸기(Show Only·Show All)다.
Result<bool> TerrainLayerOpsShow(World& world, const TerrainLayerOpsStack& stack, usize only,
                                 StringView operation) noexcept {
    Array<uint32> written(TerrainAllocator());
    if (auto reserved = written.TryReserve(stack.layers.Size()); !reserved) {
        return Result<bool>::Failure(reserved.Error());
    }

    TerrainLayerOpsVisibility state;
    state.world = &world;
    state.only = only;
    state.written = &written;
    const PathStep steps[TerrainLayerOpsPathSteps] = {{TerrainLayerOpsFieldIds().visible}};
    const EditItem items[] = {
        {PropertyPath{Span<const PathStep>(steps)}, EditChangeKind::Committed}};
    const EditRequest request{.objects = stack.layers.View(),
                              .items = Span<const EditItem>(items),
                              .origin = EditOrigin::Tool};
    auto edited =
        EditObjects(world.Objects(), world.Access(), request, &TerrainLayerOpsVisibilityWrite,
                    &state, &TerrainLayerOpsVisibilityDiffers);
    if (edited && (edited.Value().failed != 0 || edited.Value().partial != 0) &&
        !written.IsEmpty()) {
        TerrainLayerOpsRestoreVisibility(world, stack, state, operation);
    }

    return TerrainLayerOpsFinish(world, stack, operation, edited, true);
}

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

// 항목이 쥔 평면 byte다(기록 예산 셈).
usize TerrainLayerOpsEntryBytes(const TerrainEditLayerData& entry) noexcept {
    usize bytes = entry.heights.Size() * sizeof(entry.heights[0]) +
                  entry.heightAlpha.Size() * sizeof(entry.heightAlpha[0]);
    for (const TerrainEditLayerWeights& weights : entry.weights) {
        bytes += weights.weights.Size() * sizeof(weights.weights[0]) +
                 weights.alpha.Size() * sizeof(weights.alpha[0]);
    }

    return bytes;
}

// 바꿀 component 하나다(맞바꾼 뒤 cleared는 원래 항목을 쥔다).
struct TerrainLayerOpsClearChange {
    usize component = 0;
    usize position = 0;
    TerrainEditLayerData cleared;
};

// layer 항목 기록 하나를 sink에 넘긴다. 실패는 원인을 적은 Error와 그 오류다.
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

// Create·Delete가 객체 이름·layer 이름에 붙이는 번호의 최대 자릿수다(usize 10진수).
constexpr usize TerrainLayerOpsMaxDigits = 20;

// 10진수 기수다.
constexpr usize TerrainLayerOpsDecimalBase = 10;

// 요청 이름이 None일 때 새 layer 이름의 base다(UE GenerateUniqueLayerName의 "Layer").
constexpr StringView TerrainLayerOpsDefaultLayerName("Layer");

// 객체 이름의 형 조각과 번호 사이 구분자다(`TerrainStandardLayer_0`).
constexpr StringView TerrainLayerOpsObjectNameSeparator("_");

// 조작의 실패 원인 Error를 남기고 그 오류를 돌려준다("could not {What}").
ErrorCode TerrainLayerOpsFailed(const Guid& terrain, StringView operation, StringView what,
                                ErrorCode error) noexcept {
    Log::Error(LogTerrainTools,
               "Terrain {Terrain} edit layer {Operation} could not {What}: {Error}", terrain,
               operation, what, ErrorCodeName(error));
    return error;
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

// 종류 입력을 본다(5.5절 TN2d2a3 "종류 입력"): 등록된 형, TerrainEditLayer 파생, 추상이 아님.
// 아니면 InvalidArgument이고 logs면(조작) 원인을 적은 Error를 남긴다(질의는 로그 없음). 형을
// 읽는 다른 오류(WrongThread 등)는 그 오류다(logs면 Error). 결과는 그 형의 lease다(이름에 쓴다).
Result<TypeLease> TerrainLayerOpsCheckKind(World& world, const TerrainLayerOpsStack& stack,
                                           TypeId kind, bool logs) noexcept {
    auto type = world.Objects().AcquireRegisteredType(world.Access(), kind);
    if (!type) {
        if (type.Error() != ErrorCode::NotFound) {
            if (logs) {
                (void)TerrainLayerOpsFailed(stack.terrainGuid, "create", "read the kind type",
                                            type.Error());
            }

            return type;
        }

        if (logs) {
            Log::Error(LogTerrainTools,
                       "Terrain {Terrain} cannot create an edit layer of kind {Kind}: the type is "
                       "not registered",
                       stack.terrainGuid, kind);
        }

        return Result<TypeLease>::Failure(ErrorCode::InvalidArgument);
    }

    const bool editLayer = type.Value().IsA(GeneratedType<TerrainEditLayer>::Id());
    const bool abstract = HasFlag(type.Value().Schema().flags, TypeFlags::Abstract);
    if (editLayer && !abstract) {
        return type;
    }

    if (logs) {
        Log::Error(
            LogTerrainTools,
            "Terrain {Terrain} cannot create an edit layer of kind {Type}: the type {Reason}",
            stack.terrainGuid, type.Value().Name(),
            editLayer ? StringView("is abstract") : StringView("is not an edit layer type"));
    }

    return Result<TypeLease>::Failure(ErrorCode::InvalidArgument);
}

// Create 거부다(UE CreateLayer·편집 layer 목록의 만들기 단추 — MaxLayersReached, 그다음
// SingleLayerKindExists). kindCount는 그 종류(IsA) layer 수다(이유 글).
Result<TerrainEditLayerRefusal>
TerrainLayerOpsCreateRefusal(World& world, const TerrainLayerOpsStack& stack, TypeId kind,
                             const TerrainSettings& settings, usize& kindCount) noexcept {
    using RefusalResult = Result<TerrainEditLayerRefusal>;
    kindCount = 0;
    if (static_cast<int64>(stack.layers.Size()) >= static_cast<int64>(settings.maxNumberOfLayers)) {
        return RefusalResult::Success(TerrainEditLayerRefusal::MaxLayersReached);
    }

    // Rocks 형에는 기본 객체가 없으므로 그 종류인 첫 layer에 SupportsMultiple을 묻는다(5.5절).
    bool multiple = true;
    for (const ObjectHandle handle : stack.layers) {
        auto type = world.Objects().AcquireType(world.Access(), handle);
        if (!type) {
            return RefusalResult::Failure(type.Error());
        }

        if (!type.Value().IsA(kind)) {
            continue;
        }

        if (kindCount == 0) {
            auto supports = world.With<TerrainEditLayer>(
                handle, [](TerrainEditLayer& layer) noexcept { return layer.SupportsMultiple(); });
            if (!supports) {
                return RefusalResult::Failure(supports.Error());
            }

            multiple = supports.Value();
        }

        ++kindCount;
    }

    return RefusalResult::Success(multiple ? TerrainEditLayerRefusal::None
                                           : TerrainEditLayerRefusal::SingleLayerKindExists);
}

// Create 거부를 알린다(UE 만들기 단추 이유 글 — 5.5절 TN2d2a3).
Result<Guid> TerrainLayerOpsRefuseCreate(const TerrainLayerOpsStack& stack, StringView typeName,
                                         TerrainEditLayerRefusal refusal,
                                         usize kindCount) noexcept {
    if (refusal == TerrainEditLayerRefusal::MaxLayersReached) {
        Log::Warning(LogTerrainTools,
                     "Currently disabled as the max number of layers has been reached. This can "
                     "be adjusted in the terrain settings : maxNumberOfLayers (terrain {Terrain})",
                     stack.terrainGuid);
    } else if (kindCount == 1) {
        Log::Warning(LogTerrainTools,
                     "Cannot create layer of type {Type} : {Count} layer of this type already "
                     "exists and only 1 is allowed (terrain {Terrain})",
                     typeName, kindCount, stack.terrainGuid);
    } else {
        Log::Warning(LogTerrainTools,
                     "Cannot create layer of type {Type} : {Count} layers of this type already "
                     "exist and only 1 is allowed (terrain {Terrain})",
                     typeName, kindCount, stack.terrainGuid);
    }

    return Result<Guid>::Failure(ErrorCode::InvalidArgument);
}

// 주인 editLayers를 출처 Tool로 바꿀 수 있는지 본다(타입 hook — 거부는 Unsupported와 Warning).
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

// 편집 원천 묶음을 연다(실패는 원인을 적은 Error와 그 오류).
Result<TerrainWorldEdit> TerrainLayerOpsOpenEdit(World& world, const TerrainLayerOpsStack& stack,
                                                 StringView operation,
                                                 TerrainChangeSink& sink) noexcept {
    auto opened = TerrainWorldEdit::Open(world, stack.terrainGuid, sink);
    if (!opened) {
        Log::Error(LogTerrainTools,
                   "Terrain {Terrain} edit layer {Operation} could not open the terrain edit "
                   "data: {Error}",
                   stack.terrainGuid, operation, ErrorCodeName(opened.Error()));
    }

    return opened;
}

// name이 기존 layer 이름(Name 비교 — 대소문자 무시)과 겹치는지다.
Result<bool> TerrainLayerOpsNameTaken(World& world, const TerrainLayerOpsStack& stack,
                                      Name name) noexcept {
    for (const ObjectHandle handle : stack.layers) {
        auto facts = TerrainLayerOpsReadFacts(world, handle);
        if (!facts) {
            return Result<bool>::Failure(facts.Error());
        }

        if (facts.Value().name == name) {
            return Result<bool>::Success(true);
        }
    }

    return Result<bool>::Success(false);
}

// 새 layer 이름이다(UE GenerateUniqueLayerName — 5.5절 TN2d2a3 "이름"). pool은 World Registry의
// 이름 pool이다. 로그를 남기지 않는다(호출자가 실패 원인을 남긴다).
Result<Name> TerrainLayerOpsUniqueLayerName(World& world, const TerrainLayerOpsStack& stack,
                                            NamePool& names, Name requested) noexcept {
    if (!requested.IsNone()) {
        auto taken = TerrainLayerOpsNameTaken(world, stack, requested);
        if (!taken) {
            return Result<Name>::Failure(taken.Error());
        }

        if (!taken.Value()) {
            return Result<Name>::Success(requested);
        }
    }

    NameLease holder;
    StringView base = TerrainLayerOpsDefaultLayerName;
    if (!requested.IsNone()) {
        auto acquired = names.Acquire(requested);
        if (!acquired) {
            return Result<Name>::Failure(acquired.Error());
        }

        holder = Move(acquired.Value());
        base = holder.View();
    }

    String candidate(TerrainAllocator());
    // 번호는 layer 수 + 1 안에서 반드시 빈다(겹치는 이름은 layer마다 하나뿐이다).
    for (usize number = 1; number <= stack.layers.Size() + 1; ++number) {
        if (auto made = TerrainLayerOpsNumbered(base, number, candidate); !made) {
            return Result<Name>::Failure(made.Error());
        }

        // pool에 없는 글이면 어느 layer도 그 이름이 아니다(찾기만 하고 pool을 늘리지 않는다).
        auto found = names.TryFind(candidate.View());
        if (found) {
            auto taken = TerrainLayerOpsNameTaken(world, stack, found.Value());
            if (!taken) {
                return Result<Name>::Failure(taken.Error());
            }

            if (taken.Value()) {
                continue;
            }
        } else if (found.Error() != ErrorCode::NotFound) {
            return Result<Name>::Failure(found.Error());
        }

        return names.TryIntern(candidate.View());
    }

    // layer 수 + 1개 후보 가운데 하나는 늘 빈다(오지 않는다).
    return Result<Name>::Failure(ErrorCode::InvalidArgument);
}

// 새 layer 객체 이름이다(`<형 조각>_<n>` — UE MakeUniqueObjectName의 클래스 이름·번호). n은
// 0부터 주인 아래 IsNameTaken이 거짓인 첫 수이고, 이름이 MaxNameComponentBytes를 넘지 않게 형
// 조각을 자른다(Component 이름과 같다).
Result<void> TerrainLayerOpsUniqueObjectName(World& world, ObjectHandle terrain,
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

        auto taken = world.Objects().IsNameTaken(world.Access(), terrain, out.View());
        if (!taken) {
            return Result<void>::Failure(taken.Error());
        }

        if (!taken.Value()) {
            return Result<void>::Success();
        }
    }
}

// 중립 항목이다(높이 32768·평면 없음 — Create).
Result<TerrainEditLayerData> TerrainLayerOpsNeutralEntry(const Guid& layer,
                                                         usize vertexCount) noexcept {
    TerrainEditLayerData entry;
    entry.layerGuid = layer;
    if (auto resized = entry.heights.TryResize(vertexCount); !resized) {
        return Result<TerrainEditLayerData>::Failure(resized.Error());
    }

    for (uint16& height : entry.heights) {
        height = TerrainHeightCodec::DefaultHeight;
    }

    return Result<TerrainEditLayerData>::Success(Move(entry));
}

// sink 구조 함수로 객체 하나를 없앤다. 실패는 원인을 적은 Error와 그 오류다.
Result<void> TerrainLayerOpsDestroy(World& world, TerrainChangeSink& sink,
                                    const TerrainLayerOpsStack& stack, StringView operation,
                                    ObjectHandle object) noexcept {
    const ObjectHandle objects[] = {object};
    auto destroyed = sink.DestroySubobjects(world, Span<const ObjectHandle>(objects));
    if (!destroyed) {
        Log::Error(LogTerrainTools,
                   "Terrain {Terrain} edit layer {Operation} could not destroy the edit layer "
                   "object: {Error}",
                   stack.terrainGuid, operation, ErrorCodeName(destroyed.Error()));
    }

    return destroyed;
}

// component들에서 layer 항목을 뺀다(Create 되돌림·Delete — 할당 없음). 첫 실패를 돌려주고 남은
// component도 계속 뺀다(실패마다 Error).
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

// editLayers 넣기·빼기 쓰기 상태다(EditObjects 콜백이 받는다).
struct TerrainLayerOpsListChange {
    World* world = nullptr;
    usize position = 0;
    // insert면 이 layer를 position에 넣는다.
    ObjectHandle inserted{};
    bool insert = false;
};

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
        written = PathRemoveElement(world.Objects(), world.Access(), object, path);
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

// editLayers를 바꾼다(EditObjects 한 번). 실패는 원인을 적은 Error와 그 오류다.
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

} // namespace

Result<TerrainEditLayerRefusal> CanDeleteTerrainEditLayer(World& world, ObjectHandle terrain,
                                                          const Guid& layer) noexcept {
    TerrainLayerOpsStack stack;
    if (auto opened = TerrainLayerOpsOpen(world, terrain, layer, stack); !opened) {
        return Result<TerrainEditLayerRefusal>::Failure(opened.Error());
    }

    if (stack.layers.Size() <= 1) {
        return Result<TerrainEditLayerRefusal>::Success(TerrainEditLayerRefusal::LastLayer);
    }

    return TerrainLayerOpsLockedRefusal(world, stack);
}

Result<TerrainEditLayerRefusal> CanReorderTerrainEditLayer(World& world, ObjectHandle terrain,
                                                           const Guid& layer) noexcept {
    TerrainLayerOpsStack stack;
    if (auto opened = TerrainLayerOpsOpen(world, terrain, layer, stack); !opened) {
        return Result<TerrainEditLayerRefusal>::Failure(opened.Error());
    }

    return TerrainLayerOpsLockedRefusal(world, stack);
}

Result<TerrainEditLayerRefusal> CanRenameTerrainEditLayer(World& world, ObjectHandle terrain,
                                                          const Guid& layer,
                                                          Name newName) noexcept {
    TerrainLayerOpsStack stack;
    if (auto opened = TerrainLayerOpsOpen(world, terrain, layer, stack); !opened) {
        return Result<TerrainEditLayerRefusal>::Failure(opened.Error());
    }

    return TerrainLayerOpsRenameRefusal(world, stack, newName);
}

Result<TerrainEditLayerRefusal> CanSetTerrainEditLayerVisibility(World& world, ObjectHandle terrain,
                                                                 const Guid& layer) noexcept {
    TerrainLayerOpsStack stack;
    if (auto opened = TerrainLayerOpsOpen(world, terrain, layer, stack); !opened) {
        return Result<TerrainEditLayerRefusal>::Failure(opened.Error());
    }

    return TerrainLayerOpsLockedRefusal(world, stack);
}

Result<TerrainEditLayerRefusal> CanSetTerrainEditLayerAlpha(World& world, ObjectHandle terrain,
                                                            const Guid& layer,
                                                            TerrainToolTargetType type) noexcept {
    TerrainLayerOpsStack stack;
    if (auto opened = TerrainLayerOpsOpen(world, terrain, layer, stack); !opened) {
        return Result<TerrainEditLayerRefusal>::Failure(opened.Error());
    }

    return TerrainLayerOpsAlphaRefusal(world, stack, type);
}

Result<TerrainEditLayerRefusal> CanCollapseTerrainEditLayer(World& world, ObjectHandle terrain,
                                                            const Guid& layer) noexcept {
    using RefusalResult = Result<TerrainEditLayerRefusal>;
    TerrainLayerOpsStack stack;
    if (auto opened = TerrainLayerOpsOpen(world, terrain, layer, stack); !opened) {
        return RefusalResult::Failure(opened.Error());
    }

    if (stack.layers.Size() <= 1) {
        return RefusalResult::Success(TerrainEditLayerRefusal::NotEnoughLayers);
    }

    if (stack.target == 0) {
        return RefusalResult::Success(TerrainEditLayerRefusal::FirstLayer);
    }

    auto top = TerrainLayerOpsReadFacts(world, stack.layers[stack.target]);
    if (!top) {
        return RefusalResult::Failure(top.Error());
    }

    auto bottom = TerrainLayerOpsReadFacts(world, stack.layers[stack.target - 1]);
    if (!bottom) {
        return RefusalResult::Failure(bottom.Error());
    }

    // UE CanCollapseLayer 순서다.
    if (!top.Value().collapsesTo) {
        return RefusalResult::Success(TerrainEditLayerRefusal::CannotCollapseTo);
    }

    if (!bottom.Value().collapsedAway) {
        return RefusalResult::Success(TerrainEditLayerRefusal::CannotBeCollapsedAway);
    }

    if (top.Value().locked) {
        return RefusalResult::Success(TerrainEditLayerRefusal::TopLocked);
    }

    if (bottom.Value().locked) {
        return RefusalResult::Success(TerrainEditLayerRefusal::BottomLocked);
    }

    return RefusalResult::Success(TerrainEditLayerRefusal::None);
}

Result<TerrainEditLayerRefusal> CanCollapseAllTerrainEditLayers(World& world,
                                                                ObjectHandle terrain) noexcept {
    using RefusalResult = Result<TerrainEditLayerRefusal>;
    TerrainLayerOpsStack stack;
    if (auto read = TerrainLayerOpsRead(world, terrain, stack); !read) {
        return RefusalResult::Failure(read.Error());
    }

    if (stack.layers.Size() <= 1) {
        return RefusalResult::Success(TerrainEditLayerRefusal::NotEnoughLayers);
    }

    auto base = TerrainLayerOpsReadFacts(world, stack.layers[0]);
    if (!base) {
        return RefusalResult::Failure(base.Error());
    }

    if (!base.Value().collapsedAway) {
        return RefusalResult::Success(TerrainEditLayerRefusal::CannotBeCollapsedAway);
    }

    for (const ObjectHandle handle : stack.layers) {
        auto facts = TerrainLayerOpsReadFacts(world, handle);
        if (!facts) {
            return RefusalResult::Failure(facts.Error());
        }

        if (facts.Value().locked) {
            return RefusalResult::Success(TerrainEditLayerRefusal::Locked);
        }
    }

    return RefusalResult::Success(TerrainEditLayerRefusal::None);
}

Result<bool> ReorderTerrainEditLayer(World& world, ObjectHandle terrain, const Guid& layer,
                                     usize newIndex) noexcept {
    TerrainLayerOpsStack stack;
    if (auto opened = TerrainLayerOpsOpen(world, terrain, layer, stack); !opened) {
        return Result<bool>::Failure(opened.Error());
    }

    auto refusal = TerrainLayerOpsLockedRefusal(world, stack);
    if (!refusal) {
        return Result<bool>::Failure(refusal.Error());
    }

    if (refusal.Value() != TerrainEditLayerRefusal::None) {
        return TerrainLayerOpsRefuse(stack, layer, "Cannot reorder a locked edit layer");
    }

    if (newIndex >= stack.layers.Size() || newIndex == stack.target) {
        Log::Error(LogTerrainTools,
                   "Terrain {Terrain} edit layer {Layer} cannot move from {From} to {To}: the "
                   "destination must be another index below {Count}",
                   stack.terrainGuid, layer, stack.target, newIndex, stack.layers.Size());
        return Result<bool>::Failure(ErrorCode::InvalidArgument);
    }

    TerrainLayerOpsReorder reorder;
    reorder.world = &world;
    reorder.stack = &stack;
    reorder.newIndex = newIndex;
    const PathStep steps[TerrainLayerOpsPathSteps] = {{TerrainLayerOpsFieldIds().editLayers}};
    const EditItem items[] = {
        {PropertyPath{Span<const PathStep>(steps)}, EditChangeKind::Committed}};
    const ObjectHandle objects[] = {terrain};
    const EditRequest request{.objects = Span<const ObjectHandle>(objects),
                              .items = Span<const EditItem>(items),
                              .origin = EditOrigin::Tool};
    auto edited = EditObjects(world.Objects(), world.Access(), request,
                              &TerrainLayerOpsReorderWrite, &reorder);
    return TerrainLayerOpsFinish(world, stack, "reorder", edited, true);
}

Result<bool> RenameTerrainEditLayer(World& world, ObjectHandle terrain, const Guid& layer,
                                    Name newName) noexcept {
    TerrainLayerOpsStack stack;
    if (auto opened = TerrainLayerOpsOpen(world, terrain, layer, stack); !opened) {
        return Result<bool>::Failure(opened.Error());
    }

    auto refusal = TerrainLayerOpsRenameRefusal(world, stack, newName);
    if (!refusal) {
        return Result<bool>::Failure(refusal.Error());
    }

    if (refusal.Value() == TerrainEditLayerRefusal::Locked) {
        return TerrainLayerOpsRefuse(stack, layer, "Cannot rename a locked edit layer");
    }

    if (refusal.Value() == TerrainEditLayerRefusal::NameExists) {
        return TerrainLayerOpsRefuse(stack, layer, "This edit layer name already exists");
    }

    FieldValue value(TerrainAllocator());
    value.kind = ValueKind::Name;
    value.name = newName;
    auto edited = TerrainLayerOpsEditField(world, stack.layers[stack.target],
                                           TerrainLayerOpsFieldIds().name, value);
    return TerrainLayerOpsFinish(world, stack, "rename", edited, false);
}

Result<bool> SetTerrainEditLayerVisible(World& world, ObjectHandle terrain, const Guid& layer,
                                        bool visible) noexcept {
    TerrainLayerOpsStack stack;
    if (auto opened = TerrainLayerOpsOpen(world, terrain, layer, stack); !opened) {
        return Result<bool>::Failure(opened.Error());
    }

    auto refusal = TerrainLayerOpsLockedRefusal(world, stack);
    if (!refusal) {
        return Result<bool>::Failure(refusal.Error());
    }

    if (refusal.Value() != TerrainEditLayerRefusal::None) {
        return TerrainLayerOpsRefuse(stack, layer,
                                     "Cannot change the visibility of a locked edit layer");
    }

    FieldValue value(TerrainAllocator());
    value.kind = ValueKind::Bool;
    value.boolean = visible;
    auto edited = TerrainLayerOpsEditField(world, stack.layers[stack.target],
                                           TerrainLayerOpsFieldIds().visible, value);
    return TerrainLayerOpsFinish(world, stack, "visibility change", edited, true);
}

Result<bool> SetTerrainEditLayerLocked(World& world, ObjectHandle terrain, const Guid& layer,
                                       bool locked) noexcept {
    TerrainLayerOpsStack stack;
    if (auto opened = TerrainLayerOpsOpen(world, terrain, layer, stack); !opened) {
        return Result<bool>::Failure(opened.Error());
    }

    FieldValue value(TerrainAllocator());
    value.kind = ValueKind::Bool;
    value.boolean = locked;
    auto edited = TerrainLayerOpsEditField(world, stack.layers[stack.target],
                                           TerrainLayerOpsFieldIds().locked, value);
    return TerrainLayerOpsFinish(world, stack, "lock change", edited, false);
}

Result<bool> SetTerrainEditLayerAlpha(World& world, ObjectHandle terrain, const Guid& layer,
                                      TerrainToolTargetType type, float alpha) noexcept {
    TerrainLayerOpsStack stack;
    if (auto opened = TerrainLayerOpsOpen(world, terrain, layer, stack); !opened) {
        return Result<bool>::Failure(opened.Error());
    }

    auto refusal = TerrainLayerOpsAlphaRefusal(world, stack, type);
    if (!refusal) {
        return Result<bool>::Failure(refusal.Error());
    }

    if (refusal.Value() == TerrainEditLayerRefusal::AlphaUnsupported) {
        return TerrainLayerOpsRefuseAlpha(world, stack, layer);
    }

    if (refusal.Value() == TerrainEditLayerRefusal::Locked) {
        return TerrainLayerOpsRefuse(stack, layer,
                                     "Cannot change the alpha of a locked edit layer");
    }

    const Interval<float> range = TerrainEditLayer::AlphaRange(type);
    // NaN은 두 비교가 모두 거짓이라 범위 안으로 읽히지 않는다(무한대는 범위 밖이다).
    if (!(alpha >= range.min && alpha <= range.max)) {
        Log::Error(LogTerrainTools,
                   "Terrain {Terrain} edit layer {Layer} alpha {Alpha} is outside [{Min}, {Max}]",
                   stack.terrainGuid, layer, alpha, range.min, range.max);
        return Result<bool>::Failure(ErrorCode::InvalidArgument);
    }

    // Visibility 대상 alpha는 쓸 필드가 없다(UE 기반 클래스도 Heightmap·Weightmap만 지원 —
    // 지원한다고 답하는 형이 생겨도 다른 필드에 쓰지 않는다).
    Guid field{};
    switch (type) {
    case TerrainToolTargetType::Heightmap:
        field = TerrainLayerOpsFieldIds().heightAlpha;
        break;
    case TerrainToolTargetType::Weightmap:
        field = TerrainLayerOpsFieldIds().weightAlpha;
        break;
    case TerrainToolTargetType::Visibility:
        Log::Error(LogTerrainTools,
                   "Terrain {Terrain} edit layer {Layer} has no visibility alpha field to write",
                   stack.terrainGuid, layer);
        return Result<bool>::Failure(ErrorCode::Unsupported);
    }

    FieldValue value(TerrainAllocator());
    value.kind = ValueKind::Float32;
    value.float32 = alpha;
    auto edited = TerrainLayerOpsEditField(world, stack.layers[stack.target], field, value);
    return TerrainLayerOpsFinish(world, stack, "alpha change", edited, true);
}

Result<bool> SetTerrainEditLayerSubtractive(World& world, ObjectHandle terrain, const Guid& layer,
                                            const AssetId& layerInfo, bool subtractive) noexcept {
    TerrainLayerOpsStack stack;
    if (auto opened = TerrainLayerOpsOpen(world, terrain, layer, stack); !opened) {
        return Result<bool>::Failure(opened.Error());
    }

    if (layerInfo.IsNull()) {
        Log::Error(LogTerrainTools,
                   "Terrain {Terrain} edit layer {Layer} subtractive blend needs a paint layer",
                   stack.terrainGuid, layer);
        return Result<bool>::Failure(ErrorCode::InvalidArgument);
    }

    // asset id 정렬 자리와 있는지를 찾는다(목록은 정렬·중복 없음 — TerrainEditLayer::Validate).
    struct Place {
        usize position = 0;
        bool present = false;
    };

    auto place = world.With<TerrainEditLayer>(
        stack.layers[stack.target], [&](TerrainEditLayer& value) noexcept {
            Place found;
            while (found.position < value.subtractiveLayers.Size() &&
                   GuidLess(value.subtractiveLayers[found.position].asset.value, layerInfo.value)) {
                ++found.position;
            }

            found.present = found.position < value.subtractiveLayers.Size() &&
                            value.subtractiveLayers[found.position].asset == layerInfo;
            return found;
        });
    if (!place) {
        return Result<bool>::Failure(place.Error());
    }

    if (place.Value().present == subtractive) {
        // 쓰지 않아도 편집 진입은 본다(EditObjects가 같은 값을 거르기 전에 보는 것과 같다).
        if (auto entered = world.Objects().CheckEditEntry(world.Access()); !entered) {
            return Result<bool>::Failure(entered.Error());
        }

        return Result<bool>::Success(false);
    }

    TerrainLayerOpsSubtractive state;
    state.world = &world;
    state.position = place.Value().position;
    state.insert = subtractive;
    state.layerInfo = &layerInfo;
    const PathStep steps[TerrainLayerOpsPathSteps] = {
        {TerrainLayerOpsFieldIds().subtractiveLayers}};
    const EditItem items[] = {
        {PropertyPath{Span<const PathStep>(steps)}, EditChangeKind::Committed}};
    const ObjectHandle objects[] = {stack.layers[stack.target]};
    const EditRequest request{.objects = Span<const ObjectHandle>(objects),
                              .items = Span<const EditItem>(items),
                              .origin = EditOrigin::Tool};
    auto edited = EditObjects(world.Objects(), world.Access(), request,
                              &TerrainLayerOpsSubtractiveWrite, &state);
    return TerrainLayerOpsFinish(world, stack, "subtractive blend change", edited, true);
}

Result<bool> ShowOnlyTerrainEditLayer(World& world, ObjectHandle terrain,
                                      const Guid& layer) noexcept {
    TerrainLayerOpsStack stack;
    if (auto opened = TerrainLayerOpsOpen(world, terrain, layer, stack); !opened) {
        return Result<bool>::Failure(opened.Error());
    }

    return TerrainLayerOpsShow(world, stack, stack.target, "show only");
}

Result<bool> ShowAllTerrainEditLayers(World& world, ObjectHandle terrain) noexcept {
    TerrainLayerOpsStack stack;
    if (auto read = TerrainLayerOpsRead(world, terrain, stack); !read) {
        return Result<bool>::Failure(read.Error());
    }

    if (stack.layers.IsEmpty()) {
        if (auto entered = world.Objects().CheckEditEntry(world.Access()); !entered) {
            return Result<bool>::Failure(entered.Error());
        }

        return Result<bool>::Success(false);
    }

    return TerrainLayerOpsShow(world, stack, TerrainLayerOpsAllVisible, "show all");
}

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

Result<TerrainEditLayerRefusal>
CanCreateTerrainEditLayer(World& world, ObjectHandle terrain, TypeId kind,
                          const TerrainSettings& settings) noexcept {
    TerrainLayerOpsStack stack;
    if (auto read = TerrainLayerOpsRead(world, terrain, stack); !read) {
        return Result<TerrainEditLayerRefusal>::Failure(read.Error());
    }

    if (auto type = TerrainLayerOpsCheckKind(world, stack, kind, false); !type) {
        return Result<TerrainEditLayerRefusal>::Failure(type.Error());
    }

    usize kindCount = 0;
    return TerrainLayerOpsCreateRefusal(world, stack, kind, settings, kindCount);
}

Result<Guid> CreateTerrainEditLayer(World& world, ObjectHandle terrain, TypeId kind, Name name,
                                    const TerrainSettings& settings,
                                    TerrainChangeSink& sink) noexcept {
    constexpr StringView operation("create");
    TerrainLayerOpsStack stack;
    if (auto read = TerrainLayerOpsRead(world, terrain, stack); !read) {
        return Result<Guid>::Failure(read.Error());
    }

    auto type = TerrainLayerOpsCheckKind(world, stack, kind, true);
    if (!type) {
        return Result<Guid>::Failure(type.Error());
    }

    usize kindCount = 0;
    auto refusal = TerrainLayerOpsCreateRefusal(world, stack, kind, settings, kindCount);
    if (!refusal) {
        return Result<Guid>::Failure(TerrainLayerOpsFailed(
            stack.terrainGuid, operation, "read the edit layer kinds", refusal.Error()));
    }

    if (refusal.Value() != TerrainEditLayerRefusal::None) {
        return TerrainLayerOpsRefuseCreate(stack, TerrainLayerOpsTypeBaseName(type.Value()),
                                           refusal.Value(), kindCount);
    }

    // 편집 원천은 EditObjects를 거치지 않으므로 편집 진입을 직접 본다.
    if (auto entered = world.Objects().CheckEditEntry(world.Access()); !entered) {
        return Result<Guid>::Failure(entered.Error());
    }

    if (auto owner = TerrainLayerOpsCheckOwnerEdit(world, terrain, stack, operation); !owner) {
        return Result<Guid>::Failure(owner.Error());
    }

    auto guid = TryNewGuid();
    if (!guid) {
        Log::Error(LogTerrainTools,
                   "Terrain {Terrain} could not make a new edit layer GUID: {Error}",
                   stack.terrainGuid, ErrorCodeName(guid.Error()));
        return Result<Guid>::Failure(guid.Error());
    }

    NamePool* names = world.Objects().Names();
    if (names == nullptr) {
        Log::Error(LogTerrainTools,
                   "Terrain {Terrain} cannot name a new edit layer: the world object registry "
                   "has no name pool",
                   stack.terrainGuid);
        return Result<Guid>::Failure(ErrorCode::NotReady);
    }

    const Guid layer = guid.Value();
    Array<ObjectHandle> components(TerrainAllocator());
    ObjectHandle created{};
    // 객체를 만든 뒤의 실패다(묶음을 놓은 뒤 객체를 없앤다).
    ErrorCode failure = ErrorCode::None;
    {
        auto opened = TerrainLayerOpsOpenEdit(world, stack, operation, sink);
        if (!opened) {
            return Result<Guid>::Failure(opened.Error());
        }

        TerrainWorldEdit& edit = opened.Value();
        Array<TerrainEditLayerData> entries(TerrainAllocator());
        if (auto reserved = components.TryReserve(edit.ComponentCount()); !reserved) {
            return Result<Guid>::Failure(TerrainLayerOpsFailed(
                stack.terrainGuid, operation, "reserve its component list", reserved.Error()));
        }

        if (auto reserved = entries.TryReserve(edit.ComponentCount()); !reserved) {
            return Result<Guid>::Failure(TerrainLayerOpsFailed(
                stack.terrainGuid, operation, "reserve its entry list", reserved.Error()));
        }

        for (usize index = 0; index < edit.ComponentCount(); ++index) {
            TerrainComponentEditData& data = edit.EditData(index);
            if (data.FindLayer(layer) != nullptr) {
                const IntVec2 key = edit.ComponentKey(index);
                Log::Error(LogTerrainTools,
                           "Terrain {Terrain} component at grid key ({X}, {Y}) already has data "
                           "for the new edit layer {Layer}",
                           stack.terrainGuid, key.x, key.y, layer);
                return Result<Guid>::Failure(ErrorCode::InvalidArgument);
            }

            auto entry = TerrainLayerOpsNeutralEntry(layer, data.VertexCount());
            if (!entry) {
                return Result<Guid>::Failure(TerrainLayerOpsFailed(
                    stack.terrainGuid, operation, "prepare the new entry", entry.Error()));
            }

            // 뒤 넣기가 할당하지 않게 자리를 미리 잡는다(용량만 바뀐다).
            if (auto reserved = data.layers.TryReserve(data.layers.Size() + 1); !reserved) {
                return Result<Guid>::Failure(TerrainLayerOpsFailed(
                    stack.terrainGuid, operation, "reserve a component entry", reserved.Error()));
            }

            (void)entries.TryPushBack(Move(entry.Value()));
            (void)components.TryPushBack(edit.ComponentAt(index));
        }

        auto layerName = TerrainLayerOpsUniqueLayerName(world, stack, *names, name);
        if (!layerName) {
            return Result<Guid>::Failure(TerrainLayerOpsFailed(
                stack.terrainGuid, operation, "name the new edit layer", layerName.Error()));
        }

        String objectName(TerrainAllocator());
        if (auto named = TerrainLayerOpsUniqueObjectName(world, terrain, type.Value(), objectName);
            !named) {
            Log::Error(LogTerrainTools,
                       "Terrain {Terrain} could not name the new edit layer object: {Error}",
                       stack.terrainGuid, ErrorCodeName(named.Error()));
            return Result<Guid>::Failure(named.Error());
        }

        auto made = sink.CreateSubobject(world, terrain, kind, objectName.View());
        if (!made) {
            Log::Error(LogTerrainTools,
                       "Terrain {Terrain} could not create the edit layer object {Name}: {Error}",
                       stack.terrainGuid, objectName.View(), ErrorCodeName(made.Error()));
            return Result<Guid>::Failure(made.Error());
        }

        created = made.Value();
        // 첫 값은 편집 밖 직접 쓰기다(아직 어디에도 이어지지 않았다 — UE도 생성 뒤 SetName).
        const Name chosen = layerName.Value();
        auto set = world.With<TerrainEditLayer>(created, [&](TerrainEditLayer& value) noexcept {
            value.guid = layer;
            value.name = chosen;
        });
        if (!set) {
            failure = TerrainLayerOpsFailed(stack.terrainGuid, operation,
                                            "set up the new edit layer object", set.Error());
        }

        for (usize index = 0; failure == ErrorCode::None && index < edit.ComponentCount();
             ++index) {
            TerrainLayerEntryRecord record;
            record.component = edit.ComponentAt(index);
            record.layerGuid = layer;
            record.position = edit.EditData(index).layers.Size();
            record.change = TerrainLayerEntryChange::Added;
            if (auto recorded = TerrainLayerOpsRecordEntry(sink, stack, operation, record);
                !recorded) {
                failure = recorded.Error();
            }
        }

        for (usize index = 0; failure == ErrorCode::None && index < edit.ComponentCount();
             ++index) {
            TerrainComponentEditData& data = edit.EditData(index);
            auto inserted = data.TryInsertLayer(data.layers.Size(), Move(entries[index]));
            if (inserted) {
                continue;
            }

            failure = TerrainLayerOpsFailed(stack.terrainGuid, operation,
                                            "add the data of the new edit layer", inserted.Error());
            for (usize back = index; back > 0; --back) {
                if (auto removed = edit.EditData(back - 1).TryRemoveLayer(layer); !removed) {
                    (void)TerrainLayerOpsFailed(stack.terrainGuid, operation,
                                                "remove the data it added", removed.Error());
                }
            }
        }
    }

    // 객체는 묶음(component Borrow)을 놓은 뒤 없앤다(에디터 sink의 DestroySubobjectsRecorded는
    // Borrow가 있으면 GC 안전 지점이 아니라 Busy다).
    if (failure != ErrorCode::None) {
        (void)TerrainLayerOpsDestroy(world, sink, stack, operation, created);
        return Result<Guid>::Failure(failure);
    }

    // 묶음을 놓은 뒤 주인 목록을 바꾼다(묶음이 사는 동안 edit layer 목록을 바꾸지 않는다).
    TerrainLayerOpsListChange change;
    change.world = &world;
    change.position = stack.layers.Size();
    change.inserted = created;
    change.insert = true;
    if (auto listed = TerrainLayerOpsChangeList(world, terrain, stack, operation, change);
        !listed) {
        // 되돌림 실패는 각각 Error를 남긴다(남은 것은 호출자 Cancel이 되돌린다).
        (void)TerrainLayerOpsRemoveEntries(world, stack, operation, components.View(), layer);
        (void)TerrainLayerOpsDestroy(world, sink, stack, operation, created);
        return Result<Guid>::Failure(listed.Error());
    }

    return Result<Guid>::Success(layer);
}

Result<void> DeleteTerrainEditLayer(World& world, ObjectHandle terrain, const Guid& layer,
                                    TerrainChangeSink& sink) noexcept {
    constexpr StringView operation("delete");
    TerrainLayerOpsStack stack;
    if (auto opened = TerrainLayerOpsOpen(world, terrain, layer, stack); !opened) {
        return opened;
    }

    if (stack.layers.Size() <= 1) {
        (void)TerrainLayerOpsRefuse(stack, layer, "The last layer cannot be deleted");
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto locked = TerrainLayerOpsLockedRefusal(world, stack);
    if (!locked) {
        return Result<void>::Failure(locked.Error());
    }

    if (locked.Value() != TerrainEditLayerRefusal::None) {
        (void)TerrainLayerOpsRefuse(stack, layer, "Cannot delete a locked edit layer");
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (auto entered = world.Objects().CheckEditEntry(world.Access()); !entered) {
        return entered;
    }

    if (auto owner = TerrainLayerOpsCheckOwnerEdit(world, terrain, stack, operation); !owner) {
        return owner;
    }

    Array<ObjectHandle> components(TerrainAllocator());
    {
        auto opened = TerrainLayerOpsOpenEdit(world, stack, operation, sink);
        if (!opened) {
            return Result<void>::Failure(opened.Error());
        }

        TerrainWorldEdit& edit = opened.Value();
        Array<usize> positions(TerrainAllocator());
        if (auto reserved = components.TryReserve(edit.ComponentCount()); !reserved) {
            return Result<void>::Failure(TerrainLayerOpsFailed(
                stack.terrainGuid, operation, "reserve its component list", reserved.Error()));
        }

        if (auto reserved = positions.TryReserve(edit.ComponentCount()); !reserved) {
            return Result<void>::Failure(TerrainLayerOpsFailed(
                stack.terrainGuid, operation, "reserve its entry positions", reserved.Error()));
        }

        usize bytes = 0;
        for (usize index = 0; index < edit.ComponentCount(); ++index) {
            const TerrainComponentEditData& data = edit.EditData(index);
            auto position = data.FindLayerIndex(layer);
            if (!position) {
                // 묶음 열기(TerrainEditData::Create)가 모든 component의 layer 항목을 확인했다.
                const IntVec2 key = edit.ComponentKey(index);
                Log::Error(LogTerrainTools,
                           "Terrain {Terrain} component at grid key ({X}, {Y}) has no data for "
                           "edit layer {Layer}",
                           stack.terrainGuid, key.x, key.y, layer);
                return Result<void>::Failure(ErrorCode::InvalidArgument);
            }

            bytes += TerrainLayerOpsEntryBytes(data.layers[position.Value()]);
            (void)positions.TryPushBack(position.Value());
            (void)components.TryPushBack(edit.ComponentAt(index));
        }

        for (usize index = 0; index < edit.ComponentCount(); ++index) {
            TerrainLayerEntryRecord record;
            record.component = edit.ComponentAt(index);
            record.layerGuid = layer;
            record.position = positions[index];
            record.change = TerrainLayerEntryChange::Removed;
            record.removed = &edit.EditData(index).layers[positions[index]];
            if (auto recorded = TerrainLayerOpsRecordEntry(sink, stack, operation, record);
                !recorded) {
                return recorded;
            }
        }

        // 기록이 모두 끝났다. 예산을 넘었으면 알린다(기록이 실패한 조작에는 남기지 않는다).
        const usize budget = sink.SnapshotBudgetBytes();
        if (bytes > budget) {
            Log::Warning(LogTerrainTools,
                         "Terrain {Terrain} edit layer {Layer} {Operation} records {Bytes} bytes, "
                         "more than the undo budget of {Budget} bytes; it may not be undoable",
                         stack.terrainGuid, layer, operation, bytes, budget);
        }
    }

    // 목록 빼기가 실패하면 아무것도 바뀌지 않았다(항목은 그대로다 — 받은 기록은 되돌려도 같다).
    TerrainLayerOpsListChange change;
    change.world = &world;
    change.position = stack.target;
    if (auto listed = TerrainLayerOpsChangeList(world, terrain, stack, operation, change);
        !listed) {
        return listed;
    }

    // 항목 빼기는 할당이 없어 실패하지 않는다(실패는 불변식 위반 — Error, 호출자가 Cancel한다).
    if (auto removed =
            TerrainLayerOpsRemoveEntries(world, stack, operation, components.View(), layer);
        !removed) {
        return removed;
    }

    if (auto destroyed =
            TerrainLayerOpsDestroy(world, sink, stack, operation, stack.layers[stack.target]);
        !destroyed) {
        return destroyed;
    }

    return TerrainLayerOpsRequestMerge(world, stack, operation,
                                       TerrainMergeKind::Heightmap | TerrainMergeKind::Weightmap);
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
