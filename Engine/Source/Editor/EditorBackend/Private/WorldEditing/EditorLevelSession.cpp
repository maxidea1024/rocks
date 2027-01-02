#include "PrefabEditService.h"

#include <AssetDatabase/AssetIndex.h>
#include <AssetDatabase/OpenedPackages.h>

#include <Base/Compiler.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Text/StringBuilder.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>
#include <EditorBackend/Documents/AutosaveService.h>
#include <EditorBackend/EditorBackendLog.h>
#include <EditorBackend/WorldEditing/ActorFolders.h>
#include <EditorBackend/WorldEditing/EditorLevelSession.h>
#include <EditorBackend/WorldEditing/EditorWorldServices.h>
#include <Prefab/PrefabSpawn.h>
#include <Prefab/PrefabSubsystem.h>
#include <PrefabEditor/PrefabEditorSupply.h>

namespace rocks::editor {

namespace {

// 편집 World가 생략한 subsystem 형을 Info 한 줄로 남긴다(진단 — Docs/Design/RocksStrata 40.5절
// 3). 생략이 없으면 아무것도 남기지 않는다.
void LogSkippedEditorSubsystems(Allocator& allocator, const World& world) noexcept {
    const Span<const SkippedSubsystem> skipped = world.SkippedSubsystems();
    if (skipped.Size() == 0) {
        return;
    }

    StringBuilder<512> text(allocator);
    for (usize index = 0; index < skipped.Size(); ++index) {
        const SkippedSubsystem& item = skipped[index];
        const Result<void> appended =
            item.reason == SubsystemSkipReason::MissingDependency
                ? text.TryAppendFormat("{}{} (missing {})", index == 0 ? "" : ", ", item.name,
                                       item.missing)
                : text.TryAppendFormat("{}{} (not wanted)", index == 0 ? "" : ", ", item.name);
        if (!appended) {
            Log::Warning(LogEditorBackend,
                         "The skipped editor World subsystem list could not be written ({Error})",
                         ErrorCodeName(appended.Error()));
            return;
        }
    }

    Log::Info(LogEditorBackend, "The editor World skipped {Count} subsystems: {Subsystems}",
              skipped.Size(), text.View());
}

} // namespace

EditorLevelSession::EditorLevelSession(Allocator& allocator,
                                       const EditorLevelSessionConfig& config) noexcept
    : EditorWorldSource(allocator), allocator_(allocator), config_(config), documents_(allocator),
      commands_(allocator, documents_), structure_(allocator, documents_),
      subsystemTypes_(allocator), skippedTypes_(allocator), listeners_(allocator) {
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

namespace {

// 문서 저장 전 hook이 편집 World 서비스 목록을 부른다(40.17절 1).
void NotifyServicesSaving(void* context, World& world, AssetId level, bool copy) noexcept {
    (void)world;
    static_cast<EditorWorldServices*>(context)->NotifySaving(level, copy);
}

} // namespace

Result<void> EditorLevelSession::Open(AssetId id, AssetDiagnostic* failure) noexcept {
    CheckNotInWorldEndHook("Open");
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
    OpenedPackages opening(allocator_, set);
    if (auto begun = opening.Begin(); !begun) {
        return begun;
    }

    auto fail = [&](Result<void> error) noexcept {
        if (document_ != nullptr) {
            if (autosave_ != nullptr) {
                autosave_->RemoveParticipant(document_->Autosave());
            }

            documents_.Unregister(*document_);
        }

        document_.Reset();
        prefabEdits_.Reset();
        ReleaseWorld();
        subsystemTypes_.Clear();
        opening.Close("a level that failed to open");
        return error;
    };

    // 모듈 subsystem 형을 모은다(STD219 — 각 형의 shouldCreate가 편집 World를 고른다).
    subsystemTypes_.Clear();
    if (config_.subsystemCatalog != nullptr) {
        if (auto collected = config_.subsystemCatalog->Collect(subsystemTypes_); !collected) {
            return fail(Move(collected));
        }
    } else if (!catalogMissingReported_) {
        catalogMissingReported_ = true;
        Log::Info(LogEditorBackend,
                  "The editor World opens without module subsystems: there is no subsystem "
                  "catalog");
    }

    WorldDesc desc;
    desc.name = EditorLevelWorldName;
    desc.kind = WorldKind::Editor;
    desc.context = config_.worldContext;
    desc.timeStep = config_.timeStep;
    desc.objects.names = config_.names;
    desc.tags = config_.tags;
    desc.subsystems = subsystemTypes_.View();
    desc.settings = config_.settings;
    desc.outerSubsystems = config_.outerSubsystems;
    desc.gcScheduler = config_.scheduler;
    desc.worldSettingsType = config_.worldSettingsType;
    auto madeWorld = UniquePtr<World>::TryMake(allocator_, allocator_, *config_.types, desc);
    if (!madeWorld) {
        return fail(Result<void>::Failure(madeWorld.Error()));
    }

    world_ = Move(madeWorld.Value());
    if (auto initialized = world_->Initialize(); !initialized) {
        return fail(Move(initialized));
    }

    LogSkippedEditorSubsystems(allocator_, *world_);
    if (auto supplied = SupplyPrefabs(set); !supplied) {
        return fail(Move(supplied));
    }

    auto opened = OpenLevel(allocator_, set, *world_, id, failure, true, &skippedTypes_);
    if (!opened) {
        return fail(Result<void>::Failure(opened.Error()));
    }

    auto madeDocument = UniquePtr<WorldDocument>::TryMake(allocator_, allocator_, *world_);
    if (!madeDocument) {
        return fail(Result<void>::Failure(madeDocument.Error()));
    }

    document_ = Move(madeDocument.Value());
    // 문서 저장·자동 저장 사본 직전에 World 서비스를 부른다(40.17절 1).
    if (config_.worldServices != nullptr) {
        document_->SetSaveHook({&NotifyServicesSaving, config_.worldServices});
    }

    if (auto tracked = document_->TrackLevels(set); !tracked) {
        return fail(Move(tracked));
    }

    if (auto started = document_->Start(); !started) {
        return fail(Move(started));
    }

    if (auto started = StartPrefabEditing(); !started) {
        return fail(Move(started));
    }

    // 값 편집은 레벨이 저장하지 못하는 것만, 구조 편집은 모두 막는다(Docs/Design/Prefab/
    // 38-Pf10Stages.ko.md 16.45.17절 "막기(E8)"). prefab 서비스가 없으면 값 편집도 모두 막는다.
    document_->SetPlacedPrefabsLocked(true);
    if (auto registered = documents_.Register(*document_); !registered) {
        return fail(Result<void>::Failure(registered.Error()));
    }

    if (autosave_ != nullptr) {
        if (auto added = autosave_->AddParticipant(document_->Autosave()); !added) {
            return fail(Move(added));
        }
    }

    // 편집 World 서비스를 시작한다(40.16절 4 — 실패하면 목록이 시작한 것을 이미 끝냈다).
    if (config_.worldServices != nullptr) {
        if (auto started =
                config_.worldServices->StartWorld(*world_, document_->History(), *config_.assets);
            !started) {
            return fail(Move(started));
        }
    }

    opening.Keep();
    levelId_ = id;
    openResult_ = opened.Value();
    navigationSavedOutdated_ = false;
    if (openResult_.readOnly) {
        Log::Warning(LogEditorBackend,
                     "The level was opened read-only ({Skipped} skipped objects, {Records} reset "
                     "subobjects, {Dropped} dropped entries, {Failed} failed actors, {Placements} "
                     "failed placements)",
                     openResult_.skippedObjects, openResult_.skippedRecords,
                     openResult_.droppedEntries, openResult_.failedActors,
                     openResult_.failedPlacements);
    }

#if ROCKS_WITH_EDITOR_DATA
    // 폴더 표시용 검사라 실패해도 레벨은 연다.
    if (auto checked = ActorFolders::WarnBrokenFolders(allocator_, *world_, Level()); !checked) {
        Log::Warning(LogEditorBackend,
                     "The actor folders of the level could not be checked ({Error})",
                     ErrorCodeName(checked.Error()));
    }
#endif

    ++generation_;
    Notify();
    return Result<void>::Success();
}

void EditorLevelSession::FinishScriptReload() noexcept {
    auto* prefabs = world_ ? world_->GetSubsystem<PrefabSubsystem>() : nullptr;
    if (prefabs != nullptr && prefabs->Prefabs() != nullptr) {
        (void)prefabs->Prefabs()->RefreshVanishedInstances();
    }
}

Result<void> EditorLevelSession::SupplyPrefabs(EditorPackageSet& packages) noexcept {
    // subsystem 목록이 없는 세션에는 없다. 그때 배치는 펼치지 않고 OpenLevel이 Warning을 남긴다.
    auto* prefabs = world_->GetSubsystem<PrefabSubsystem>();
    if (prefabs == nullptr) {
        return Result<void>::Success();
    }

    auto supply = UniquePtr<PrefabEditorSupply>::TryMake(allocator_, allocator_, packages);
    if (!supply) {
        return Result<void>::Failure(supply.Error());
    }

    return prefabs->UseSupply(Move(supply.Value()));
}

Result<void> EditorLevelSession::StartPrefabEditing() noexcept {
    auto* prefabs = world_->GetSubsystem<PrefabSubsystem>();
    if (prefabs == nullptr) {
        return Result<void>::Success();
    }

    auto made =
        PrefabEditService::Create(allocator_, *prefabs, *document_, config_.assets->Packages());
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    prefabEdits_ = Move(made.Value());
    return Result<void>::Success();
}

Span<const PlacedPrefabIssue> EditorLevelSession::PlacedPrefabIssues() const noexcept {
    return prefabEdits_ ? prefabEdits_->Issues() : Span<const PlacedPrefabIssue>();
}

Span<const PlacedPrefabIssue> EditorLevelSession::PrefabRebaseIssues() const noexcept {
    return prefabEdits_ ? prefabEdits_->Rebase().Issues() : Span<const PlacedPrefabIssue>();
}

void EditorLevelSession::QueuePrefabRebase() noexcept {
    if (prefabEdits_) {
        prefabEdits_->Rebase().Queue();
    }
}

void EditorLevelSession::SetPrefabRebasePaused(bool paused) noexcept {
    if (prefabEdits_) {
        prefabEdits_->Rebase().SetPaused(paused);
    }
}

bool EditorLevelSession::HasPendingWorldFrame() const noexcept {
    return world_ &&
           (world_->HasPendingFrameUpdates() || (prefabEdits_ && prefabEdits_->Rebase().IsReady()));
}

Result<void> EditorLevelSession::Close(bool discard) noexcept {
    CheckNotInWorldEndHook("Close");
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

    auto saved = document_->SaveLevel(levelId_, scope.Value().Lock(), failure);
    if (saved) {
        ForgetAutosaved(levelId_);
        const SavedLevelNavigation navigation = saved.Value().navigation;
        navigationSavedOutdated_ = navigation == SavedLevelNavigation::Outdated;
        navigationCurrentSaves_ += navigation == SavedLevelNavigation::Current ? 1u : 0u;
    }

    return saved;
}

bool EditorLevelSession::NoteNavigationRebuilt() noexcept {
    if (IsOpen() && !IsReadOnly()) {
        TransactionHistory& history = document_->History();
        if (!history.CheckIdle()) {
            return false;
        }

        const ObjectHandle level = openResult_.level;
        history.MarkPackages(Span<const ObjectHandle>(&level, 1));
        history.NoteUnrecorded();
    }

    navigationSavedOutdated_ = false;
    return true;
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

void EditorLevelSession::UpdateWorldFrame(double realDeltaSeconds) noexcept {
    if (!world_) {
        return;
    }

    // World의 갱신 앞이라 새 객체의 편집 효과와 시스템 상태가 이 프레임에 나간다.
    if (prefabEdits_) {
        prefabEdits_->Rebase().Tick(IsReadOnly());
    }

    auto updated = world_->UpdateEditorFrame(realDeltaSeconds);
    const ErrorCode error = updated ? ErrorCode::None : updated.Error();
    if (error != ErrorCode::None && error != lastWorldFrameError_) {
        Log::Error(LogEditorBackend,
                   "The editor World could not run its frame updates ({Error}); edits and loaded "
                   "assets do not reach the viewport until it succeeds",
                   ErrorCodeName(error));
    }

    lastWorldFrameError_ = error;
    if (document_) {
        document_->SyncActorList();
    }
}

bool EditorLevelSession::IsDirty() const noexcept {
    if (!IsOpen() || !config_.assets->IsOpen()) {
        return false;
    }

    const EditorPackageInfo* info = config_.assets->Packages().Find(levelId_);
    return info != nullptr && info->dirty;
}

bool EditorLevelSession::CanRemoveSkippedObjects() const noexcept {
    if (!IsOpen() || !openResult_.canRemoveSkipped || !config_.assets->IsOpen()) {
        return false;
    }

    const EditorPackageInfo* info = config_.assets->Packages().Find(levelId_);
    return info != nullptr && !info->writeProtected;
}

Result<void> EditorLevelSession::RemoveSkippedObjects() noexcept {
    if (!IsOpen()) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    if (!CanRemoveSkippedObjects()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    TransactionHistory& history = document_->History();
    if (history.IsOpen()) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    if (auto cleared = config_.assets->Packages().ClearReadOnly(levelId_); !cleared) {
        return cleared;
    }

    openResult_.readOnly = false;
    openResult_.canRemoveSkipped = false;
    // 읽기 전용인 동안 버린 요청이 있을 수 있다.
    QueuePrefabRebase();
    // 기록부를 거쳐 dirty로 둔다. 앞서 한 편집을 되돌려도 파일과 다른 채로 남는다.
    const ObjectHandle level = Level();
    history.MarkPackages(Span<const ObjectHandle>(&level, 1));
    history.NoteUnrecorded();
    Log::Info(LogEditorBackend,
              "The {Objects} objects and {Records} component values the level was opened without "
              "are removed from the file at the next save",
              openResult_.skippedObjects, openResult_.skippedRecords);
    for (usize at = 0; at < listeners_.Size(); ++at) {
        listeners_[at]->OnLevelReadOnlyChanged(*this);
    }

    return Result<void>::Success();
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
    return info != nullptr && (info->readOnly || info->writeProtected);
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
    CheckNotInWorldEndHook("ClosePackage");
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

    auto closed = set.Close(id);
    if (closed) {
        ForgetAutosaved(id);
    }

    return closed;
}

Result<void> EditorLevelSession::SetAutosave(AutosaveService* autosave) noexcept {
    if (autosave == autosave_) {
        return Result<void>::Success();
    }

    if (document_ != nullptr) {
        if (autosave != nullptr) {
            if (auto added = autosave->AddParticipant(document_->Autosave()); !added) {
                return added;
            }
        }

        if (autosave_ != nullptr) {
            autosave_->RemoveParticipant(document_->Autosave());
        }
    }

    autosave_ = autosave;
    return Result<void>::Success();
}

Result<void> EditorLevelSession::Teardown() noexcept {
    // 서비스보다 먼저 알린다 — 편집 모드가 서비스(예: 지형 병합)가 살아 있을 때 끝난다.
    closing_ = true;
    for (usize at = 0; at < listeners_.Size(); ++at) {
        listeners_[at]->OnLevelClosing(*this);
    }

    NotifyWorldReleasing();
    closing_ = false;

    // 서비스는 문서·기록부·World가 살아 있을 때 끝낸다(40.16절 4).
    if (config_.worldServices != nullptr) {
        config_.worldServices->EndWorld();
    }

    if (auto cancelled = commands_.CancelDocumentDrags(document_->Id()); !cancelled) {
        Log::Warning(LogEditorBackend,
                     "Open drags on the closing level could not be cancelled ({Error})",
                     ErrorCodeName(cancelled.Error()));
    }

    if (autosave_ != nullptr) {
        autosave_->RemoveParticipant(document_->Autosave());
    }

    documents_.Unregister(*document_);
    document_.Reset();
    prefabEdits_.Reset();
    ReleaseWorld();
    subsystemTypes_.Clear();
    const AssetId id = levelId_;
    levelId_ = AssetId{};
    openResult_ = LevelOpenResult{};
    navigationSavedOutdated_ = false;
    skippedTypes_.Clear();
    if (!config_.assets->IsOpen()) {
        return Result<void>::Success();
    }

    EditorPackageSet& set = config_.assets->Packages();
    auto closed = set.Find(id) != nullptr ? set.Close(id) : Result<void>::Success();
    if (closed) {
        ForgetAutosaved(id);
    }

    return closed;
}

void EditorLevelSession::ReleaseWorld() noexcept {
    if (world_ == nullptr) {
        return;
    }

    if (auto finished = world_->Shutdown(); !finished) {
        Log::Fatal(LogEditorBackend,
                   "The editor World could not shut down ({Error}); the level session cannot keep "
                   "or retry it",
                   ErrorCodeName(finished.Error()));
    }

    // Log::Fatal은 돌아오지 않는다 — 여기 오면 Shutdown이 끝났다.
    if (config_.worldEnded.ended != nullptr) {
        inWorldEndHook_ = true;
        config_.worldEnded.ended(config_.worldEnded.context, *world_);
        inWorldEndHook_ = false;
    }

    world_.Reset();
}

void EditorLevelSession::CheckNotInWorldEndHook(StringView call) const noexcept {
    if (inWorldEndHook_) {
        Log::Fatal(LogEditorBackend,
                   "EditorLevelSession::{Call} was called from the editor World end hook", call);
    }

    if (closing_) {
        Log::Fatal(LogEditorBackend,
                   "EditorLevelSession::{Call} was called from a level closing notification", call);
    }

    if (config_.worldServices != nullptr && config_.worldServices->IsCalling()) {
        Log::Fatal(LogEditorBackend,
                   "EditorLevelSession::{Call} was called from an editor World service", call);
    }
}

void EditorLevelSession::ForgetAutosaved(AssetId id) noexcept {
    if (autosave_ == nullptr || !autosave_->IsStarted()) {
        return;
    }

    if (auto forgot = autosave_->ForgetPackage(id); !forgot) {
        Log::Warning(LogEditorBackend,
                     "The autosave entry of a saved or closed package could not be removed "
                     "({Error}); the next autosave tick removes it",
                     ErrorCodeName(forgot.Error()));
    }
}

void EditorLevelSession::Notify() noexcept {
    for (usize at = 0; at < listeners_.Size(); ++at) {
        listeners_[at]->OnLevelChanged(*this);
    }

    NotifyWorldChanged();
}

} // namespace rocks::editor
