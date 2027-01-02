#include <EditorBackend/WorldEditing/WorldDocument.h>

#include "ChildActorEdits.h"
#include "PlacedPrefabValues.h"

#include <Core/Diagnostics/Log.h>
#include <EditorBackend/EditorBackendLog.h>
#include <EditorBackend/WorldEditing/ActorListing.h>
#include <EditorBackend/WorldEditing/PlacedPrefab.h>
#include <Meta/TypeSchema.h>
#include <World/Actor.generated.h>
#include <World/Component.generated.h>

namespace rocks::editor {

// 기반은 아직 만들지 않은 editing_의 참조만 둔다(Start 전에는 쓰지 않는다).
WorldDocument::WorldDocument(Allocator& allocator, World& world, TransactionLimits limits) noexcept
    : EditDocument(allocator, editing_), allocator_(allocator), world_(world),
      editing_(allocator, world.Objects(), world.Access(), limits) {
}

WorldDocument::~WorldDocument() {
    // editing_이 기반 소멸자보다 먼저 사라진다 — 구독·추적기를 여기서 뗀다.
    Stop();
    if (levels_ != nullptr) {
        editing_.History().SetPackageTracker(nullptr);
    }
}

Result<void> WorldDocument::TrackLevels(EditorPackageSet& set) noexcept {
    // 기록이 빈 때 건다(TransactionHistory::SetPackageTracker 계약 — 시작 전).
    if (editing_.IsStarted() || levels_ != nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    levels_ = &set;
    editing_.History().SetPackageTracker(this);
    return Result<void>::Success();
}

Result<LevelSaveResult> WorldDocument::SaveLevel(AssetId level, const AssetDatabaseLock& lock,
                                                 AssetDiagnostic* failure) noexcept {
    using Out = LevelSaveResult;
    if (levels_ == nullptr) {
        return Result<Out>::Failure(ErrorCode::NotReady);
    }

    if (saving_ || !editing_.History().CheckIdle() || OpenDrags() != 0 || !world_.IsSettled()) {
        return Result<Out>::Failure(ErrorCode::Busy);
    }

    ObjectHandle handle;
    if (!FindLevel(level, handle)) {
        return Result<Out>::Failure(ErrorCode::NotFound);
    }

    if (auto ready = RunSaveHook(level, false); !ready) {
        return Result<Out>::Failure(ready.Error());
    }

    return rocks::SaveLevel(allocator_, *levels_, lock, world_, handle, level, failure);
}

bool WorldDocument::AutosaveBlocked() noexcept {
    if (!editing_.IsStarted()) {
        return false;
    }

    return !editing_.History().CheckIdle() || OpenDrags() != 0 || !world_.IsSettled();
}

bool WorldDocument::OwnsLevel(AssetId id) const noexcept {
    ObjectHandle level;
    return levels_ != nullptr && FindLevel(id, level);
}

Result<void> WorldDocument::WriteLevelCopy(AssetId id, StringView path,
                                           AssetDiagnostic* failure) noexcept {
    if (saving_) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    ObjectHandle level;
    if (levels_ == nullptr || !FindLevel(id, level)) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    if (auto ready = RunSaveHook(id, true); !ready) {
        return ready;
    }

    auto copied = SaveLevelCopy(allocator_, *levels_, world_, level, id, path, failure);
    return copied ? Result<void>::Success() : Result<void>::Failure(copied.Error());
}

Result<void> WorldDocument::RunSaveHook(AssetId level, bool copy) noexcept {
    if (saveHook_.saving == nullptr) {
        return Result<void>::Success();
    }

    // hook이 남긴 것만 잡도록 hook 전 상태와 견준다(40장 40.17절 1, 개정 36 — CheckIdle은 열린
    // 편집·배타 상호작용을 보지 않는다).
    TransactionHistory& history = editing_.History();
    const bool idleBefore = history.CheckIdle().IsOk();
    const usize editsBefore = history.OpenEditCount();
    const usize dragsBefore = OpenDrags();
    const bool exclusiveBefore = history.ExclusiveInteractionOpen();
    saving_ = true;
    saveHook_.saving(saveHook_.context, world_, level, copy);
    saving_ = false;
    // hook이 남긴 열린 기록·편집·drag·배타 상호작용은 저장한 내용과 어긋난다(계약 위반).
    const bool leftOpen = (idleBefore && !history.CheckIdle()) ||
                          history.OpenEditCount() > editsBefore || OpenDrags() > dragsBefore ||
                          (history.ExclusiveInteractionOpen() && !exclusiveBefore);
    if (leftOpen) {
        Log::Fatal(LogEditorBackend,
                   "A pre-save hook left the edit history busy, an edit or a drag open, or an "
                   "exclusive interaction raised");
    }

    if (!world_.IsSettled()) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    return Result<void>::Success();
}

bool WorldDocument::FindLevel(AssetId id, ObjectHandle& level) const noexcept {
    if (id.IsNull()) {
        return false;
    }

    bool found = false;
    world_.ForEachLevel([&](ObjectHandle candidate) noexcept {
        auto asset = world_.GetLevelAsset(candidate);
        if (!found && asset && asset.Value() == id) {
            level = candidate;
            found = true;
        }
    });
    return found;
}

bool WorldDocument::PackageOf(ObjectHandle object, AssetId& package) const noexcept {
    ObjectHandle current = object;
    while (!current.IsNull()) {
        if (world_.HasLevel(current)) {
            auto asset = world_.GetLevelAsset(current);
            if (!asset || asset.Value().IsNull()) {
                return false;
            }

            package = asset.Value();
            return true;
        }

        if (world_.HasActor(current)) {
            auto owner = world_.GetActorLevel(current);
            if (!owner) {
                return false;
            }

            current = owner.Value();
            continue;
        }

        auto outer = world_.Objects().GetOuter(world_.Access(), current);
        if (!outer) {
            return false;
        }

        current = outer.Value();
    }

    return false;
}

bool WorldDocument::State(AssetId package, PackageDirtyState& state) const noexcept {
    const EditorPackageInfo* info = levels_->Find(package);
    if (info == nullptr) {
        return false;
    }

    state.dirty = info->dirty;
    state.unsaved = info->unsaved;
    state.saves = info->saves;
    state.readOnly = info->readOnly || info->writeProtected;
    return true;
}

void WorldDocument::SetDirty(AssetId package, bool dirty) noexcept {
    // 닫힌 패키지는 무시한다(추적기 계약 — 집합이 NotFound를 돌려준다).
    (void)levels_->SetDirty(package, dirty);
}

Result<void> WorldDocument::Start() noexcept {
    // 앞선 Start가 문서 구독에서 실패했으면 editing_은 이미 시작했다 — 다시 부를 수 있게 건너뛴다.
    if (!editing_.IsStarted()) {
        if (auto started = editing_.Start(); !started) {
            return started;
        }
    }

    return EditDocument::Start();
}

bool WorldDocument::Contains(ObjectHandle object) const noexcept {
    if (object.IsNull()) {
        return false;
    }

    // 다른 Registry의 handle은 조회가 거부한다(handle이 Registry 번호를 담는다).
    auto state = world_.Objects().InspectLifecycle(world_.Access(), object);
    if (!state || state.Value() != ObjectLifecycle::Alive) {
        return false;
    }

    if (world_.HasActor(object)) {
        auto actor = world_.GetActorState(object);
        return actor && actor.Value() != ActorState::PendingDestroy;
    }

    auto component = world_.GetComponentState(object);
    if (component) {
        return component.Value() != ComponentState::PendingDestroy;
    }

    // Actor·Component가 아닌 World Registry 객체(하위 객체)다.
    return true;
}

void WorldDocument::SyncActorList() noexcept {
    const uint64 revision = world_.OutlinerListRevision();
    if (revision == seenListRevision_) {
        return;
    }

    seenListRevision_ = revision;
    (void)Selection().PruneUnselectable();
    NotifyActorListChanged();
}

bool WorldDocument::IsSelectable(ObjectHandle object) const noexcept {
    // 판정 오류는 고르지 않는다(41장 41.5절 1 — "보임"으로 바꾸지 않는다).
    auto listed = IsListedInEditor(world_, object);
    if (!listed) {
        Log::Warning(LogEditorBackend,
                     "The selection could not check whether an object belongs to a listed actor "
                     "({Error})",
                     ErrorCodeName(listed.Error()));
        return false;
    }

    return listed.Value();
}

void WorldDocument::SetPlacedPrefabsLocked(bool locked) noexcept {
    placedPrefabsLocked_ = locked;
    editing_.Observers().SetGuard(locked ? this : nullptr);
}

CommandIssue WorldDocument::TargetIssue(ObjectHandle object) const noexcept {
    // 구조 편집의 나머지 거부는 명령과 기록 함수가 한다(PlacedPrefabStructure.h).
    return placedPrefabsLocked_ && IsPlacedPrefabObject(world_, object) && !AsksPlacedValues(object)
               ? CommandIssue::PlacedPrefab
               : CommandIssue::None;
}

bool WorldDocument::AsksPlacedValues(ObjectHandle object) const noexcept {
    return placedPrefabsLocked_ && placedValues_ != nullptr &&
           IsPlacedPrefabObject(world_, object) && placedValues_->CanEdit(object);
}

CommandIssue WorldDocument::FieldIssue(ObjectHandle object, const EditQuery& query) const noexcept {
    // 자식 Actor는 저장하지 않아 고친 값이 다시 열 때 말없이 사라진다. 붙이기처럼 부모 컴포넌트로
    // 돌리는 구조 편집이 있어 TargetIssue는 거부하지 않는다.
    if (placedPrefabsLocked_ && !detail::ChildMountOf(world_, object).IsNull()) {
        return CommandIssue::ChildActor;
    }

    return AsksPlacedValues(object) ? placedValues_->FieldIssue(object, query)
                                    : TargetIssue(object);
}

CommandIssue WorldDocument::ValueIssue(ObjectHandle object,
                                       const FieldValue& value) const noexcept {
    return AsksPlacedValues(object) ? placedValues_->ValueIssue(object, value) : CommandIssue::None;
}

Result<bool> WorldDocument::FindDefaultDifferences(ObjectHandle object,
                                                   Span<const PropertyPath> paths,
                                                   Span<bool> differs) noexcept {
    return placedValues_ != nullptr ? placedValues_->FindDifferences(object, paths, differs)
                                    : Result<bool>::Success(false);
}

Result<EditOutcome> WorldDocument::RevertToDefault(Span<const ObjectHandle> targets,
                                                   PropertyPath path, Allocator& scratch,
                                                   EditOrigin origin) noexcept {
    using Out = Result<EditOutcome>;
    Array<ObjectHandle> placed(scratch);
    Array<ObjectHandle> plain(scratch);
    for (const ObjectHandle target : targets) {
        const bool prefab = placedValues_ != nullptr && placedValues_->HasPrefabDefaults(target);
        if (auto pushed = (prefab ? placed : plain).TryPushBack(target); !pushed) {
            return Out::Failure(pushed.Error());
        }
    }

    if (placed.IsEmpty()) {
        return EditDocument::RevertToDefault(targets, path, scratch, origin);
    }

    auto reverted = placedValues_->Revert(placed.View(), path, origin);
    if (!reverted || plain.IsEmpty()) {
        return reverted;
    }

    auto rest = EditDocument::RevertToDefault(plain.View(), path, scratch, origin);
    if (!rest) {
        return rest;
    }

    EditOutcome total = reverted.Value();
    total.written += rest.Value().written;
    total.unchanged += rest.Value().unchanged;
    total.failed += rest.Value().failed;
    total.partial += rest.Value().partial;
    total.firstError =
        total.firstError != ErrorCode::None ? total.firstError : rest.Value().firstError;
    return Out::Success(total);
}

bool WorldDocument::AllowsEdit(ObjectHandle object, const EditQuery& query) const noexcept {
    return FieldIssue(object, query) == CommandIssue::None;
}

bool WorldDocument::ChecksResult(ObjectHandle object, Span<const EditItem> items) const noexcept {
    return AsksPlacedValues(object) && placedValues_->ChecksResult(object, items);
}

bool WorldDocument::AcceptsResult(ObjectHandle object, Span<const EditItem> items) const noexcept {
    if (!AsksPlacedValues(object) || placedValues_->AcceptsResult(object, items)) {
        return true;
    }

    resultIssue_ = CommandIssue::PlacedPrefabReference;
    return false;
}

CommandIssue WorldDocument::TakeResultIssue() noexcept {
    const CommandIssue issue = resultIssue_;
    resultIssue_ = CommandIssue::None;
    return issue;
}

Result<void> WorldDocument::CheckSelectionEntry() const noexcept {
    return world_.CheckSettle();
}

Result<Guid> WorldDocument::InheritedTextId(ObjectHandle target, PropertyPath path) const noexcept {
    if (inheritedTextHook_.query == nullptr) {
        return Result<Guid>::Success(Guid{});
    }

    return inheritedTextHook_.query(inheritedTextHook_.context, world_, target, path);
}

namespace {

// schema가 선언한 표시 이름 필드 id다(경로 이름은 도구 이름이고 없으면 C++ 이름이다 —
// StructuralEdits와 같다). 없으면 계약 위반이다(필드 이름이 바뀜) — 상한 검사가 꺼지므로 크게
// 알리고 빈 id다.
Guid FindLabelField(const TypeSchema& schema, StringView fieldName) noexcept {
    for (const FieldSchema& field : schema.fields) {
        const Span<const char> name = field.toolName.IsEmpty() ? field.name : field.toolName;
        if (StringView(name.Data(), name.Size()) == fieldName) {
            return field.id;
        }
    }

    Log::Error(LogEditorBackend,
               "The {Type} schema has no field named {Name}; long labels are not rejected",
               StringView(schema.toolName.Data(), schema.toolName.Size()), fieldName);
    return Guid{};
}

} // namespace

Result<void> WorldDocument::CheckEdit(Span<const ObjectHandle> targets, PropertyPath path,
                                      const FieldValue& value) const noexcept {
    (void)targets;
    if (path.steps.Size() != 1 || value.kind != ValueKind::Utf8String ||
        value.string.ByteCount() <= Actor::MaxLabelBytes) {
        return Result<void>::Success();
    }

    // Actor와 Component의 label 상한은 같다.
    static_assert(Actor::MaxLabelBytes == Component::MaxLabelBytes);

    // 필드 id는 등록 표에 고정이라 한 번 찾는다.
    static const Guid actorLabel =
        FindLabelField(GeneratedType<Actor>::Schema(), Actor::LabelFieldName);
    static const Guid componentLabel =
        FindLabelField(GeneratedType<Component>::Schema(), Component::LabelFieldName);
    const Guid& field = path.steps[0].fieldId;
    if (field != Guid{} && (field == actorLabel || field == componentLabel)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    return Result<void>::Success();
}

EditScope WorldDocument::TargetScope(ObjectHandle object) const noexcept {
    (void)object;
    return EditScope::Instance;
}

} // namespace rocks::editor
