#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "MeshBatchCommands.h"

#include "LevelMeshBatchingEditorLog.h"
#include "MeshBatchJobs.h"
#include "MeshBatchNotice.h"
#include "MeshBatchProgressWindow.h"
#include "MeshBatchPrompts.h"
#include "MeshBatchSummary.h"

#include <AssetDatabase/AssetIndex.h>
#include <AssetDatabase/AssetService.h>
#include <AssetDatabase/EditorPackageSet.h>
#include <AssetDatabase/LogicalPath.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <EditorBackend/AssetEditing/AssetOperationReport.h>
#include <EditorBackend/AssetEditing/EditableContent.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>
#include <EditorBackend/WorldEditing/ComponentActions.h>
#include <EditorBackend/WorldEditing/EditorLevelSession.h>
#include <EditorBackend/WorldEditing/WorldDocument.h>
#include <EditorFramework/Panels/PanelRegistry.h>
#include <EditorFramework/Shell/PathPickerMode.h>
#include <EditorFramework/Shell/ShellAssetBrowsing.h>
#include <EditorFramework/Shell/ShellContentSaving.h>
#include <EditorFramework/Shell/ShellTryoutState.h>
#include <LevelMeshBatching/LevelMeshBatch.h>
#include <Localization/Loc.h>
#include <UiCore/Element.h>
#include <World/World.h>

// 레벨 메시 묶기 메뉴의 동작이다(Docs/Design/RocksStrata 56.3절).
namespace rocks::editor {

namespace {

constexpr TextLiteral PathTitleText =
    Loc("LevelMeshBatchingEditor.Dialog.NewPath", "Create Mesh Batch");
constexpr StringView NewBatchSuffix = "_Batch";
// 레벨이 쓸 수 없는 콘텐츠에 있을 때 새 prefab을 둘 폴더다.
constexpr StringView GameFolder = "/Game";
// 로그에 쓰는 일의 이름이다.
constexpr StringView CreateWork = "create a mesh batch";
constexpr StringView UpdateWork = "update the mesh batches of a level";
constexpr StringView RebuildWork = "rebuild a mesh batch";
constexpr StringView RebuildActorsWork = "rebuild the selected mesh batches";
constexpr StringView UpdateLevelWork = "update the mesh batches of the open level";

// 편집 레벨을 고치는 대상이다. 열린 레벨이 없으면 IsValid가 거짓이다.
ComponentEditTarget EditTargetOf(Allocator& allocator, EditorLevelSession& levels) noexcept {
    ComponentEditTarget target;
    target.allocator = &allocator;
    target.world = levels.GetWorld();
    target.document = levels.Document();
    target.commands = &levels.Commands();
    target.structure = &levels.StructureCommands();
    return target;
}

} // namespace

MeshBatchCommands::MeshBatchCommands(Allocator& allocator, ServicesSource&& services,
                                     EditorNotifications& notifications,
                                     MeshBatchPrompts& prompts) noexcept
    : allocator_(allocator), services_(Move(services)), notifications_(notifications),
      prompts_(prompts), newPath_(allocator) {
}

const PanelServices* MeshBatchCommands::ReadyServices() const noexcept {
    const PanelServices* services = services_.Execute();
    if (services == nullptr || services->assets == nullptr || services->levels == nullptr) {
        return nullptr;
    }

    const bool tryout = services->tryout != nullptr && services->tryout->IsTryoutInProgress();
    return tryout ? nullptr : services;
}

const PanelServices* MeshBatchCommands::ServicesFor(StringView work) const noexcept {
    const PanelServices* services = ReadyServices();
    if (services == nullptr) {
        Log::Warning(LogLevelMeshBatchingEditor,
                     "Cannot {Work} now: the editor is closing or a Tryout has started", work);
    }

    return services;
}

AssetId MeshBatchCommands::LevelToBatch(Span<const AssetId> selected) const noexcept {
    return selected.Size() == 1 && ReadyServices() != nullptr ? selected[0] : AssetId{};
}

AssetId MeshBatchCommands::PrefabToRebuild(Span<const AssetId> selected) const noexcept {
    const PanelServices* services = ReadyServices();
    if (services == nullptr || selected.Size() != 1) {
        return AssetId{};
    }

    const AssetIndex& index = services->assets->Service().Index();
    return FindMeshBatchSource(index, selected[0]).IsNull() ? AssetId{} : selected[0];
}

Result<void> MeshBatchCommands::CollectBatchesOf(const PanelServices& services, AssetId level,
                                                 Array<AssetId>& out) const noexcept {
    return CollectMeshBatchesOf(allocator_, services.assets->Service().Index(), level, out);
}

bool MeshBatchCommands::HasBatchesOf(AssetId level) const noexcept {
    const PanelServices* services = ReadyServices();
    Array<AssetId> batches(allocator_);
    return services != nullptr && CollectBatchesOf(*services, level, batches).IsOk() &&
           !batches.IsEmpty();
}

bool MeshBatchCommands::CollectSelected(const PanelServices& services,
                                        Array<ObjectHandle>& out) const noexcept {
    World* world = services.levels->GetWorld();
    const WorldDocument* document = services.levels->Document();
    if (world == nullptr || document == nullptr) {
        return false;
    }

    for (const ObjectHandle actor : document->Selection().Elements()) {
        if (!IsMeshBatchActor(*world, actor) || !out.TryPushBack(actor)) {
            return false;
        }
    }

    return !out.IsEmpty();
}

bool MeshBatchCommands::HasSelectedActors() const noexcept {
    const PanelServices* services = ReadyServices();
    Array<ObjectHandle> actors(allocator_);
    return services != nullptr && CollectSelected(*services, actors);
}

MeshBatchOffReason MeshBatchCommands::OpenLevelOffReason() const noexcept {
    const PanelServices* services = services_.Execute();
    if (services == nullptr || services->assets == nullptr || services->levels == nullptr ||
        !services->levels->IsOpen()) {
        return MeshBatchOffReason::NoLevel;
    }

    if (ReadyServices() == nullptr) {
        return MeshBatchOffReason::Tryout;
    }

    return services->levels->IsReadOnly() ? MeshBatchOffReason::ReadOnlyLevel
                                          : MeshBatchOffReason::None;
}

bool MeshBatchCommands::IsDirtyOpenLevel(const PanelServices& services, AssetId level) noexcept {
    return !level.IsNull() && services.levels->LevelId() == level && services.levels->IsDirty();
}

bool MeshBatchCommands::HasUnsavedEdits(const PanelServices& services,
                                        Span<const AssetId> prefabs) noexcept {
    const AssetIndex& index = services.assets->Service().Index();
    for (const AssetId& prefab : prefabs) {
        const EditorPackageInfo* open = services.assets->Packages().Find(prefab);
        if ((open != nullptr && open->dirty) ||
            IsDirtyOpenLevel(services, FindMeshBatchSource(index, prefab))) {
            return true;
        }
    }

    return false;
}

void MeshBatchCommands::AfterSaving(const PanelServices& services, bool ask,
                                    Delegate<void()>&& next) noexcept {
    if (ask && services.saving != nullptr) {
        services.saving->ConfirmSaveDirty(Move(next));
        return;
    }

    next.Execute();
}

MeshBatchJobs MeshBatchCommands::MakeJobs(const PanelServices& services,
                                          MeshBatchProgress& progress) const noexcept {
    return MeshBatchJobs(
        allocator_,
        {.assets = services.assets, .settings = services.settings, .progress = &progress});
}

void MeshBatchCommands::ReportFailure(StringView work, ErrorCode error) noexcept {
    Log::Error(LogLevelMeshBatchingEditor, "Could not {Work} ({Error})", work,
               ErrorCodeName(error));
    MeshBatchSummary summary(allocator_);
    summary.AddFailure(StringView(), error);
    ShowMeshBatchNotice(notifications_, allocator_, summary);
}

Result<void> MeshBatchCommands::SuggestPath(const PanelServices& services, AssetId level,
                                            String& folder, String& name) const noexcept {
    auto entry = services.assets->Service().Index().FindById(level);
    if (!entry) {
        return Result<void>::Failure(entry.Error());
    }

    auto source = ParseLogicalPath(allocator_, entry.Value()->path.View());
    if (!source) {
        return Result<void>::Failure(source.Error());
    }

    const ProjectLayout& layout = services.assets->Layout();
    const bool editable = IsEditableContentMount(layout, layout.MountOf(source.Value()));
    Result<void> made = folder.TryAssign(editable ? source.Value().Directory() : GameFolder);
    String candidate(allocator_);
    const StringView parts[] = {folder.View(), "/", source.Value().Name(), NewBatchSuffix};
    for (const StringView part : parts) {
        if (made) {
            made = candidate.TryAppend(part);
        }
    }

    String free(allocator_);
    AssetOperationReport report(allocator_);
    if (made) {
        made = services.assets->FindFreePath(candidate.View(), {}, free, report);
    }

    if (!made) {
        return made;
    }

    auto chosen = ParseLogicalPath(allocator_, free.View());
    return chosen ? name.TryAssign(chosen.Value().Name()) : Result<void>::Failure(chosen.Error());
}

void MeshBatchCommands::CreateFrom(AssetId level, const WeakPtr<ui::Element>& owner) noexcept {
    const PanelServices* services = ServicesFor(CreateWork);
    const SharedPtr<ui::Element> from = owner.Lock();
    if (services == nullptr || !from) {
        return;
    }

    String folder(allocator_);
    String name(allocator_);
    Result<void> asked = SuggestPath(*services, level, folder, name);
    if (asked) {
        MeshBatchCommands* self = this;
        asked = prompts_.AskPath(
            *from,
            {.title = Text(PathTitleText),
             .mode = PathPickerMode::AssetName,
             .defaultFolder = folder.View(),
             .defaultName = name.View()},
            PathDialogCallback::CreateLambda([self, level](StringView path) noexcept {
                const PanelServices* ready = self->ServicesFor(CreateWork);
                if (ready == nullptr) {
                    return;
                }

                if (auto kept = self->newPath_.TryAssign(path); !kept) {
                    self->ReportFailure(CreateWork, kept.Error());
                    return;
                }

                AfterSaving(*ready, IsDirtyOpenLevel(*ready, level),
                            Delegate<void()>::CreateLambda(
                                [self, level]() noexcept { self->CreateNow(level); }));
            }));
    }

    if (!asked) {
        ReportFailure(CreateWork, asked.Error());
    }
}

void MeshBatchCommands::CreateNow(AssetId level) noexcept {
    const PanelServices* services = ServicesFor(CreateWork);
    if (services == nullptr) {
        return;
    }

    MeshBatchSummary summary(allocator_);
    AssetId made;
    {
        MeshBatchProgressWindow progress(1);
        made = MakeJobs(*services, progress).Create(level, newPath_.View(), summary);
    }

    ShowMeshBatchNotice(notifications_, allocator_, summary);
    if (made.IsNull() || services->assetBrowsing == nullptr) {
        return;
    }

    if (auto shown = services->assetBrowsing->ShowAsset(made); !shown) {
        Log::Warning(LogLevelMeshBatchingEditor,
                     "The new mesh batch could not be shown in the Asset Browser ({Error})",
                     ErrorCodeName(shown.Error()));
    }
}

void MeshBatchCommands::UpdateBatchesOf(AssetId level) noexcept {
    const PanelServices* services = ServicesFor(UpdateWork);
    if (services == nullptr) {
        return;
    }

    Array<AssetId> batches(allocator_);
    if (auto found = CollectBatchesOf(*services, level, batches); !found) {
        ReportFailure(UpdateWork, found.Error());
        return;
    }

    MeshBatchCommands* self = this;
    AfterSaving(
        *services, IsDirtyOpenLevel(*services, level) || HasUnsavedEdits(*services, batches.View()),
        Delegate<void()>::CreateLambda([self, level]() noexcept { self->UpdateNow(level); }));
}

void MeshBatchCommands::UpdateNow(AssetId level) noexcept {
    const PanelServices* services = ServicesFor(UpdateWork);
    if (services == nullptr) {
        return;
    }

    // 저장하는 동안 색인이 바뀌었을 수 있어 다시 모은다.
    Array<AssetId> batches(allocator_);
    if (auto found = CollectBatchesOf(*services, level, batches); !found) {
        ReportFailure(UpdateWork, found.Error());
        return;
    }

    MeshBatchSummary summary(allocator_);
    {
        MeshBatchProgressWindow progress(batches.Size());
        MakeJobs(*services, progress).UpdatePrefabs(batches.View(), false, summary);
    }

    ShowMeshBatchNotice(notifications_, allocator_, summary);
}

void MeshBatchCommands::RebuildPrefab(AssetId prefab) noexcept {
    const PanelServices* services = ServicesFor(RebuildWork);
    if (services == nullptr) {
        return;
    }

    const AssetId prefabs[] = {prefab};
    MeshBatchCommands* self = this;
    AfterSaving(
        *services, HasUnsavedEdits(*services, prefabs),
        Delegate<void()>::CreateLambda([self, prefab]() noexcept { self->RebuildNow(prefab); }));
}

void MeshBatchCommands::RebuildNow(AssetId prefab) noexcept {
    const PanelServices* services = ServicesFor(RebuildWork);
    if (services == nullptr) {
        return;
    }

    const AssetId prefabs[] = {prefab};
    MeshBatchSummary summary(allocator_);
    {
        MeshBatchProgressWindow progress(1);
        MakeJobs(*services, progress).UpdatePrefabs(prefabs, true, summary);
    }

    ShowMeshBatchNotice(notifications_, allocator_, summary);
}

void MeshBatchCommands::RebuildSelectedActors() noexcept {
    const PanelServices* services = ServicesFor(RebuildActorsWork);
    Array<ObjectHandle> actors(allocator_);
    if (services == nullptr || !CollectSelected(*services, actors)) {
        return;
    }

    MeshBatchSummary summary(allocator_);
    {
        MeshBatchProgressWindow progress(actors.Size());
        MakeJobs(*services, progress)
            .RebuildActors(EditTargetOf(allocator_, *services->levels), actors.View(), true,
                           summary);
    }

    ShowMeshBatchNotice(notifications_, allocator_, summary);
}

void MeshBatchCommands::UpdateOpenLevel() noexcept {
    const PanelServices* services = ServicesFor(UpdateLevelWork);
    if (services == nullptr || OpenLevelOffReason() != MeshBatchOffReason::None) {
        return;
    }

    Array<AssetId> prefabs(allocator_);
    if (auto found = CollectUsedMeshBatches(allocator_, services->assets->Service().Index(),
                                            services->levels->LevelId(), prefabs);
        !found) {
        ReportFailure(UpdateLevelWork, found.Error());
        return;
    }

    MeshBatchCommands* self = this;
    AfterSaving(*services, HasUnsavedEdits(*services, prefabs.View()),
                Delegate<void()>::CreateLambda([self]() noexcept { self->UpdateOpenLevelNow(); }));
}

void MeshBatchCommands::UpdateOpenLevelNow() noexcept {
    const PanelServices* services = ServicesFor(UpdateLevelWork);
    if (services == nullptr || OpenLevelOffReason() != MeshBatchOffReason::None) {
        return;
    }

    Array<AssetId> prefabs(allocator_);
    Array<ObjectHandle> actors(allocator_);
    Result<void> found = CollectUsedMeshBatches(allocator_, services->assets->Service().Index(),
                                                services->levels->LevelId(), prefabs);
    if (found) {
        found = CollectMeshBatchActors(*services->levels->GetWorld(), actors);
    }

    if (!found) {
        ReportFailure(UpdateLevelWork, found.Error());
        return;
    }

    MeshBatchSummary summary(allocator_);
    {
        MeshBatchProgressWindow progress(prefabs.Size() + actors.Size());
        MeshBatchJobs jobs = MakeJobs(*services, progress);
        jobs.UpdatePrefabs(prefabs.View(), false, summary);
        jobs.RebuildActors(EditTargetOf(allocator_, *services->levels), actors.View(), false,
                           summary);
    }

    ShowMeshBatchNotice(notifications_, allocator_, summary);
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
