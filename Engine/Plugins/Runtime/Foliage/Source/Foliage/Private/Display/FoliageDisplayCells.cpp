// 등록된 칸과 타입 에셋(Docs/Design/Foliage 8.5절).
#include <AssetRuntime/AssetManager.h>
#include <Base/Compiler.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Move.h>
#include <EngineAssets/ComponentAssetLoader.h>
#include <Foliage/Cells/FoliageCellComponent.generated.h>
#include <Foliage/Cells/FoliageCellComponent.h>
#include <Foliage/Display/FoliageDisplayActor.generated.h>
#include <Foliage/Display/FoliageDisplayActor.h>
#include <Foliage/FoliageType.generated.h>
#include <World/SceneComponent.generated.h>
#include <World/World.h>

#include "../FoliageLog.h"
#include "FoliageWorldSubsystemState.h"

namespace rocks {

namespace {

bool IsSameFoliagePlace(const Transform& left, const Transform& right) noexcept {
    return left.translation == right.translation && left.rotation == right.rotation &&
           left.scale == right.scale;
}

} // namespace

FoliageDisplayCell* FoliageWorldSubsystem::State::Find(ObjectHandle component) const noexcept {
    FoliageDisplayCell* const* found = cellsByComponent.Find(component);
    return found != nullptr ? *found : nullptr;
}

void FoliageWorldSubsystem::State::Register(const FoliageCellComponent& component) noexcept {
    auto made = UniquePtr<FoliageDisplayCell>::TryMake(FoliageAllocator());
    if (made) {
        made.Value()->component = component.Handle();
        FoliageDisplayCell* cell = made.Value().Get();
        Result<void> added = cells.TryPushBack(Move(made.Value()));
        if (added) {
            if (auto indexed = cellsByComponent.Insert(component.Handle(), cell); !indexed) {
                (void)cells.TryPopBack();
                added = Result<void>::Failure(indexed.Error());
            }
        }

        if (added) {
            // 타입을 여기서 바로 요청하면 다음 프레임의 첫머리에 준비된다.
            if (ReadBlocks(component)) {
                SyncBlocks(*cell);
            }

#if ROCKS_WITH_EDITOR_DATA
            cell->actorsRevision = component.ActorsRevision();
            actorLinks.Invalidate();
#endif
            hasPending = true;
            return;
        }
    }

    Log::Error(foliage::LogFoliage,
               "Foliage cell (slot {Slot}) is not shown: there is not enough memory",
               component.Handle().slot);
}

void FoliageWorldSubsystem::State::Unregister(ObjectHandle component) noexcept {
    FoliageDisplayCell* cell = Find(component);
    if (cell == nullptr) {
        return;
    }

    if (auto* loader = world.GetSubsystem<ComponentAssetLoader>()) {
        for (usize block = 0; block < cell->blocks.Size(); ++block) {
            loader->Release(component, static_cast<uint32>(block));
        }
    }

    for (const FoliageDisplayBlock& block : cell->blocks) {
        for (const FoliageDisplayPart& part : block.parts) {
            (void)partsByComponent.Erase(part.component);
        }
    }

    // 적을 메모리가 없으면 Level이 내려갈 때 함께 사라진다.
    if (!cell->actor.IsNull() && !retiredActors.TryPushBack(cell->actor)) {
        Log::Error(foliage::LogFoliage,
                   "The foliage of a removed cell stays visible: there is not enough memory");
    }

#if ROCKS_WITH_EDITOR_DATA
    actorLinks.Invalidate();
#endif
    (void)cellsByComponent.Erase(component);
    for (usize index = 0; index < cells.Size(); ++index) {
        if (cells[index].Get() == cell) {
            (void)cells.TryRemoveAt(index);
            break;
        }
    }
}

void FoliageWorldSubsystem::State::Clear() noexcept {
    // World가 끝나므로 표시 Actor는 World가 지운다. 요청은 loader가 스스로 놓는다.
    partsByComponent.Clear();
    cellsByComponent.Clear();
    cells.Clear();
    retiredActors.Clear();
}

bool FoliageWorldSubsystem::State::ReadBlocks(const FoliageCellComponent& component) noexcept {
    const auto types = component.Types();
    scratchTypes.Clear();
    scratchRevisions.Clear();
    scratchFilled.Clear();
    if (!scratchTypes.TryReserve(types.Size()) || !scratchRevisions.TryReserve(types.Size()) ||
        !scratchFilled.TryReserve(types.Size())) {
        return false;
    }

    for (usize index = 0; index < types.Size(); ++index) {
        const uint32 block = static_cast<uint32>(index);
        (void)scratchTypes.TryPushBack(types[index].asset);
        (void)scratchRevisions.TryPushBack(component.BlockRevision(block));
        (void)scratchFilled.TryPushBack(component.InstanceCount(block) != 0);
    }

    return true;
}

bool FoliageWorldSubsystem::State::SyncCell(FoliageDisplayCell& cell) noexcept {
    Transform placed = cell.placed;
    bool isHiddenInGame = false;
    bool isVisible = true;
    [[maybe_unused]] bool isHiddenInEditor = false;
    bool isRead = false;
    auto read = world.With<FoliageCellComponent>(
        cell.component, [&](FoliageCellComponent& component) noexcept {
            if (auto transform = component.TryWorldTransform()) {
                placed = transform.Value();
            }

            const ObjectHandle owner = component.GetOwner();
            isHiddenInGame = component.IsHiddenInGame() || world.IsActorHiddenInGame(owner);
            isVisible = component.GetVisibleFlag();
#if ROCKS_WITH_EDITOR_DATA
            isHiddenInEditor = world.IsActorTemporarilyHiddenInEditor(owner);
            cell.actorsRevision = component.ActorsRevision();
#endif
            isRead = ReadBlocks(component);
        });
    if (!read) {
        return false;
    }

    if (isRead) {
        SyncBlocks(cell);
    }

    const bool isMoved = !IsSameFoliagePlace(placed, cell.placed);
    const bool isShownOtherwise = isVisible != cell.isVisible;
    const bool isHiddenOtherwise =
        isHiddenInGame != cell.isHiddenInGame || isHiddenInEditor != cell.isHiddenInEditor;
    cell.placed = placed;
    cell.isVisible = isVisible;
    cell.isHiddenInGame = isHiddenInGame;
    cell.isHiddenInEditor = isHiddenInEditor;
    if (cell.actor.IsNull() || !(isMoved || isShownOtherwise || isHiddenOtherwise)) {
        return true;
    }

    ObjectHandle root;
    (void)world.With<FoliageDisplayActor>(cell.actor, [&](FoliageDisplayActor& actor) noexcept {
        root = actor.SceneRootHandle();
        if (isHiddenOtherwise) {
            (void)actor.SetActorHiddenInGame(isHiddenInGame);
#if ROCKS_WITH_EDITOR_DATA
            actor.SetTemporarilyHiddenInEditor(isHiddenInEditor);
#endif
        }
    });
    Result<void> moved = Result<void>::Success();
    (void)world.With<SceneComponent>(root, [&](SceneComponent& component) noexcept {
        if (isMoved) {
            moved = component.SetRelativeTransform(placed);
        }

        if (isShownOtherwise) {
            component.SetVisibility(isVisible, true);
        }
    });
    if (!moved) {
        Log::Error(foliage::LogFoliage,
                   "The foliage of cell (slot {Slot}) did not follow its cell: {Error}",
                   cell.component.slot, ErrorCodeName(moved.Error()));
    }

    return true;
}

#if ROCKS_WITH_EDITOR_DATA
bool FoliageWorldSubsystem::State::HasUnshownEdits() const noexcept {
    for (const UniquePtr<FoliageDisplayCell>& cell : cells) {
        bool isChanged = false;
        (void)world.With<FoliageCellComponent>(
            cell->component, [&](const FoliageCellComponent& component) noexcept {
                const auto types = component.Types();
                isChanged = component.ActorsRevision() != cell->actorsRevision ||
                            types.Size() != cell->blocks.Size();
                for (usize index = 0; index < types.Size() && !isChanged; ++index) {
                    const FoliageDisplayBlock& block = cell->blocks[index];
                    isChanged =
                        !(block.type == types[index].asset) ||
                        block.revision != component.BlockRevision(static_cast<uint32>(index));
                }
            });
        if (isChanged) {
            return true;
        }
    }

    return false;
}
#endif

void FoliageWorldSubsystem::State::SyncBlocks(FoliageDisplayCell& cell) noexcept {
    for (usize index = cell.blocks.Size(); index > scratchTypes.Size(); --index) {
        ResetBlock(cell, static_cast<uint32>(index - 1));
        (void)cell.blocks.TryPopBack();
    }

    for (usize index = 0; index < scratchTypes.Size(); ++index) {
        const uint32 at = static_cast<uint32>(index);
        const bool isNew = index >= cell.blocks.Size();
        if (isNew && !cell.blocks.TryEmplaceBack()) {
            // 다음 Tick에 다시 한다.
            return;
        }

        if (isNew || !(cell.blocks[index].type == scratchTypes[index])) {
            ResetBlock(cell, at);
            cell.blocks[index].type = scratchTypes[index];
#if ROCKS_WITH_EDITOR_DATA
            // 뒤에 있는 같은 타입의 겹침 번호가 달라졌을 수 있다.
            for (FoliageDisplayBlock& other : cell.blocks) {
                other.needsOrigins = other.needsOrigins || !other.parts.IsEmpty();
            }
#endif
        }

        FoliageDisplayBlock& block = cell.blocks[index];
        if (block.state == FoliageDisplayState::Empty && scratchFilled[index]) {
            RequestType(cell, at);
        }

        if (block.revision != scratchRevisions[index]) {
            block.revision = scratchRevisions[index];
            block.isStale = true;
        }
    }
}

void FoliageWorldSubsystem::State::ResetBlock(FoliageDisplayCell& cell, uint32 block) noexcept {
    if (auto* loader = world.GetSubsystem<ComponentAssetLoader>()) {
        loader->Release(cell.component, block);
    }

    DestroyParts(cell.blocks[block], 0);
    cell.blocks[block] = FoliageDisplayBlock{};
}

void FoliageWorldSubsystem::State::RequestType(FoliageDisplayCell& cell, uint32 block) noexcept {
    FoliageDisplayBlock& target = cell.blocks[block];
    if (target.type.IsNull()) {
        SetCooked(target, FoliageDisplayState::Failed, {},
                  {ErrorCode::NotFound, "a cell names no asset"});
        return;
    }

    auto* loader = world.GetSubsystem<ComponentAssetLoader>();
    if (loader == nullptr || loader->Manager() == nullptr) {
        // 호스트의 구성 문제라 World마다 한 번만 남긴다.
        if (!isLoaderWarned) {
            isLoaderWarned = true;
            Log::Warning(foliage::LogFoliage,
                         "Foliage is not shown: the world has no ComponentAssetLoader with an "
                         "AssetManager");
        }

        target.state = FoliageDisplayState::Failed;
        return;
    }

    auto requested = loader->Request(cell.component, block, target.type,
                                     GeneratedType<FoliageType>::Id(), &State::OnTypeReady);
    SetCooked(target, requested ? FoliageDisplayState::Loading : FoliageDisplayState::Failed, {},
              {requested ? ErrorCode::None : requested.Error(), "it could not be loaded"});
}

void FoliageWorldSubsystem::State::OnTypeReady(const ComponentAssetReady& ready) noexcept {
    if (auto* foliage = ready.world->GetSubsystem<FoliageWorldSubsystem>();
        foliage != nullptr && foliage->state_) {
        foliage->state_->ReceiveType(ready);
    }
}

void FoliageWorldSubsystem::State::ReceiveType(const ComponentAssetReady& ready) noexcept {
    FoliageDisplayCell* cell = Find(ready.component);
    if (cell == nullptr || ready.slot >= cell->blocks.Size() ||
        !(cell->blocks[ready.slot].type == ready.asset)) {
        return;
    }

    FoliageDisplayBlock& block = cell->blocks[ready.slot];
    FoliageTypeReadFailure failure{ready.error, "it could not be loaded"};
    SharedPtr<const FoliageTypeValues> values;
    if (ready.lease != nullptr) {
        values = ready.loader->FindShared<FoliageTypeValues>(ready);
        if (!values) {
            SharedPtr<FoliageTypeValues> made = FoliageTypeValues::TryRead(ready, failure);
            // 나누지 못해도 이 묶음은 자기 것을 쓴다.
            (void)(made && ready.loader->AddShared(ready, made));
            values = Move(made);
        }
    }

#if ROCKS_WITH_EDITOR_DATA
    const bool hasEarlier = block.cooked.values.Get() != nullptr;
#else
    const bool hasEarlier = block.values.Get() != nullptr;
#endif
    if (!values && ready.refreshed && hasEarlier) {
        // 앞의 값으로 계속 보인다.
        ready.loader->KeepCurrentVersion(ready, failure.error);
        return;
    }

    const FoliageDisplayState state = !values                ? FoliageDisplayState::Failed
                                      : values->placesActors ? FoliageDisplayState::Actors
                                                             : FoliageDisplayState::Ready;
    SetCooked(block, state, Move(values), failure);
}

void FoliageWorldSubsystem::State::SetCooked(FoliageDisplayBlock& block, FoliageDisplayState state,
                                             SharedPtr<const FoliageTypeValues> values,
                                             const FoliageTypeReadFailure& failure) noexcept {
#if ROCKS_WITH_EDITOR_DATA
    block.cooked = {state, values, failure};
    if (const auto live = liveTypes.Find(block.type)) {
        // 편집하는 값이 먼저다. 늦게 온 저장된 값이 덮지 않는다.
        ShowType(block,
                 live->placesActors ? FoliageDisplayState::Actors : FoliageDisplayState::Ready,
                 live);
        return;
    }
#endif
    if (state == FoliageDisplayState::Failed) {
        WarnType(block.type, failure);
    }

    ShowType(block, state, Move(values));
}

void FoliageWorldSubsystem::State::ShowType(FoliageDisplayBlock& block, FoliageDisplayState state,
                                            SharedPtr<const FoliageTypeValues> values) noexcept {
    block.state = state;
    if (state != FoliageDisplayState::Ready) {
        // 보이던 메시는 다음 Tick이 없앤다. 여기는 에셋 통지 안일 수 있다. 읽는 중이면 그대로
        // 보인다.
        const bool isLeaving = block.values && state != FoliageDisplayState::Loading;
        hasPending = hasPending || isLeaving || state == FoliageDisplayState::Loading;
        if (state != FoliageDisplayState::Loading) {
            block.hasCollision = false;
        }

        return;
    }

    for (usize index = 0; index < warnedTypes.Size(); ++index) {
        if (warnedTypes[index] == block.type) {
            (void)warnedTypes.TryRemoveAtSwap(index);
            break;
        }
    }

    const bool isSame = block.values && block.values->IsSame(*values);
    block.hasCollision = values->HasCollision(world);
    block.values = Move(values);
    if (isSame) {
        hasPending = hasPending || block.isStale;
        return;
    }

    block.needsNewParts = !block.parts.IsEmpty();
    block.isStale = true;
    hasPending = true;
}

#if ROCKS_WITH_EDITOR_DATA
bool FoliageWorldSubsystem::State::SyncLiveTypes() noexcept {
    if (!liveTypes.Update(scratchChanged)) {
        return false;
    }

    for (const AssetId& type : scratchChanged) {
        for (const UniquePtr<FoliageDisplayCell>& cell : cells) {
            for (FoliageDisplayBlock& block : cell->blocks) {
                if (block.state == FoliageDisplayState::Empty || !(block.type == type)) {
                    continue;
                }

                const FoliageCookedType cooked = block.cooked;
                SetCooked(block, cooked.state, cooked.values, cooked.failure);
            }
        }
    }

    return true;
}
#endif

void FoliageWorldSubsystem::State::WarnType(const AssetId& type,
                                            const FoliageTypeReadFailure& failure) noexcept {
    // 같은 타입을 쓰는 칸이 많으므로 타입마다 한 번만 남긴다.
    for (const AssetId& warned : warnedTypes) {
        if (warned == type) {
            return;
        }
    }

    (void)warnedTypes.TryPushBack(type);
    Log::Warning(foliage::LogFoliage, "Foliage type {Asset} is not shown: {Reason} ({Error})", type,
                 failure.reason, ErrorCodeName(failure.error));
}

} // namespace rocks
