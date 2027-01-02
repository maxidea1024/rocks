#include "FoliageVolumeCommands.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../FoliageEditorWorldService.h"
#include "../Mode/FoliageEditCommands.h"
#include "FoliageSpawnText.h"
#include "FoliageVolumeSession.h"

#include <Core/Delegate.h>
#include <Core/Error.h>
#include <Core/Move.h>
#include <EditorFramework/Commands/EditorCommands.h>
#include <EditorFramework/Shell/ShellExtensions.h>
#include <Foliage/FoliageAllocator.h>
#include <UiFramework/Application/Commands.h>

namespace rocks {

FoliageVolumeCommands::~FoliageVolumeCommands() noexcept {
    Release();
}

Result<void> FoliageVolumeCommands::Register(editor::ShellExtensions& extensions,
                                             editor::EditorCommands& commands,
                                             const ui::CommandSet& set,
                                             FoliageEditorWorldService& service,
                                             ModuleLease lease) noexcept {
    if (list_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    auto list = SharedPtr<ui::CommandList>::TryMake(FoliageAllocator(), FoliageAllocator(), set,
                                                    commands.Bindings());
    if (!list) {
        return Result<void>::Failure(list.Error());
    }

    FoliageEditorWorldService* const owner = &service;
    auto mapped = list.Value()->Map(
        FoliageResimulateCommand,
        {.execute = Delegate<void()>::CreateLambda([owner]() noexcept {
             if (FoliageVolumeSession* const volumes = owner->Volumes(); volumes != nullptr) {
                 volumes->Respawn(owner->SelectedActors());
             }
         }),
         .canExecute = Delegate<bool()>::CreateLambda([owner]() noexcept {
             FoliageVolumeSession* const volumes = owner->Volumes();
             return volumes != nullptr &&
                    volumes->RespawnBlock(owner->SelectedActors()) == FoliageVolumeBlock::None;
         }),
         .describe = Delegate<Text()>::CreateLambda([owner]() noexcept {
             // 할 수 있으면 비어 명령의 설명이 보인다.
             FoliageVolumeSession* const volumes = owner->Volumes();
             return FoliageVolumeBlockText(volumes != nullptr
                                               ? volumes->RespawnBlock(owner->SelectedActors())
                                               : FoliageVolumeBlock::LevelLocked);
         })});
    if (mapped) {
        mapped = list.Value()->Map(
            FoliageClearVolumesCommand,
            {.execute = Delegate<void()>::CreateLambda([owner]() noexcept {
                 if (FoliageVolumeSession* const volumes = owner->Volumes(); volumes != nullptr) {
                     volumes->Clear(owner->SelectedActors());
                 }
             }),
             .canExecute = Delegate<bool()>::CreateLambda([owner]() noexcept {
                 FoliageVolumeSession* const volumes = owner->Volumes();
                 return volumes != nullptr &&
                        volumes->ClearBlock(owner->SelectedActors()) == FoliageVolumeBlock::None;
             }),
             .describe = Delegate<Text()>::CreateLambda([owner]() noexcept {
                 FoliageVolumeSession* const volumes = owner->Volumes();
                 return FoliageVolumeBlockText(volumes != nullptr
                                                   ? volumes->ClearBlock(owner->SelectedActors())
                                                   : FoliageVolumeBlock::LevelLocked);
             })});
    }

    if (!mapped) {
        return mapped;
    }

    auto token = extensions.RegisterWindowCommands(list.Value(), Move(lease));
    if (!token) {
        return Result<void>::Failure(token.Error());
    }

    list_ = Move(list.Value());
    token_ = Move(token.Value());
    return Result<void>::Success();
}

void FoliageVolumeCommands::Release() noexcept {
    token_.Reset();
    list_.Reset();
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
