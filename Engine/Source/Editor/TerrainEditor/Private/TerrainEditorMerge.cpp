#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "TerrainEditorLog.h"

#include <Base/Guid.h>
#include <Core/Containers/Array.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Guid.h>
#include <Core/Text/StringView.h>
#include <EditorBackend/Transactions/TransactionHistory.h>
#include <Core/Containers/Span.h>
#include <Meta/TypeSchema.h>
#include <Object/NativeClass.h>
#include <Object/ObjectRegistry.h>
#include <Object/PropertyPath.h>
#include <Object/TypeLease.h>
#include <Terrain/Actors/Terrain.generated.h>
#include <Terrain/Actors/TerrainProxy.generated.h>
#include <Terrain/Components/TerrainComponent.generated.h>
#include <Terrain/EditLayers/TerrainEditLayer.generated.h>
#include <Terrain/TerrainAllocator.h>
#include <Terrain/World/TerrainMergeKind.h>
#include <Terrain/World/TerrainWorldSubsystem.h>
#include <TerrainEditor/TerrainEditorMerge.h>
#include <TerrainTools/World/TerrainPaintLayerSource.h>
#include <TerrainTools/World/TerrainWorldMerge.h>
#include <World/Actor.generated.h>
#include <World/SceneComponent.generated.h>
#include <World/World.h>

namespace rocks {

namespace {

// 처리기가 거는 병합 종류다(UE Update_All의 높이·weight 몫).
constexpr TerrainMergeKind EditorMergeAllKinds =
    TerrainMergeKind::Heightmap | TerrainMergeKind::Weightmap;

// T의 생성 스키마에서 도구 이름이 name인 필드 id다(없으면 빈 Guid).
template <typename T>
Guid EditorMergeFieldOf(StringView name) noexcept {
    for (const FieldSchema& schema : GeneratedType<T>::Schema().fields) {
        const Span<const char> tool = EffectiveToolName(schema);
        if (StringView(tool.Data(), tool.Size()) == name) {
            return schema.id;
        }
    }

    return Guid{};
}

// 편집 항목 가운데 첫 필드가 field인 것이 있는지다.
bool EditorMergeTouches(Span<const EditItem> items, const Guid& field) noexcept {
    for (const EditItem& item : items) {
        if (!item.path.steps.IsEmpty() && item.path.steps[0].fieldId == field) {
            return true;
        }
    }

    return false;
}

// 되쓴 필드 가운데 field가 있는지다.
bool EditorMergeUndid(Span<const Guid> fields, const Guid& field) noexcept {
    for (const Guid& candidate : fields) {
        if (candidate == field) {
            return true;
        }
    }

    return false;
}

// 객체가 이미 없어 예약할 것이 없는 오류다(undo가 없앤 객체 — 주인의 editLayers 쪽이 예약한다).
bool EditorMergeGone(ErrorCode error) noexcept {
    return error == ErrorCode::StaleHandle || error == ErrorCode::Destroyed;
}

// 처리기가 보는 객체 종류다.
enum class EditorMergeObject : uint8 {
    Other,
    EditLayer,
    Terrain,
    Component,
    Scene
};

Result<EditorMergeObject> EditorMergeClassify(World& world, ObjectHandle object) noexcept {
    auto lease = world.Objects().AcquireType(world.Access(), object);
    if (!lease) {
        return Result<EditorMergeObject>::Failure(lease.Error());
    }

    const TypeLease& type = lease.Value();
    if (type.IsA(ObjectTypeIdOf<TerrainEditLayer>())) {
        return Result<EditorMergeObject>::Success(EditorMergeObject::EditLayer);
    }

    if (type.IsA(ObjectTypeIdOf<Terrain>())) {
        return Result<EditorMergeObject>::Success(EditorMergeObject::Terrain);
    }

    if (type.IsA(ObjectTypeIdOf<TerrainComponent>())) {
        return Result<EditorMergeObject>::Success(EditorMergeObject::Component);
    }

    if (type.IsA(ObjectTypeIdOf<SceneComponent>())) {
        return Result<EditorMergeObject>::Success(EditorMergeObject::Scene);
    }

    return Result<EditorMergeObject>::Success(EditorMergeObject::Other);
}

// 객체를 읽지 못했을 때다. 없어진 객체는 조용히 넘기고(예약할 것이 없다) 그 밖은 Warning이다.
void EditorMergeReadFailed(ObjectHandle object, ErrorCode error) noexcept {
    if (EditorMergeGone(error)) {
        return;
    }

    Log::Warning(
        LogTerrainEditor,
        "Terrain merge could not read edited object {Slot}:{Generation}; its merge was not "
        "requested: {Error}",
        object.slot, object.generation, ErrorCodeName(error));
}

} // namespace

TerrainEditorMerge::TerrainEditorMerge(World& world, editor::TransactionHistory& history,
                                       TerrainPaintLayerSource& paintLayers) noexcept
    : world_(world), history_(history), paintLayers_(paintLayers) {
}

TerrainEditorMerge::~TerrainEditorMerge() {
    Detach();
}

Result<void> TerrainEditorMerge::Attach() noexcept {
    if (observers_ != nullptr) {
        Log::Error(LogTerrainEditor, "Terrain merge processor is already attached");
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const Guid editLayers = EditorMergeFieldOf<Terrain>(StringView("editLayers"));
    const Guid relativeTransform =
        EditorMergeFieldOf<SceneComponent>(StringView("relativeTransform"));
    if (editLayers == Guid{} || relativeTransform == Guid{}) {
        Log::Error(LogTerrainEditor,
                   "Terrain merge processor could not attach: the generated schema has no "
                   "Terrain editLayers or SceneComponent relativeTransform field");
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    EditObservers* observers = world_.Objects().GetEditObservers();
    if (observers == nullptr) {
        Log::Error(LogTerrainEditor,
                   "Terrain merge processor could not attach: the world has no edit observer "
                   "list");
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    if (auto added = observers->Add(*this); !added) {
        Log::Error(LogTerrainEditor, "Terrain merge processor could not watch world edits: {Error}",
                   ErrorCodeName(added.Error()));
        return added;
    }

    if (auto added = history_.AddListener(*this); !added) {
        observers->Remove(*this);
        Log::Error(LogTerrainEditor,
                   "Terrain merge processor could not watch the transaction history: {Error}",
                   ErrorCodeName(added.Error()));
        return added;
    }

    if (auto added = history_.AddClosingListener(*this); !added) {
        history_.RemoveListener(*this);
        observers->Remove(*this);
        Log::Error(LogTerrainEditor,
                   "Terrain merge processor could not watch transaction closing: {Error}",
                   ErrorCodeName(added.Error()));
        return added;
    }

    editLayersField_ = editLayers;
    relativeTransformField_ = relativeTransform;
    observers_ = observers;
    return Result<void>::Success();
}

void TerrainEditorMerge::Detach() noexcept {
    if (observers_ == nullptr) {
        return;
    }

    history_.RemoveClosingListener(*this);
    history_.RemoveListener(*this);
    observers_->Remove(*this);
    observers_ = nullptr;
}

Result<usize> TerrainEditorMerge::ProcessPending() noexcept {
    if (processing_) {
        Log::Error(LogTerrainEditor,
                   "Terrain merge processing was started again while it was processing");
        return Result<usize>::Failure(ErrorCode::Busy);
    }

    auto* subsystem = world_.GetSubsystem<TerrainWorldSubsystem>();
    if (subsystem == nullptr) {
        newRequests_ = false;
        return Result<usize>::Success(0);
    }

    // 처리가 색인을 바꿀 수 있으므로 GUID를 먼저 모은다.
    Array<Guid> pending(TerrainAllocator());
    for (usize index = 0; index < subsystem->InfoCount(); ++index) {
        const Guid& guid = subsystem->InfoAt(index).TerrainGuid();
        if (!subsystem->HasMergeRequests(guid)) {
            continue;
        }

        if (auto added = pending.TryPushBack(guid); !added) {
            Log::Error(LogTerrainEditor,
                       "Terrain merge processing could not list the terrains to merge: {Error}",
                       ErrorCodeName(added.Error()));
            return Result<usize>::Failure(added.Error());
        }
    }

    // 목록을 만든 뒤에 끈다(못 만들면 표지가 남아 다음 통지가 다시 한다).
    newRequests_ = false;
    processing_ = true;
    usize processed = 0;
    ErrorCode first = ErrorCode::None;
    for (const Guid& guid : pending) {
        auto merged = TerrainWorldMerge::Process(world_, guid, paintLayers_, world_.Access());
        if (merged) {
            ++processed;
        } else if (first == ErrorCode::None) {
            first = merged.Error();
        }
    }

    processing_ = false;
    if (first != ErrorCode::None) {
        return Result<usize>::Failure(first);
    }

    return Result<usize>::Success(processed);
}

void TerrainEditorMerge::OnBeforeEdit(const EditBatch& batch) noexcept {
    (void)batch;
}

void TerrainEditorMerge::OnAfterEdit(const EditBatch& batch) noexcept {
    for (const EditObjectResult& result : batch.results) {
        if (result.changed) {
            ReserveEdited(result.object, batch.items);
        }
    }
}

void TerrainEditorMerge::OnEditCancelled(const EditBatch& batch) noexcept {
    for (const EditObjectResult& result : batch.results) {
        if (result.cancelled) {
            ReserveEdited(result.object, batch.items);
        }
    }
}

void TerrainEditorMerge::OnUndoApplied(const EditBatch& batch) noexcept {
    for (usize index = 0; index < batch.undo.Size(); ++index) {
        // 되쓰지 못한 객체는 값이 그대로다(results는 undo와 같은 순서).
        if (index < batch.results.Size() &&
            batch.results[index].write == EditWriteState::NotWritten) {
            continue;
        }

        ReserveUndone(batch.undo[index]);
    }
}

void TerrainEditorMerge::ReserveEdited(ObjectHandle object, Span<const EditItem> items) noexcept {
    auto kind = EditorMergeClassify(world_, object);
    if (!kind) {
        EditorMergeReadFailed(object, kind.Error());
        return;
    }

    if (kind.Value() == EditorMergeObject::EditLayer) {
        auto outer = world_.Objects().GetOuter(world_.Access(), object);
        if (!outer) {
            EditorMergeReadFailed(object, outer.Error());
            return;
        }

        auto outerKind = EditorMergeClassify(world_, outer.Value());
        if (!outerKind) {
            EditorMergeReadFailed(outer.Value(), outerKind.Error());
            return;
        }

        if (outerKind.Value() == EditorMergeObject::Terrain) {
            ReserveTerrain(outer.Value());
        }

        return;
    }

    if (kind.Value() == EditorMergeObject::Terrain) {
        if (EditorMergeTouches(items, editLayersField_)) {
            ReserveTerrain(object);
        }

        return;
    }

    if (kind.Value() == EditorMergeObject::Scene &&
        EditorMergeTouches(items, relativeTransformField_)) {
        ReserveMovedRoot(object);
    }
}

void TerrainEditorMerge::ReserveUndone(const UndoEvent& undo) noexcept {
    const ObjectHandle object = undo.object;
    auto kind = EditorMergeClassify(world_, object);
    if (!kind) {
        EditorMergeReadFailed(object, kind.Error());
        return;
    }

    switch (kind.Value()) {
    case EditorMergeObject::EditLayer: {
        auto outer = world_.Objects().GetOuter(world_.Access(), object);
        if (!outer) {
            EditorMergeReadFailed(object, outer.Error());
            return;
        }

        auto outerKind = EditorMergeClassify(world_, outer.Value());
        if (!outerKind) {
            EditorMergeReadFailed(outer.Value(), outerKind.Error());
            return;
        }

        if (outerKind.Value() == EditorMergeObject::Terrain) {
            ReserveTerrain(outer.Value());
        }

        return;
    }
    case EditorMergeObject::Terrain:
        ReserveTerrain(object);
        return;
    case EditorMergeObject::Component:
        ReserveComponent(object);
        return;
    case EditorMergeObject::Scene:
        if (EditorMergeUndid(undo.fields, relativeTransformField_)) {
            ReserveMovedRoot(object);
        }

        return;
    case EditorMergeObject::Other:
        return;
    }
}

void TerrainEditorMerge::ReserveMovedRoot(ObjectHandle component) noexcept {
    auto owner = world_.With<SceneComponent>(
        component, [](SceneComponent& value) noexcept { return value.GetOwner(); });
    if (!owner) {
        EditorMergeReadFailed(component, owner.Error());
        return;
    }

    if (owner.Value().IsNull()) {
        return;
    }

    auto ownerKind = EditorMergeClassify(world_, owner.Value());
    if (!ownerKind) {
        EditorMergeReadFailed(owner.Value(), ownerKind.Error());
        return;
    }

    if (ownerKind.Value() != EditorMergeObject::Terrain) {
        return;
    }

    auto root = world_.With<Actor>(owner.Value(),
                                   [](Actor& value) noexcept { return value.RootComponent(); });
    if (!root) {
        EditorMergeReadFailed(owner.Value(), root.Error());
        return;
    }

    if (root.Value() == component) {
        ReserveTerrain(owner.Value());
    }
}

void TerrainEditorMerge::ReserveTerrain(ObjectHandle terrain) noexcept {
    auto guid = world_.With<TerrainProxy>(
        terrain, [](TerrainProxy& proxy) noexcept { return proxy.terrainGuid; });
    if (!guid) {
        EditorMergeReadFailed(terrain, guid.Error());
        return;
    }

    auto* subsystem = world_.GetSubsystem<TerrainWorldSubsystem>();
    if (subsystem == nullptr) {
        Log::Warning(LogTerrainEditor,
                     "Terrain {Terrain} merge was not requested: the world has no terrain index",
                     guid.Value());
        return;
    }

    if (auto requested = subsystem->RequestFullMerge(guid.Value(), EditorMergeAllKinds);
        !requested) {
        Log::Warning(LogTerrainEditor, "Terrain {Terrain} merge could not be requested: {Error}",
                     guid.Value(), ErrorCodeName(requested.Error()));
        return;
    }

    newRequests_ = true;
}

void TerrainEditorMerge::ReserveComponent(ObjectHandle component) noexcept {
    auto owner = world_.With<TerrainComponent>(
        component, [](TerrainComponent& value) noexcept { return value.GetOwner(); });
    if (!owner) {
        EditorMergeReadFailed(component, owner.Error());
        return;
    }

    auto guid = world_.With<TerrainProxy>(
        owner.Value(), [](TerrainProxy& proxy) noexcept { return proxy.terrainGuid; });
    if (!guid) {
        EditorMergeReadFailed(owner.Value(), guid.Error());
        return;
    }

    auto* subsystem = world_.GetSubsystem<TerrainWorldSubsystem>();
    if (subsystem == nullptr) {
        Log::Warning(LogTerrainEditor,
                     "Terrain {Terrain} component merge was not requested: the world has no "
                     "terrain index",
                     guid.Value());
        return;
    }

    if (auto requested = subsystem->RequestMerge(guid.Value(), component, EditorMergeAllKinds);
        !requested) {
        Log::Warning(LogTerrainEditor,
                     "Terrain {Terrain} component merge could not be requested: {Error}",
                     guid.Value(), ErrorCodeName(requested.Error()));
        return;
    }

    newRequests_ = true;
}

bool TerrainEditorMerge::AnyRequests() const noexcept {
    const auto* subsystem = world_.GetSubsystem<TerrainWorldSubsystem>();
    if (subsystem == nullptr) {
        return false;
    }

    for (usize index = 0; index < subsystem->InfoCount(); ++index) {
        if (subsystem->HasMergeRequests(subsystem->InfoAt(index).TerrainGuid())) {
            return true;
        }
    }

    return false;
}

bool TerrainEditorMerge::CanProcessNow(const char* where) const noexcept {
    if (history_.OpenEditCount() > 0) {
        Log::Debug(LogTerrainEditor,
                   "Terrain merge processing {Where} was left for later: an interactive edit is "
                   "open",
                   StringView(where));
        return false;
    }

    if (auto entry = world_.Objects().CheckEditEntry(world_.Access()); !entry) {
        Log::Debug(LogTerrainEditor,
                   "Terrain merge processing {Where} was left for later: edits are refused now: "
                   "{Error}",
                   StringView(where), ErrorCodeName(entry.Error()));
        return false;
    }

    return true;
}

void TerrainEditorMerge::OnTransactionEvent(const editor::TransactionEvent& event) noexcept {
    switch (event.kind) {
    case editor::TransactionEventKind::UndoApplied:
    case editor::TransactionEventKind::RedoApplied:
    case editor::TransactionEventKind::Canceled:
    case editor::TransactionEventKind::Finalized:
        break;
    default:
        return;
    }

    constexpr const char* where = "after an undo, redo, cancel or transaction end";
    if (!newRequests_ || processing_ || !CanProcessNow(where)) {
        return;
    }

    auto scope = history_.BeginUnrecorded();
    if (!scope) {
        Log::Warning(LogTerrainEditor,
                     "Terrain merge processing {Where} was left for later: an unrecorded edit "
                     "scope could not be opened: {Error}",
                     StringView(where), ErrorCodeName(scope.Error()));
        return;
    }

    ProcessAt(where);
}

void TerrainEditorMerge::OnTransactionClosing(editor::TransactionHistory& history,
                                              uint64 id) noexcept {
    (void)history;
    (void)id;
    constexpr const char* where = "at transaction closing";
    if (processing_ || !AnyRequests() || !CanProcessNow(where)) {
        return;
    }

    ProcessAt(where);
}

void TerrainEditorMerge::ProcessAt(const char* where) noexcept {
    if (auto merged = ProcessPending(); !merged) {
        Log::Warning(LogTerrainEditor,
                     "Terrain merge processing {Where} failed; the requests stay for the next "
                     "processing point: {Error}",
                     StringView(where), ErrorCodeName(merged.Error()));
    }
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
