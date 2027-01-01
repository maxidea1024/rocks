#include "FoliageVolumeSession.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../FoliageEditorLog.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Move.h>
#include <Core/Optional.h>
#include <EditorBackend/Transactions/TransactionHistory.h>
#include <Foliage/Display/FoliageWorldSubsystem.h>
#include <Foliage/FoliageAllocator.h>
#include <Foliage/FoliageSpawner.generated.h>
#include <Foliage/FoliageSpawner.h>
#include <Foliage/Volumes/FoliageVolume.generated.h>
#include <Foliage/Volumes/FoliageVolume.h>
#include <Foliage/Volumes/FoliageVolumeBox.generated.h>
#include <Foliage/Volumes/FoliageVolumeBox.h>
#include <FoliageTools/Spawn/FoliageSpawnVolume.h>
#include <FoliageTools/Spawn/FoliageVolumeRows.h>
#include <Object/ObjectAccessContext.h>
#include <Object/ObjectRegistry.h>
#include <World/World.h>

namespace rocks {

FoliageVolumeSession::Opener::Opener(
    Delegate<Result<FoliageOpenType>(const AssetId&)>&& open) noexcept
    : open_(Move(open)) {
}

Result<FoliageOpenType> FoliageVolumeSession::Opener::Open(const AssetId& type) noexcept {
    return open_.Execute(type);
}

FoliageVolumeSession::FoliageVolumeSession(Parts&& parts) noexcept
    : world_(parts.world), history_(parts.history), canEditLevel_(Move(parts.canEditLevel)),
      gridSize_(Move(parts.gridSize)), opener_(Move(parts.openType)),
      notifier_({.shell = Move(parts.shell),
                 .cancelled = Delegate<void()>::CreateRaw(this, &FoliageVolumeSession::Cancel),
                 .continued = Delegate<void()>::CreateRaw(this, &FoliageVolumeSession::Continue)}),
      spawner_({.world = parts.world,
                .history = parts.history,
                .opener = opener_,
                .watcher = notifier_,
                .canEditLevel = Delegate<bool()>::CreateLambda(
                    [this]() noexcept { return canEditLevel_.Execute(); }),
                .workers = Move(parts.workers)}) {
}

FoliageVolumeSession::~FoliageVolumeSession() {
    Cancel();
}

Result<void> FoliageVolumeSession::Attach() noexcept {
    return spawner_.Attach();
}

FoliageVolumeBlock FoliageVolumeSession::StartBlock() const noexcept {
    if (spawner_.IsRunning()) {
        return FoliageVolumeBlock::Running;
    }

    if (!canEditLevel_.Execute()) {
        return FoliageVolumeBlock::LevelLocked;
    }

    return history_.IsOpen() ? FoliageVolumeBlock::EditOpen : FoliageVolumeBlock::None;
}

FoliageVolumeBlock FoliageVolumeSession::CheckRespawn(ObjectHandle actor) noexcept {
    AssetId spawner;
    const auto read = world_.With<FoliageVolume>(
        actor, [&](const FoliageVolume& volume) noexcept { spawner = volume.spawner.asset; });
    if (!read || world_.IsPendingDestroy(actor)) {
        return FoliageVolumeBlock::NoVolume;
    }

    if (spawner == AssetId{}) {
        return FoliageVolumeBlock::NoSpawner;
    }

    const auto volume = FoliageSpawnVolume::Read(world_, actor);
    if (volume && !volume.Value().box.HasInside()) {
        return FoliageVolumeBlock::NoSpace;
    }

    const auto opened = opener_.Open(spawner);
    if (!opened) {
        // 눌러 보면 까닭을 말한다.
        return FoliageVolumeBlock::None;
    }

    bool hasTypes = true;
    ObjectAccessScope scope(opened.Value().registry->OwnerAccess());
    (void)WithOpenFoliageType<FoliageSpawner>(opened.Value(),
                                              [&](const FoliageSpawner& value) noexcept {
                                                  hasTypes = !value.foliageTypes.IsEmpty();
                                                  return Result<void>::Success();
                                              });
    return hasTypes ? FoliageVolumeBlock::None : FoliageVolumeBlock::NoTypes;
}

FoliageVolumeBlock FoliageVolumeSession::CheckClear(ObjectHandle actor) noexcept {
    const auto read = world_.With<FoliageVolume>(actor, [](const FoliageVolume&) noexcept {});
    if (!read || world_.IsPendingDestroy(actor)) {
        return FoliageVolumeBlock::NoVolume;
    }

    return HasFoliageVolumePlants(world_, actor) ? FoliageVolumeBlock::None
                                                 : FoliageVolumeBlock::NoPlants;
}

FoliageVolumeBlock FoliageVolumeSession::Choose(Span<const ObjectHandle> actors, VolumeCheck check,
                                                Array<ObjectHandle>* out) noexcept {
    if (const FoliageVolumeBlock start = StartBlock(); start != FoliageVolumeBlock::None) {
        return start;
    }

    FoliageVolumeBlock first = FoliageVolumeBlock::NoVolume;
    bool hasAny = false;
    for (const ObjectHandle actor : actors) {
        const FoliageVolumeBlock block = (this->*check)(actor);
        if (block != FoliageVolumeBlock::None) {
            first = first == FoliageVolumeBlock::NoVolume ? block : first;
            continue;
        }

        hasAny = true;
        if (out == nullptr) {
            break;
        }

        if (auto kept = out->TryPushBack(actor); !kept) {
            Log::Warning(LogFoliageEditor, "The foliage volumes could not be listed: {Error}",
                         ErrorCodeName(kept.Error()));
            out->Clear();
            break;
        }
    }

    return hasAny ? FoliageVolumeBlock::None : first;
}

FoliageVolumeBlock FoliageVolumeSession::RespawnBlock(Span<const ObjectHandle> actors) noexcept {
    return Choose(actors, &FoliageVolumeSession::CheckRespawn, nullptr);
}

FoliageVolumeBlock FoliageVolumeSession::ClearBlock(Span<const ObjectHandle> actors) noexcept {
    return Choose(actors, &FoliageVolumeSession::CheckClear, nullptr);
}

void FoliageVolumeSession::Respawn(Span<const ObjectHandle> actors) noexcept {
    Array<ObjectHandle> chosen(FoliageAllocator());
    (void)Choose(actors, &FoliageVolumeSession::CheckRespawn, &chosen);
    if (!chosen.IsEmpty()) {
        spawner_.Respawn(chosen.View(), gridSize_.Execute());
    }
}

void FoliageVolumeSession::Clear(Span<const ObjectHandle> actors) noexcept {
    Array<ObjectHandle> chosen(FoliageAllocator());
    (void)Choose(actors, &FoliageVolumeSession::CheckClear, &chosen);
    if (!chosen.IsEmpty()) {
        spawner_.Clear(chosen.View());
    }
}

void FoliageVolumeSession::Cancel() noexcept {
    spawner_.Cancel();
}

void FoliageVolumeSession::Continue() noexcept {
    spawner_.Continue();
}

void FoliageVolumeSession::Tick() noexcept {
    spawner_.Tick();
    UpdateTiles();
}

void FoliageVolumeSession::UpdateTiles() noexcept {
    const auto* const foliage = world_.GetSubsystem<FoliageWorldSubsystem>();
    if (foliage == nullptr) {
        return;
    }

    for (const ObjectHandle volume : foliage->Volumes()) {
        ObjectHandle box;
        AssetId spawner;
        bool isShown = false;
        (void)world_.With<FoliageVolume>(volume, [&](const FoliageVolume& value) noexcept {
            box = value.BoxHandle();
            spawner = value.spawner.asset;
            isShown = value.showDebugTiles;
        });
        const float tileSize = isShown && spawner != AssetId{} ? TileSizeOf(spawner) : 0.0f;
        (void)world_.With<FoliageVolumeBox>(
            box, [tileSize](FoliageVolumeBox& value) noexcept { value.ShowTiles(tileSize); });
    }
}

float FoliageVolumeSession::TileSizeOf(const AssetId& spawner) noexcept {
    const auto opened = opener_.Open(spawner);
    if (!opened) {
        return 0.0f;
    }

    float tileSize = 0.0f;
    ObjectAccessScope scope(opened.Value().registry->OwnerAccess());
    (void)WithOpenFoliageType<FoliageSpawner>(
        opened.Value(), [&](const FoliageSpawner& value) noexcept {
            tileSize = value.ValidateValues() ? value.tileSize : 0.0f;
            return Result<void>::Success();
        });
    return tileSize;
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
