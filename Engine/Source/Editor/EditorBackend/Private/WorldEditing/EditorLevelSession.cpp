#include <AssetDatabase/AssetIndex.h>
#include <Core/Diagnostics/Log.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>
#include <EditorBackend/EditorBackendLog.h>
#include <EditorBackend/WorldEditing/EditorLevelSession.h>

namespace rocks::editor {

EditorLevelSession::EditorLevelSession(Allocator& allocator,
                                       const EditorLevelSessionConfig& config) noexcept
    : allocator_(allocator), config_(config), documents_(allocator),
      commands_(allocator, documents_), structure_(allocator, documents_), listeners_(allocator) {
}

EditorLevelSession::~EditorLevelSession() {
    if (!IsOpen()) {
        return;
    }

    if (IsDirty()) {
        Log::Warning(LogEditorBackend,
                     "The edit level session is ending with unsaved changes; they are discarded");
    }

    (void)Teardown();
}

Result<void> EditorLevelSession::Open(AssetId id, AssetDiagnostic* failure) noexcept {
    if (config_.assets == nullptr || config_.types == nullptr || !config_.assets->IsOpen()) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    if (IsOpen()) {
        if (levelId_ == id) {
            return Result<void>::Success();
        }

        if (auto closed = Close(false); !closed) {
            return closed;
        }
    }

    // 이 호출 전에 열린 패키지다(실패하면 이 호출이 연 것 — 레벨과 의존 — 을 닫는다).
    EditorPackageSet& set = config_.assets->Packages();
    Array<AssetId> before(allocator_);
    if (auto reserved = before.TryReserve(set.Count()); !reserved) {
        return reserved;
    }

    for (usize at = 0; at < set.Count(); ++at) {
        (void)before.TryPushBack(set.At(at).id);
    }

    auto fail = [&](Result<void> error) noexcept {
        if (document_ != nullptr) {
            documents_.Unregister(*document_);
        }

        document_.Reset();
        world_.Reset();
        if (auto closed = set.CloseOpened(before.View()); !closed) {
            Log::Warning(LogEditorBackend,
                         "Packages opened for a failed level open could not be closed ({Error})",
                         ErrorCodeName(closed.Error()));
        }

        return error;
    };

    WorldDesc desc;
    desc.name = EditorLevelWorldName;
    desc.kind = WorldKind::Editor;
    desc.context = config_.worldContext;
    desc.timeStep = config_.timeStep;
    auto madeWorld = UniquePtr<World>::TryMake(allocator_, allocator_, *config_.types, desc);
    if (!madeWorld) {
        return fail(Result<void>::Failure(madeWorld.Error()));
    }

    world_ = Move(madeWorld.Value());
    if (auto initialized = world_->Initialize(); !initialized) {
        return fail(Move(initialized));
    }

    auto opened = OpenLevel(allocator_, set, *world_, id, failure);
    if (!opened) {
        return fail(Result<void>::Failure(opened.Error()));
    }

    auto madeDocument = UniquePtr<WorldDocument>::TryMake(allocator_, allocator_, *world_);
    if (!madeDocument) {
        return fail(Result<void>::Failure(madeDocument.Error()));
    }

    document_ = Move(madeDocument.Value());
    if (auto tracked = document_->TrackLevels(set); !tracked) {
        return fail(Move(tracked));
    }

    if (auto started = document_->Start(); !started) {
        return fail(Move(started));
    }

    if (auto registered = documents_.Register(*document_); !registered) {
        return fail(Result<void>::Failure(registered.Error()));
    }

    levelId_ = id;
    openResult_ = opened.Value();
    if (openResult_.readOnly) {
        Log::Warning(LogEditorBackend,
                     "The level was opened read-only ({Skipped} skipped objects, {Dropped} dropped "
                     "entries, {Failed} failed actors, {Placements} failed placements)",
                     openResult_.skippedObjects, openResult_.droppedEntries,
                     openResult_.failedActors, openResult_.failedPlacements);
    }

    ++generation_;
    Notify();
    return Result<void>::Success();
}

Result<void> EditorLevelSession::Close(bool discard) noexcept {
    if (!IsOpen()) {
        return Result<void>::Success();
    }

    if (IsDirty() && !discard) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    if (auto closed = Teardown(); !closed) {
        Log::Warning(LogEditorBackend,
                     "The closed level package could not be closed in the package set ({Error}); "
                     "it stays open",
                     ErrorCodeName(closed.Error()));
    }

    ++generation_;
    Notify();
    return Result<void>::Success();
}

Result<LevelSaveResult> EditorLevelSession::Save(AssetDiagnostic* failure) noexcept {
    if (!IsOpen() || !config_.assets->IsOpen()) {
        return Result<LevelSaveResult>::Failure(ErrorCode::NotReady);
    }

    auto scope = config_.assets->BeginWrite();
    if (!scope) {
        return Result<LevelSaveResult>::Failure(scope.Error());
    }

    return document_->SaveLevel(levelId_, scope.Value().Lock(), failure);
}

bool EditorLevelSession::LevelPath(String& out) const noexcept {
    out.Clear();
    if (!IsOpen() || !config_.assets->IsOpen()) {
        return false;
    }

    if (auto entry = config_.assets->Service().Index().FindById(levelId_); entry) {
        return static_cast<bool>(out.TryAssign(entry.Value()->path.View()));
    }

    // 저장하지 않은 새 패키지는 색인에 없고 집합이 첫 저장 경로를 쥔다.
    const EditorPackageInfo* info = config_.assets->Packages().Find(levelId_);
    if (info == nullptr || info->logicalPath.IsEmpty()) {
        return false;
    }

    return static_cast<bool>(out.TryAssign(info->logicalPath.View()));
}

bool EditorLevelSession::IsDirty() const noexcept {
    if (!IsOpen() || !config_.assets->IsOpen()) {
        return false;
    }

    const EditorPackageInfo* info = config_.assets->Packages().Find(levelId_);
    return info != nullptr && info->dirty;
}

bool EditorLevelSession::IsReadOnly() const noexcept {
    if (!IsOpen()) {
        return false;
    }

    if (openResult_.readOnly) {
        return true;
    }

    const EditorPackageInfo* info =
        config_.assets->IsOpen() ? config_.assets->Packages().Find(levelId_) : nullptr;
    return info != nullptr && info->readOnly;
}

Result<void> EditorLevelSession::AddListener(EditorLevelSessionListener& listener) noexcept {
    for (EditorLevelSessionListener* existing : listeners_) {
        if (existing == &listener) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    }

    return listeners_.TryPushBack(&listener);
}

void EditorLevelSession::RemoveListener(EditorLevelSessionListener& listener) noexcept {
    for (usize at = 0; at < listeners_.Size(); ++at) {
        if (listeners_[at] == &listener) {
            (void)listeners_.TryRemoveAt(at);
            return;
        }
    }
}

Result<void> EditorLevelSession::ClosePackage(AssetId id, bool discard) noexcept {
    if (IsOpen() && id == levelId_) {
        if (IsDirty() && !discard) {
            return Result<void>::Failure(ErrorCode::Busy);
        }

        auto closed = Teardown();
        ++generation_;
        Notify();
        return closed;
    }

    EditorPackageSet& set = config_.assets->Packages();
    const EditorPackageInfo* info = set.Find(id);
    if (info == nullptr) {
        return Result<void>::Success();
    }

    if (info->dirty && !discard) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    return set.Close(id);
}

Result<void> EditorLevelSession::Teardown() noexcept {
    if (auto cancelled = commands_.CancelDocumentDrags(document_->Id()); !cancelled) {
        Log::Warning(LogEditorBackend,
                     "Open drags on the closing level could not be cancelled ({Error})",
                     ErrorCodeName(cancelled.Error()));
    }

    documents_.Unregister(*document_);
    document_.Reset();
    world_.Reset();
    const AssetId id = levelId_;
    levelId_ = AssetId{};
    openResult_ = LevelOpenResult{};
    if (!config_.assets->IsOpen()) {
        return Result<void>::Success();
    }

    EditorPackageSet& set = config_.assets->Packages();
    if (set.Find(id) == nullptr) {
        return Result<void>::Success();
    }

    return set.Close(id);
}

void EditorLevelSession::Notify() noexcept {
    for (usize at = 0; at < listeners_.Size(); ++at) {
        listeners_[at]->OnLevelChanged(*this);
    }
}

} // namespace rocks::editor
