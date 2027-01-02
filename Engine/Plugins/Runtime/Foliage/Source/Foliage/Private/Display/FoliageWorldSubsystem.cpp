// 식생의 World subsystem(Docs/Design/Foliage 8.5절).
#include <Base/Compiler.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Move.h>
#include <Core/Text/StringBuilder.h>
#include <Foliage/Cells/FoliageCellComponent.h>
#include <Foliage/Display/FoliageWorldSubsystem.h>
#include <Foliage/FoliageAllocator.h>
#include <World/World.h>

#include "../FoliageLog.h"
#include "FoliageWorldSubsystemState.h"

ROCKS_DEFINE_NATIVE_TYPE_KEY(rocks::FoliageWorldSubsystem)

namespace rocks {

#if ROCKS_WITH_EDITOR_DATA
namespace {

void AddFoliageActor(Array<ObjectHandle>& list, ObjectHandle actor, StringView what) noexcept {
    if (auto added = list.TryPushBack(actor); !added) {
        Log::Error(foliage::LogFoliage, "A {What} of the level is ignored: {Error}", what,
                   ErrorCodeName(added.Error()));
    }
}

void RemoveFoliageActor(Array<ObjectHandle>& list, ObjectHandle actor) noexcept {
    for (usize index = 0; index < list.Size(); ++index) {
        if (list[index] == actor) {
            (void)list.TryRemoveAt(index);
            return;
        }
    }
}

} // namespace
#endif

FoliageWorldSubsystem::FoliageWorldSubsystem() noexcept = default;

FoliageWorldSubsystem::~FoliageWorldSubsystem() = default;

WorldSubsystemType FoliageWorldSubsystem::Type() noexcept {
    WorldSubsystemType type;
    type.key = SubsystemKeyOf<FoliageWorldSubsystem>();
    type.name = "Foliage";
    type.create = [](Allocator& allocator) noexcept -> Result<UniquePtr<WorldSubsystem>> {
        auto created = UniquePtr<FoliageWorldSubsystem>::TryMake(allocator);
        if (!created) {
            return Result<UniquePtr<WorldSubsystem>>::Failure(created.Error());
        }

        return Result<UniquePtr<WorldSubsystem>>::Success(
            UniquePtr<WorldSubsystem>(Move(created.Value())));
    };
    return type;
}

Result<void> FoliageWorldSubsystem::Initialize(World& world) noexcept {
    auto made = UniquePtr<State>::TryMake(FoliageAllocator(), world);
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    if (auto added = world.AddLoadQuery(&IsLoadSettled, this); !added) {
        return added;
    }

    state_ = Move(made.Value());
    return Result<void>::Success();
}

void FoliageWorldSubsystem::Deinitialize(World& world) noexcept {
    (void)world.RemoveLoadQuery(&IsLoadSettled, this);
    if (state_) {
        state_->Clear();
        state_.Reset();
    }
}

void FoliageWorldSubsystem::OnTick(World&, const TickContext&) noexcept {
    if (state_) {
        state_->Tick();
    }
}

bool FoliageWorldSubsystem::HasPendingInstances() const noexcept {
    if (!state_) {
        return false;
    }

    if (state_->hasPending || !state_->retiredActors.IsEmpty()) {
        return true;
    }

#if ROCKS_WITH_EDITOR_DATA
    return state_->world.Kind() == WorldKind::Editor && state_->HasUnshownEdits();
#else
    return false;
#endif
}

bool FoliageWorldSubsystem::IsLoadSettled(void* owner, World&,
                                          StringBuilderBase* waiting) noexcept {
    const bool isSettled = !static_cast<const FoliageWorldSubsystem*>(owner)->HasPendingInstances();
    if (!isSettled && waiting != nullptr) {
        (void)waiting->TryAppend("foliage");
    }

    return isSettled;
}

Optional<FoliageInstancePlace> FoliageWorldSubsystem::FindInstance(ObjectHandle component,
                                                                   int32 index) const noexcept {
    return state_ ? state_->FindInstance(component, index) : Optional<FoliageInstancePlace>();
}

#if ROCKS_WITH_EDITOR_DATA
Optional<FoliageDisplayedInstance>
FoliageWorldSubsystem::FindDisplayed(ObjectHandle cell, uint32 block, uint32 id) const noexcept {
    return state_ ? state_->FindDisplayed(cell, block, id) : Optional<FoliageDisplayedInstance>();
}

Optional<FoliageInstancePlace>
FoliageWorldSubsystem::FindActorInstance(ObjectHandle actor) const noexcept {
    return state_ ? state_->FindActorInstance(actor) : Optional<FoliageInstancePlace>();
}

ObjectHandle FoliageWorldSubsystem::FindActor(ObjectHandle cell, uint32 block,
                                              uint32 id) const noexcept {
    return state_ ? state_->FindActor(cell, block, id) : ObjectHandle{};
}

Result<void> FoliageWorldSubsystem::HoldActor(ObjectHandle actor) noexcept {
    return state_ ? state_->actorLinks.Hold(actor) : Result<void>::Failure(ErrorCode::NotReady);
}

void FoliageWorldSubsystem::ReleaseActor(ObjectHandle actor) noexcept {
    if (state_) {
        state_->actorLinks.Release(actor);
    }
}

void FoliageWorldSubsystem::SetPickable(bool isPickable) noexcept {
    if (state_) {
        state_->SetPickable(isPickable);
    }
}

bool FoliageWorldSubsystem::IsPickable() const noexcept {
    return state_ && state_->isPickable;
}

void FoliageWorldSubsystem::SetTypeSource(FoliageTypeSource* source) noexcept {
    if (state_) {
        state_->liveTypes.SetSource(source);
        // 편집기가 가만히 있어도 다음 프레임이 돌게 한다.
        state_->hasPending = true;
    }
}

void FoliageWorldSubsystem::TypesChanged(Span<const AssetId> types) noexcept {
    if (state_ && state_->liveTypes.Changed(types)) {
        state_->hasPending = true;
    }
}

Span<const ObjectHandle> FoliageWorldSubsystem::Palettes() const noexcept {
    return state_ ? state_->palettes.View() : Span<const ObjectHandle>();
}

Span<const ObjectHandle> FoliageWorldSubsystem::Volumes() const noexcept {
    return state_ ? state_->volumes.View() : Span<const ObjectHandle>();
}

Span<const ObjectHandle> FoliageWorldSubsystem::BlockingVolumes() const noexcept {
    return state_ ? state_->blockingVolumes.View() : Span<const ObjectHandle>();
}

void FoliageWorldSubsystem::RegisterPalette(ObjectHandle palette) noexcept {
    if (state_) {
        AddFoliageActor(state_->palettes, palette, "foliage palette");
    }
}

void FoliageWorldSubsystem::UnregisterPalette(ObjectHandle palette) noexcept {
    if (state_) {
        RemoveFoliageActor(state_->palettes, palette);
    }
}

void FoliageWorldSubsystem::RegisterVolume(ObjectHandle volume) noexcept {
    if (state_) {
        AddFoliageActor(state_->volumes, volume, "foliage volume");
    }
}

void FoliageWorldSubsystem::UnregisterVolume(ObjectHandle volume) noexcept {
    if (state_) {
        RemoveFoliageActor(state_->volumes, volume);
    }
}

void FoliageWorldSubsystem::RegisterBlockingVolume(ObjectHandle volume) noexcept {
    if (state_) {
        AddFoliageActor(state_->blockingVolumes, volume, "foliage blocking volume");
    }
}

void FoliageWorldSubsystem::UnregisterBlockingVolume(ObjectHandle volume) noexcept {
    if (state_) {
        RemoveFoliageActor(state_->blockingVolumes, volume);
    }
}
#endif

Result<void> FoliageWorldSubsystem::RemoveInstance(ObjectHandle component, int32 index) noexcept {
    return state_ ? state_->RemoveInstance(component, index)
                  : Result<void>::Failure(ErrorCode::NotFound);
}

Result<void> FoliageWorldSubsystem::AppendCells(Array<ObjectHandle>& out) const noexcept {
    if (!state_) {
        return Result<void>::Success();
    }

    if (auto reserved = out.TryReserve(out.Size() + state_->cells.Size()); !reserved) {
        return reserved;
    }

    for (const UniquePtr<FoliageDisplayCell>& cell : state_->cells) {
        // 지운 칸은 World가 정리할 때까지 등록되어 있다.
        if (!state_->world.IsPendingDestroy(cell->component)) {
            (void)out.TryPushBack(cell->component);
        }
    }

    return Result<void>::Success();
}

Result<void> FoliageWorldSubsystem::AppendComponents(ObjectHandle cell, uint32 block,
                                                     Array<ObjectHandle>& out) const noexcept {
    const FoliageDisplayCell* found = state_ ? state_->Find(cell) : nullptr;
    if (found == nullptr || block >= found->blocks.Size()) {
        return Result<void>::Success();
    }

    const auto& parts = found->blocks[block].parts;
    if (auto reserved = out.TryReserve(out.Size() + parts.Size()); !reserved) {
        return reserved;
    }

    for (const FoliageDisplayPart& part : parts) {
        (void)out.TryPushBack(part.component);
    }

    return Result<void>::Success();
}

void FoliageWorldSubsystem::SetDensityScalingPaused(bool paused) noexcept {
    if (state_ && state_->isDensityPaused != paused) {
        state_->isDensityPaused = paused;
        // 편집기가 가만히 있어도 다음 프레임이 돌게 한다.
        state_->hasPending = true;
    }
}

bool FoliageWorldSubsystem::IsDensityScalingPaused() const noexcept {
    return state_ && state_->isDensityPaused;
}

void FoliageWorldSubsystem::RegisterCell(const FoliageCellComponent& cell) noexcept {
    if (state_) {
        state_->Register(cell);
    }
}

void FoliageWorldSubsystem::UnregisterCell(ObjectHandle cell) noexcept {
    if (state_) {
        state_->Unregister(cell);
    }
}

} // namespace rocks
