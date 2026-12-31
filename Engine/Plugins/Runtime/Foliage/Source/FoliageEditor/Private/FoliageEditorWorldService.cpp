#include "FoliageEditorWorldService.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "FoliageEditorLog.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Move.h>
#include <EditorBackend/WorldEditing/EditorWorldService.h>
#include <EditorBackend/WorldEditing/EditorWorldServices.h>
#include <Foliage/Display/FoliageWorldSubsystem.h>
#include <World/World.h>

namespace rocks {

Result<editor::EditorWorldServiceToken>
FoliageEditorWorldService::Register(editor::EditorWorldServices& services,
                                    ModuleLease lease) noexcept {
    // Add가 열린 World에 바로 Started를 부를 수 있다.
    typeSource_.Emplace(services);
    return services.Add({.name = ServiceName,
                         .started = &FoliageEditorWorldService::Started,
                         .ended = &FoliageEditorWorldService::Ended,
                         .packagesChanged = &FoliageEditorWorldService::PackagesChanged,
                         .context = this,
                         .lease = Move(lease)});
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

    return worlds_.TryPushBack(FoliageEditorWorld{&world, &history, Move(selection.Value())});
}

void FoliageEditorWorldService::Close(const World& world) noexcept {
    for (usize index = 0; index < worlds_.Size(); ++index) {
        if (worlds_[index].world == &world) {
            (void)worlds_.TryRemoveAt(index);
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

void FoliageEditorWorldService::PackagesChanged(void*, World& world,
                                                Span<const AssetId> packages) noexcept {
    if (auto* const foliage = world.GetSubsystem<FoliageWorldSubsystem>(); foliage != nullptr) {
        foliage->TypesChanged(packages);
    }
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
