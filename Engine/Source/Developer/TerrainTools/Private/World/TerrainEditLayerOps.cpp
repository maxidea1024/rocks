// edit layer 목록·속성 조작(Docs/Design/Terrain 5.5절 TN2d2 세부).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../TerrainToolsLog.h"

#include <Base/Guid.h>
#include <Base/NumericLimits.h>
#include <Core/Containers/Array.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <Object/EditObjects.h>
#include <Object/PropertyPath.h>
#include <Object/RuntimeTypeOps.h>
#include <Terrain/Actors/Terrain.generated.h>
#include <Terrain/EditLayers/TerrainEditLayer.generated.h>
#include <Terrain/TerrainAllocator.h>
#include <Terrain/World/TerrainMergeKind.h>
#include <Terrain/World/TerrainWorldSubsystem.h>
#include <TerrainTools/World/TerrainEditLayerOps.h>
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

    return fields;
}

const TerrainLayerOpsFields& TerrainLayerOpsFieldIds() noexcept {
    static const TerrainLayerOpsFields fields = TerrainLayerOpsMakeFields();
    return fields;
}

// 주인의 edit layer 목록 사본과 찾은 layer다.
struct TerrainLayerOpsStack {
    Array<ObjectHandle> layers{TerrainAllocator()};
    Guid terrainGuid{};
    usize target = 0;
};

// 조작이 보는 layer 값이다.
struct TerrainLayerOpsFacts {
    bool locked = false;
    bool collapsesTo = false;
    bool collapsedAway = false;
    bool heightAlpha = false;
    bool weightAlpha = false;
    bool visibilityAlpha = false;
    Name name{};
};

// 주인 editLayers를 읽는다. null 항목은 InvalidArgument와 Error 로그다.
Result<void> TerrainLayerOpsRead(World& world, ObjectHandle terrain,
                                 TerrainLayerOpsStack& out) noexcept {
    return world.With<Terrain>(terrain, [&](Terrain& owner) noexcept -> Result<void> {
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
}

// 주인 목록을 읽고 layer(GUID)의 번호를 찾는다. 없는 GUID는 NotFound다.
Result<void> TerrainLayerOpsOpen(World& world, ObjectHandle terrain, const Guid& layer,
                                 TerrainLayerOpsStack& out) noexcept {
    if (auto read = TerrainLayerOpsRead(world, terrain, out); !read) {
        return read;
    }

    for (usize index = 0; index < out.layers.Size(); ++index) {
        auto same =
            world.With<TerrainEditLayer>(out.layers[index], [&](TerrainEditLayer& value) noexcept {
                return value.guid == layer;
            });
        if (!same) {
            return Result<void>::Failure(same.Error());
        }

        if (same.Value()) {
            out.target = index;
            return Result<void>::Success();
        }
    }

    return Result<void>::Failure(ErrorCode::NotFound);
}

Result<TerrainLayerOpsFacts> TerrainLayerOpsReadFacts(World& world, ObjectHandle layer) noexcept {
    return world.With<TerrainEditLayer>(layer, [](TerrainEditLayer& value) noexcept {
        TerrainLayerOpsFacts facts;
        facts.locked = value.locked;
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
        typeName = type.Value().Name();
    }

    Log::Warning(LogTerrainTools,
                 "Cannot change alpha : the type of layer {Name} ({Type}) doesn't support alpha "
                 "(terrain {Terrain}, edit layer {Layer})",
                 layerName, typeName, stack.terrainGuid, layer);
    return Result<bool>::Failure(ErrorCode::InvalidArgument);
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

    TerrainWorldSubsystem* subsystem = world.GetSubsystem<TerrainWorldSubsystem>();
    Result<void> requested = Result<void>::Failure(ErrorCode::NotFound);
    if (subsystem != nullptr) {
        requested = subsystem->RequestFullMerge(stack.terrainGuid, TerrainMergeKind::Heightmap |
                                                                       TerrainMergeKind::Weightmap);
    }

    if (!requested) {
        Log::Error(LogTerrainTools,
                   "Terrain {Terrain} edit layer {Operation} could not request a merge: {Error}",
                   stack.terrainGuid, operation, ErrorCodeName(requested.Error()));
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
            result.state = result.changed ? EditWriteState::Partial : EditWriteState::NotWritten;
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

    result.state = EditWriteState::Written;
    result.changed = true;
    return result;
}

// 보임 일괄 바꾸기(Show Only·Show All)다.
Result<bool> TerrainLayerOpsShow(World& world, const TerrainLayerOpsStack& stack, usize only,
                                 StringView operation) noexcept {
    TerrainLayerOpsVisibility state;
    state.world = &world;
    state.only = only;
    const PathStep steps[TerrainLayerOpsPathSteps] = {{TerrainLayerOpsFieldIds().visible}};
    const EditItem items[] = {
        {PropertyPath{Span<const PathStep>(steps)}, EditChangeKind::Committed}};
    const EditRequest request{.objects = stack.layers.View(),
                              .items = Span<const EditItem>(items),
                              .origin = EditOrigin::Tool};
    auto edited =
        EditObjects(world.Objects(), world.Access(), request, &TerrainLayerOpsVisibilityWrite,
                    &state, &TerrainLayerOpsVisibilityDiffers);
    return TerrainLayerOpsFinish(world, stack, operation, edited, true);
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

    // Visibility 대상 alpha를 지원하는 layer는 아직 없다(UE 기반 클래스도 Heightmap·Weightmap만).
    const Guid field = type == TerrainToolTargetType::Heightmap
                           ? TerrainLayerOpsFieldIds().heightAlpha
                           : TerrainLayerOpsFieldIds().weightAlpha;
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
        return Result<bool>::Success(false);
    }

    return TerrainLayerOpsShow(world, stack, TerrainLayerOpsAllVisible, "show all");
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
