#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "TerrainEditorLog.h"

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Guid.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Move.h>
#include <EditorBackend/Transactions/StructuralStep.h>
#include <EditorBackend/Transactions/TransactionHistory.h>
#include <EditorBackend/WorldEditing/StructuralEdits.h>
#include <Terrain/Actors/TerrainProxy.generated.h>
#include <Terrain/Components/TerrainComponent.generated.h>
#include <Terrain/TerrainAllocator.h>
#include <TerrainEditor/TerrainEditorChangeSink.h>
#include <TerrainEditor/TerrainRectChangeStep.h>
#include <TerrainTools/Edit/TerrainActorSpawn.h>
#include <TerrainTools/Edit/TerrainComponentAdd.h>
#include <TerrainTools/Edit/TerrainComponentPrepare.h>
#include <TerrainTools/Edit/TerrainSpawnPrepare.h>
#include <World/World.h>

namespace rocks {

namespace {

// 기록 Spawn의 준비 단계다(user는 TerrainSpawnPrepare — SpawnActor 호출 동안 산다).
Result<void> EditorSinkSpawnPrepare(World& world, ObjectHandle actor, void* user) noexcept {
    return static_cast<TerrainSpawnPrepare*>(user)->Prepare(world, actor);
}

// 기록 component 추가의 준비 단계다(user는 TerrainComponentPrepare — AddComponent 호출 동안 산다).
Result<void> EditorSinkComponentPrepare(World& world, ObjectHandle component, void* user) noexcept {
    return static_cast<TerrainComponentPrepare*>(user)->Prepare(world, component);
}

// component의 소유 proxy Actor와 그 지형 GUID다.
struct EditorSinkOwner {
    ObjectHandle actor{};
    Guid terrainGuid;
};

Result<EditorSinkOwner> EditorSinkFindOwner(World& world, ObjectHandle component) noexcept {
    auto owner = world.With<TerrainComponent>(
        component, [](TerrainComponent& value) noexcept { return value.GetOwner(); });
    if (!owner) {
        return Result<EditorSinkOwner>::Failure(owner.Error());
    }

    EditorSinkOwner found;
    found.actor = owner.Value();
    auto guid = world.With<TerrainProxy>(
        found.actor, [](TerrainProxy& proxy) noexcept { return proxy.terrainGuid; });
    if (!guid) {
        return Result<EditorSinkOwner>::Failure(guid.Error());
    }

    found.terrainGuid = guid.Value();
    return Result<EditorSinkOwner>::Success(found);
}

} // namespace

TerrainEditorChangeSink::TerrainEditorChangeSink(editor::TransactionHistory& history,
                                                 World& world) noexcept
    : history_(history), world_(world) {
}

TerrainEditorChangeSink::~TerrainEditorChangeSink() = default;

Result<void> TerrainEditorChangeSink::BeginOperation() noexcept {
    if (operating_) {
        Log::Error(LogTerrainEditor, "Terrain editor operation began while another one was open");
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (!history_.IsOpen()) {
        Log::Error(LogTerrainEditor,
                   "Terrain editor operation needs an open transaction to record into");
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    operationId_ = history_.OpenId();
    operating_ = true;
    current_ = nullptr;
    return Result<void>::Success();
}

void TerrainEditorChangeSink::EndOperation() noexcept {
    operating_ = false;
    operationId_ = 0;
    current_ = nullptr;
}

Result<void> TerrainEditorChangeSink::CheckRecording(const char* what) const noexcept {
    if (!operating_) {
        Log::Error(LogTerrainEditor,
                   "Terrain {What} was refused: it happened outside a terrain editor operation",
                   StringView(what));
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (history_.OpenId() != operationId_) {
        Log::Error(LogTerrainEditor,
                   "Terrain {What} was refused: the transaction of the operation is no longer "
                   "open",
                   StringView(what));
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    return Result<void>::Success();
}

Result<void> TerrainEditorChangeSink::CheckStructural(const World& world,
                                                      const char* what) const noexcept {
    if (auto checked = CheckRecording(what); !checked) {
        return checked;
    }

    if (&world != &world_) {
        Log::Error(LogTerrainEditor,
                   "Terrain {What} was refused: it names a different world than the sink records",
                   StringView(what));
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    return Result<void>::Success();
}

Result<void> TerrainEditorChangeSink::AddTo(TerrainRectChangeStep& step,
                                            const Pending& record) noexcept {
    if (record.change != nullptr) {
        return step.TryAddChange(*record.change);
    }

    return record.entry != nullptr ? step.TryAddLayerEntry(*record.entry)
                                   : step.TryAddWeightPlane(*record.plane);
}

Result<void> TerrainEditorChangeSink::Append(ObjectHandle component,
                                             const Pending& record) noexcept {
    const char* what = record.change != nullptr  ? "change record"
                       : record.entry != nullptr ? "edit layer entry record"
                                                 : "weight plane record";
    if (auto checked = CheckRecording(what); !checked) {
        return checked;
    }

    if (component.IsNull()) {
        Log::Error(LogTerrainEditor, "Terrain {What} was refused: it names no component",
                   StringView(what));
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto owner = EditorSinkFindOwner(world_, component);
    if (!owner) {
        Log::Error(LogTerrainEditor,
                   "Terrain {What} was refused: its component or owner actor could not be read: "
                   "{Error}",
                   StringView(what), ErrorCodeName(owner.Error()));
        return Result<void>::Failure(owner.Error());
    }

    // 같은 Transaction의 마지막 단계이고 기준 Actor가 같으면 그 단계에 붙인다.
    const editor::StructuralStep* last = history_.LastOpenStep();
    if (current_ != nullptr && last == current_ && current_->Owner() == owner.Value().actor) {
        auto added = AddTo(*current_, record);
        if (!added) {
            Log::Error(LogTerrainEditor, "Terrain {Terrain} {What} could not be kept: {Error}",
                       owner.Value().terrainGuid, StringView(what), ErrorCodeName(added.Error()));
        }

        return added;
    }

    auto made = UniquePtr<TerrainRectChangeStep>::TryMake(
        TerrainAllocator(), world_, owner.Value().actor, owner.Value().terrainGuid);
    if (!made) {
        Log::Error(LogTerrainEditor, "Terrain {Terrain} {What} step could not be made: {Error}",
                   owner.Value().terrainGuid, StringView(what), ErrorCodeName(made.Error()));
        return Result<void>::Failure(made.Error());
    }

    TerrainRectChangeStep* step = made.Value().Get();
    auto added = AddTo(*step, record);
    if (!added) {
        Log::Error(LogTerrainEditor, "Terrain {Terrain} {What} could not be kept: {Error}",
                   owner.Value().terrainGuid, StringView(what), ErrorCodeName(added.Error()));
        return added;
    }

    if (auto reserved = history_.ReserveStructural(); !reserved) {
        Log::Error(LogTerrainEditor,
                   "Terrain {Terrain} {What} could not reserve a transaction step: {Error}",
                   owner.Value().terrainGuid, StringView(what), ErrorCodeName(reserved.Error()));
        return reserved;
    }

    UniquePtr<editor::StructuralStep> recorded = Move(made.Value());
    if (auto stored = history_.RecordStructural(recorded); !stored) {
        history_.CancelReservation(1);
        Log::Error(LogTerrainEditor,
                   "Terrain {Terrain} {What} could not be added to the transaction: {Error}",
                   owner.Value().terrainGuid, StringView(what), ErrorCodeName(stored.Error()));
        return stored;
    }

    current_ = step;
    return Result<void>::Success();
}

Result<void> TerrainEditorChangeSink::RecordChange(const TerrainChangeRecord& change) noexcept {
    return Append(change.component, {.change = &change});
}

Result<void>
TerrainEditorChangeSink::RecordLayerEntry(const TerrainLayerEntryRecord& entry) noexcept {
    return Append(entry.component, {.entry = &entry});
}

Result<void>
TerrainEditorChangeSink::RecordWeightPlane(const TerrainWeightPlaneRecord& plane) noexcept {
    return Append(plane.component, {.plane = &plane});
}

usize TerrainEditorChangeSink::SnapshotBudgetBytes() const noexcept {
    return history_.Limits().maxSnapshotBytes;
}

Result<ObjectHandle> TerrainEditorChangeSink::CreateSubobject(World& world, ObjectHandle outer,
                                                              TypeId type,
                                                              StringView name) noexcept {
    if (auto checked = CheckStructural(world, "subobject creation"); !checked) {
        return Result<ObjectHandle>::Failure(checked.Error());
    }

    return editor::NewSubobjectRecorded(history_, world, outer, type, name);
}

Result<void> TerrainEditorChangeSink::DestroySubobjects(World& world,
                                                        Span<const ObjectHandle> objects) noexcept {
    if (auto checked = CheckStructural(world, "subobject destruction"); !checked) {
        return checked;
    }

    return editor::DestroySubobjectsRecorded(history_, world, objects);
}

Result<void> TerrainEditorChangeSink::SpawnActors(World& world,
                                                  Span<const TerrainActorSpawn> spawns,
                                                  Span<ObjectHandle> spawned) noexcept {
    if (auto checked = CheckStructural(world, "terrain spawning"); !checked) {
        return checked;
    }

    Array<editor::ActorSpawn> wrapped(TerrainAllocator());
    if (auto reserved = wrapped.TryReserve(spawns.Size()); !reserved) {
        return reserved;
    }

    for (const TerrainActorSpawn& spawn : spawns) {
        (void)wrapped.TryPushBack(
            editor::ActorSpawn{spawn.type, spawn.params, {&EditorSinkSpawnPrepare, spawn.prepare}});
    }

    return editor::SpawnActorsRecorded(history_, world, wrapped.View(), spawned);
}

Result<void> TerrainEditorChangeSink::DestroyActors(World& world,
                                                    Span<const ObjectHandle> actors) noexcept {
    if (auto checked = CheckStructural(world, "terrain actor destruction"); !checked) {
        return checked;
    }

    return editor::DestroyActorsRecorded(history_, world, actors);
}

Result<void> TerrainEditorChangeSink::AddComponents(World& world,
                                                    Span<const TerrainComponentAdd> adds,
                                                    Span<ObjectHandle> added) noexcept {
    if (auto checked = CheckStructural(world, "component creation"); !checked) {
        return checked;
    }

    Array<editor::ComponentAdd> wrapped(TerrainAllocator());
    if (auto reserved = wrapped.TryReserve(adds.Size()); !reserved) {
        return reserved;
    }

    for (const TerrainComponentAdd& add : adds) {
        (void)wrapped.TryPushBack(
            editor::ComponentAdd{add.actor, add.type, {&EditorSinkComponentPrepare, add.prepare}});
    }

    return editor::AddComponentsRecorded(history_, world, wrapped.View(), added);
}

Result<void>
TerrainEditorChangeSink::DestroyComponents(World& world,
                                           Span<const ObjectHandle> components) noexcept {
    if (auto checked = CheckStructural(world, "component destruction"); !checked) {
        return checked;
    }

    return editor::DestroyComponentsRecorded(history_, world, components);
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
