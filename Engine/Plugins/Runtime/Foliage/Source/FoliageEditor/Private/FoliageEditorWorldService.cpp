#include "FoliageEditorWorldService.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "FoliageEditorLog.h"
#include "Tools/FoliagePackageTypeOpener.h"
#include "Types/FoliagePieceUpdate.h"

#include <AssetDatabase/EditorPackageSet.h>
#include <Config/ConfigContext.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Move.h>
#include <EditorBackend/AssetEditing/AssetEditing.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>
#include <EditorBackend/WorldEditing/EditorLevelSession.h>
#include <EditorBackend/WorldEditing/EditorWorldService.h>
#include <EditorBackend/WorldEditing/EditorWorldServices.h>
#include <EditorBackend/WorldEditing/WorldDocument.h>
#include <EditorFramework/Panels/PanelRegistry.h>
#include <EditorViewport/Modes/EditorModeManager.h>
#include <Foliage/Display/FoliageWorldSubsystem.h>
#include <Foliage/FoliageSettings.generated.h>
#include <Foliage/FoliageSettings.h>
#include <World/World.h>

namespace rocks {

Result<editor::EditorWorldServiceToken>
FoliageEditorWorldService::Register(editor::EditorWorldServices& services,
                                    ModuleLease lease) noexcept {
    services_ = &services;
    // Add가 열린 World에 바로 Started를 부를 수 있다.
    typeSource_.Emplace(services);
    return services.Add({.name = ServiceName,
                         .started = &FoliageEditorWorldService::Started,
                         .ended = &FoliageEditorWorldService::Ended,
                         .packagesChanged = &FoliageEditorWorldService::PackagesChanged,
                         .tick = &FoliageEditorWorldService::Tick,
                         .suspended = &FoliageEditorWorldService::Suspended,
                         .context = this,
                         .lease = Move(lease)});
}

bool FoliageEditorWorldService::CanEditLevel() const noexcept {
    return CanWriteLevel() && modes_->CanEdit();
}

bool FoliageEditorWorldService::CanWriteLevel() const noexcept {
    const editor::PanelServices* const shell = Shell();
    return shell != nullptr && shell->levels != nullptr && shell->levels->IsOpen() &&
           !shell->levels->IsReadOnly();
}

const editor::PanelServices* FoliageEditorWorldService::Shell() const noexcept {
    return modes_ != nullptr ? modes_->Services() : nullptr;
}

const FoliageSettings* FoliageEditorWorldService::ProjectSettings() const noexcept {
    const editor::PanelServices* const shell = Shell();
    return shell == nullptr || shell->settings == nullptr
               ? nullptr
               : static_cast<const FoliageSettings*>(
                     shell->settings->FindSettings(GeneratedType<FoliageSettings>::Id()));
}

int32 FoliageEditorWorldService::GridSize() const noexcept {
    const FoliageSettings* const project = ProjectSettings();
    return project != nullptr ? project->gridSize : FoliageSettings::DefaultGridSize;
}

bool FoliageEditorWorldService::FollowsTerrain() const noexcept {
    const FoliageSettings* const project = ProjectSettings();
    return project != nullptr ? project->followTerrain : FoliageSettings{}.followTerrain;
}

Result<FoliageOpenType> FoliageEditorWorldService::OpenType(const AssetId& type) noexcept {
    EditorPackageSet* const packages = services_ != nullptr ? services_->AssetPackages() : nullptr;
    if (packages == nullptr) {
        return Result<FoliageOpenType>::Failure(ErrorCode::NotReady);
    }

    return FoliagePackageTypeOpener(*packages).Open(type);
}

void FoliageEditorWorldService::SetPackagesListener(
    Delegate<void(Span<const AssetId>)>&& listener) noexcept {
    packagesListener_ = Move(listener);
}

Result<void> FoliageEditorWorldService::Open(World& world,
                                             editor::TransactionHistory& history) noexcept {
    if (Find(world) != nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto selection = SharedPtr<FoliageSelectionState>::TryMake(FoliageAllocator());
    if (!selection) {
        return Result<void>::Failure(selection.Error());
    }

    FoliageFollowHooks hooks;
    hooks.canWrite = Delegate<bool()>::CreateRaw(this, &FoliageEditorWorldService::CanWriteLevel);
    hooks.followsTerrain =
        Delegate<bool()>::CreateRaw(this, &FoliageEditorWorldService::FollowsTerrain);
    hooks.openType = Delegate<Result<FoliageOpenType>(const AssetId&)>::CreateRaw(
        this, &FoliageEditorWorldService::OpenType);
    auto follower = UniquePtr<FoliageBaseFollower>::TryMake(FoliageAllocator(), world, history,
                                                            selection.Value(), Move(hooks));
    if (!follower) {
        return Result<void>::Failure(follower.Error());
    }

    if (auto attached = follower.Value()->Attach(); !attached) {
        return attached;
    }

    auto volumes = UniquePtr<FoliageVolumeSession>::TryMake(
        FoliageAllocator(),
        FoliageVolumeSession::Parts{
            .world = world,
            .history = history,
            .openType = Delegate<Result<FoliageOpenType>(const AssetId&)>::CreateRaw(
                this, &FoliageEditorWorldService::OpenType),
            .canEditLevel =
                Delegate<bool()>::CreateRaw(this, &FoliageEditorWorldService::CanEditLevel),
            .shell = Delegate<const editor::PanelServices*()>::CreateRaw(
                this, &FoliageEditorWorldService::Shell),
            .workers =
                Delegate<WorkerScheduler*()>::CreateRaw(&spawnWorker_, &FoliageSpawnWorker::Start),
            .gridSize = Delegate<int32()>::CreateRaw(this, &FoliageEditorWorldService::GridSize)});
    if (!volumes) {
        return Result<void>::Failure(volumes.Error());
    }

    if (auto attached = volumes.Value()->Attach(); !attached) {
        return attached;
    }

    auto opened = worlds_.TryPushBack(FoliageEditorWorld{.world = &world,
                                                         .history = &history,
                                                         .selection = Move(selection.Value()),
                                                         .bases = Move(follower.Value()),
                                                         .volumes = Move(volumes.Value())});
    isSuspended_ = false;
    pieces_.Reset();
    return opened;
}

void FoliageEditorWorldService::Close(const World& world) noexcept {
    for (usize index = 0; index < worlds_.Size(); ++index) {
        if (worlds_[index].world == &world) {
            (void)worlds_.TryRemoveAt(index);
            pieces_.Reset();
            return;
        }
    }
}

const FoliageEditorWorld* FoliageEditorWorldService::Find(const World& world) const noexcept {
    for (const FoliageEditorWorld& each : worlds_) {
        if (each.world == &world) {
            return &each;
        }
    }

    return nullptr;
}

FoliageEditorWorld* FoliageEditorWorldService::FindMutable(const World& world) noexcept {
    return const_cast<FoliageEditorWorld*>(Find(world));
}

FoliageVolumeSession* FoliageEditorWorldService::Volumes() noexcept {
    return worlds_.IsEmpty() || isSuspended_ ? nullptr : worlds_[0].volumes.Get();
}

Span<const ObjectHandle> FoliageEditorWorldService::SelectedActors() const noexcept {
    const editor::PanelServices* const shell = Shell();
    const editor::WorldDocument* const document =
        shell != nullptr && shell->levels != nullptr ? shell->levels->Document() : nullptr;
    return document != nullptr ? document->Selection().Elements() : Span<const ObjectHandle>();
}

editor::TransactionHistory* FoliageEditorWorldService::AssetHistory() const noexcept {
    const editor::PanelServices* const shell = Shell();
    editor::AssetEditing* const assets =
        shell != nullptr && shell->assets != nullptr ? shell->assets->ReimportEditing() : nullptr;
    return assets != nullptr ? &assets->History() : nullptr;
}

bool FoliageEditorWorldService::CanUpdatePieces() const noexcept {
    return !worlds_.IsEmpty() && !isSuspended_ && services_->AssetPackages() != nullptr &&
           AssetHistory() != nullptr;
}

Result<usize> FoliageEditorWorldService::UpdatePieces(Span<const AssetId> types) noexcept {
    using Out = Result<usize>;
    if (!CanUpdatePieces()) {
        return Out::Failure(ErrorCode::NotReady);
    }

    EditorPackageSet& packages = *services_->AssetPackages();
    FoliagePackageTypeOpener opener(packages);
    Array<FoliageOpenType> sources(FoliageAllocator());
    for (const AssetId& type : types) {
        const auto source = opener.Open(type);
        if (!source) {
            return Out::Failure(source.Error());
        }

        if (auto kept = sources.TryPushBack(source.Value()); !kept) {
            return Out::Failure(kept.Error());
        }
    }

    return UpdateFoliagePieces(*worlds_[0].world, packages, *AssetHistory(),
                               static_cast<const Array<FoliageOpenType>&>(sources).View());
}

Result<void> FoliageEditorWorldService::Started(void* context, World& world,
                                                editor::TransactionHistory& history) noexcept {
    auto& service = *static_cast<FoliageEditorWorldService*>(context);
    auto opened = service.Open(world, history);
    if (!opened) {
        Log::Error(LogFoliageEditor, "Foliage editing could not start for a level: {Error}",
                   ErrorCodeName(opened.Error()));
        return opened;
    }

    if (auto* const foliage = world.GetSubsystem<FoliageWorldSubsystem>(); foliage != nullptr) {
        foliage->SetTypeSource(&*service.typeSource_);
    }

    return opened;
}

void FoliageEditorWorldService::Ended(void* context, World& world) noexcept {
    if (auto* const foliage = world.GetSubsystem<FoliageWorldSubsystem>(); foliage != nullptr) {
        foliage->SetTypeSource(nullptr);
    }

    static_cast<FoliageEditorWorldService*>(context)->Close(world);
}

void FoliageEditorWorldService::PackagesChanged(void* context, World& world,
                                                Span<const AssetId> packages) noexcept {
    auto& service = *static_cast<FoliageEditorWorldService*>(context);
    if (auto* const foliage = world.GetSubsystem<FoliageWorldSubsystem>(); foliage != nullptr) {
        foliage->TypesChanged(packages);
    }

    if (FoliageEditorWorld* const state = service.FindMutable(world); state != nullptr) {
        // Tryout 동안에는 Tick이 돌지 않는다. 레벨을 고칠 수 있는지는 고친 그때의 것이다.
        state->updates.Note(packages, {.cause = service.services_->ChangeCause(),
                                       .packages = service.services_->AssetPackages(),
                                       .isLevelEditable = service.CanEditLevel()});
    }

    service.pieces_.Note(packages);
    (void)service.packagesListener_.ExecuteIfBound(packages);
}

void FoliageEditorWorldService::Tick(void* context, World& world) noexcept {
    auto& service = *static_cast<FoliageEditorWorldService*>(context);
    FoliageEditorWorld* const state = service.FindMutable(world);
    if (state == nullptr) {
        return;
    }

    if (service.isSuspended_) {
        // 단추를 다시 켠다.
        service.isSuspended_ = false;
        service.pieces_.Reset();
    }

    state->bases->Tick();
    state->volumes->Tick();
    editor::TransactionHistory* const assetHistory = service.AssetHistory();
    state->updates.Run({.world = world,
                        .levelHistory = *state->history,
                        .isLevelEditable = service.CanEditLevel(),
                        .packages = service.services_->AssetPackages(),
                        .assetHistory = assetHistory});
    if (service.worlds_[0].world == &world) {
        // 고친 타입의 메시는 위에서 이미 맞췄다.
        service.pieces_.Run({.world = world,
                             .packages = service.services_->AssetPackages(),
                             .assetHistory = assetHistory,
                             .scripts = FoliageScriptProgram::Of(world)});
    }
}

void FoliageEditorWorldService::Suspended(void* context, World& world) noexcept {
    auto& service = *static_cast<FoliageEditorWorldService*>(context);
    if (FoliageEditorWorld* const state = service.FindMutable(world); state != nullptr) {
        state->volumes->Cancel();
    }

    // Tryout 동안에는 견주지 못한다. 낡은 경고를 남기지 않고 단추를 끈다.
    service.isSuspended_ = true;
    service.pieces_.Reset();
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
