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
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <EditorBackend/AssetEditing/EditableContent.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>
#include <EditorBackend/AssetEditing/SiblingAssetPath.h>
#include <EditorBackend/WorldEditing/ComponentActions.h>
#include <EditorBackend/WorldEditing/EditorLevelSession.h>
#include <EditorBackend/WorldEditing/WorldDocument.h>
#include <EditorFramework/Panels/PanelRegistry.h>
#include <EditorFramework/Shell/PathPickerMode.h>
#include <EditorFramework/Shell/ShellAssetBrowsing.h>
#include <EditorFramework/Shell/ShellContentSaving.h>
#include <EditorFramework/Shell/ShellTryoutState.h>
#include <LevelAssets/LevelMeshBatchActor.generated.h>
#include <LevelAssets/LevelMeshBatchActor.h>
#include <LevelMeshBatching/LevelMeshBatch.h>
#include <Localization/Loc.h>
#include <UiCore/Element.h>
#include <World/World.h>

// 레벨 메시 묶기 메뉴의 동작이다(Docs/Design/RocksStrata 58.3절).
namespace rocks::editor {

namespace {

constexpr TextLiteral PathTitleText =
    Loc("LevelMeshBatchingEditor.Dialog.NewPath", "Create Mesh Batch");
constexpr StringView NewBatchSuffix = "_Batch";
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

// asset이 쓸 수 있는 콘텐츠에 있는지다(색인에 없으면 거짓).
bool IsWritableAsset(EditorAssetSession& assets, AssetId asset) noexcept {
    auto entry = assets.Service().Index().FindById(asset);
    return entry && IsEditableContentMount(assets.Layout(), entry.Value()->mount);
}

// 엔진 콘텐츠의 묶음은 에디터가 고치지 않는다.
void KeepWritable(EditorAssetSession& assets, Array<AssetId>& prefabs) noexcept {
    for (usize index = prefabs.Size(); index-- > 0;) {
        if (!IsWritableAsset(assets, prefabs[index])) {
            (void)prefabs.TryRemoveAt(index);
        }
    }
}

// 열려 있고 저장하지 않은 편집이 있는지다. 열린 레벨의 편집은 저장할 때까지 World에만 있다.
bool IsDirtyAsset(const PanelServices& services, AssetId asset) noexcept {
    const EditorPackageInfo* open = services.assets->Packages().Find(asset);
    return (open != nullptr && open->dirty) ||
           (services.levels->IsOpen() && services.levels->LevelId() == asset &&
            services.levels->IsDirty());
}

} // namespace

MeshBatchCommands::MeshBatchCommands(Allocator& allocator, ServicesSource&& services,
                                     EditorNotifications& notifications,
                                     MeshBatchPrompts& prompts) noexcept
    : allocator_(allocator), services_(Move(services)), notifications_(notifications),
      prompts_(prompts) {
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
    const bool canRebuild = !FindMeshBatchSource(index, selected[0]).IsNull() &&
                            IsWritableAsset(*services->assets, selected[0]);
    return canRebuild ? selected[0] : AssetId{};
}

Result<void> MeshBatchCommands::CollectBatchesOf(const PanelServices& services, AssetId level,
                                                 Array<AssetId>& out) const noexcept {
    auto found = CollectMeshBatchesOf(allocator_, services.assets->Service().Index(), level, out);
    KeepWritable(*services.assets, out);
    return found;
}

Result<void> MeshBatchCommands::CollectOpenLevelPrefabs(const PanelServices& services,
                                                        Array<AssetId>& out) const noexcept {
    auto found = CollectUsedMeshBatches(allocator_, services.assets->Service().Index(),
                                        services.levels->LevelId(), out);
    KeepWritable(*services.assets, out);
    return found;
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

bool MeshBatchCommands::HasUnsavedEdits(const PanelServices& services,
                                        Span<const AssetId> roots) const noexcept {
    const AssetIndex& index = services.assets->Service().Index();
    Array<AssetId> inputs(allocator_);
    for (const AssetId& root : roots) {
        if (!CollectMeshBatchInputs(allocator_, index, root, inputs)) {
            return true;
        }

        for (const AssetId& input : inputs) {
            if (IsDirtyAsset(services, input)) {
                return true;
            }
        }
    }

    return false;
}

Result<void> MeshBatchCommands::AddSourcesOf(const PanelServices& services,
                                             Span<const ObjectHandle> actors,
                                             Array<AssetId>& out) noexcept {
    for (const ObjectHandle actor : actors) {
        AssetId source;
        (void)services.levels->GetWorld()->With<LevelMeshBatchActor>(
            actor,
            [&source](LevelMeshBatchActor& value) noexcept { source = value.sourceLevel.asset; });
        if (source.IsNull() || out.Contains(source)) {
            continue;
        }

        if (auto added = out.TryPushBack(source); !added) {
            return added;
        }
    }

    return Result<void>::Success();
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

void MeshBatchCommands::CreateFrom(AssetId level, const WeakPtr<ui::Element>& owner) noexcept {
    const PanelServices* services = ServicesFor(CreateWork);
    if (services == nullptr) {
        return;
    }

    const SharedPtr<ui::Element> from = owner.Lock();
    if (!from) {
        Log::Warning(LogLevelMeshBatchingEditor,
                     "Cannot {Work} now: the view that opened the menu is closed", CreateWork);
        return;
    }

    String folder(allocator_);
    String name(allocator_);
    Result<void> asked =
        SuggestSiblingAssetPath(*services->assets, level, {.suffix = NewBatchSuffix}, folder, name);
    if (asked) {
        const WeakPtr<MeshBatchCommands> weak = WeakFromThis();
        asked = prompts_.AskPath(
            *from,
            {.title = Text(PathTitleText),
             .mode = PathPickerMode::AssetName,
             .defaultFolder = folder.View(),
             .defaultName = name.View()},
            PathDialogCallback::CreateLambda([weak, level](StringView path) noexcept {
                if (const auto self = weak.Lock()) {
                    self->OnPathChosen(level, path);
                }
            }));
    }

    if (!asked) {
        ReportFailure(CreateWork, asked.Error());
    }
}

void MeshBatchCommands::OnPathChosen(AssetId level, StringView path) noexcept {
    const PanelServices* services = ServicesFor(CreateWork);
    if (services == nullptr) {
        return;
    }

    // 저장 물음의 답은 path가 사라진 뒤에 온다.
    String kept(allocator_);
    if (auto copied = kept.TryAssign(path); !copied) {
        ReportFailure(CreateWork, copied.Error());
        return;
    }

    const WeakPtr<MeshBatchCommands> weak = WeakFromThis();
    auto next = Delegate<void()>::TryCreateLambda(allocator_,
                                                  [weak, level, chosen = Move(kept)]() noexcept {
                                                      if (const auto self = weak.Lock()) {
                                                          self->CreateNow(level, chosen.View());
                                                      }
                                                  });
    if (!next) {
        ReportFailure(CreateWork, next.Error());
        return;
    }

    const AssetId roots[] = {level};
    AfterSaving(*services, HasUnsavedEdits(*services, roots), Move(next.Value()));
}

void MeshBatchCommands::CreateNow(AssetId level, StringView path) noexcept {
    const PanelServices* services = ServicesFor(CreateWork);
    if (services == nullptr) {
        return;
    }

    MeshBatchSummary summary(allocator_);
    AssetId made;
    {
        MeshBatchProgressWindow progress(1);
        made = MakeJobs(*services, progress).Create(level, path, summary);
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

    const WeakPtr<MeshBatchCommands> weak = WeakFromThis();
    AfterSaving(*services, HasUnsavedEdits(*services, batches.View()),
                Delegate<void()>::CreateLambda([weak, level]() noexcept {
                    if (const auto self = weak.Lock()) {
                        self->UpdateNow(level);
                    }
                }));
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
    const WeakPtr<MeshBatchCommands> weak = WeakFromThis();
    AfterSaving(*services, HasUnsavedEdits(*services, prefabs),
                Delegate<void()>::CreateLambda([weak, prefab]() noexcept {
                    if (const auto self = weak.Lock()) {
                        self->RebuildNow(prefab);
                    }
                }));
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

    Array<AssetId> sources(allocator_);
    if (auto found = AddSourcesOf(*services, actors.View(), sources); !found) {
        ReportFailure(RebuildActorsWork, found.Error());
        return;
    }

    const WeakPtr<MeshBatchCommands> weak = WeakFromThis();
    AfterSaving(*services, HasUnsavedEdits(*services, sources.View()),
                Delegate<void()>::CreateLambda([weak]() noexcept {
                    if (const auto self = weak.Lock()) {
                        self->RebuildSelectedActorsNow();
                    }
                }));
}

void MeshBatchCommands::RebuildSelectedActorsNow() noexcept {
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

    // 저장을 물을 것은 쓰는 prefab과 놓인 묶음 Actor의 원본이다.
    Array<AssetId> roots(allocator_);
    Array<ObjectHandle> actors(allocator_);
    Result<void> found = CollectOpenLevelPrefabs(*services, roots);
    if (found) {
        found = CollectMeshBatchActors(*services->levels->GetWorld(), actors);
    }

    if (found) {
        found = AddSourcesOf(*services, actors.View(), roots);
    }

    if (!found) {
        ReportFailure(UpdateLevelWork, found.Error());
        return;
    }

    const WeakPtr<MeshBatchCommands> weak = WeakFromThis();
    AfterSaving(*services, HasUnsavedEdits(*services, roots.View()),
                Delegate<void()>::CreateLambda([weak]() noexcept {
                    if (const auto self = weak.Lock()) {
                        self->UpdateOpenLevelNow();
                    }
                }));
}

void MeshBatchCommands::UpdateOpenLevelNow() noexcept {
    const PanelServices* services = ServicesFor(UpdateLevelWork);
    if (services == nullptr || OpenLevelOffReason() != MeshBatchOffReason::None) {
        return;
    }

    Array<AssetId> prefabs(allocator_);
    Array<ObjectHandle> actors(allocator_);
    Result<void> found = CollectOpenLevelPrefabs(*services, prefabs);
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
