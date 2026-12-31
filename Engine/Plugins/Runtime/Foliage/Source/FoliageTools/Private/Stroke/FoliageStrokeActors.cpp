#include "FoliageStrokeActors.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Actors/FoliageActorPlace.h"

#include <Foliage/Cells/FoliageInstance.h>
#include <Foliage/Display/FoliageWorldSubsystem.h>
#include <World/Actor.generated.h>
#include <World/Component.generated.h>
#include <World/SceneComponent.generated.h>
#include <World/World.h>

namespace rocks {

FoliageStrokeActors::FoliageStrokeActors(World& world) noexcept : world_(&world) {
}

FoliageStrokeActors::~FoliageStrokeActors() noexcept {
    Restore();
}

Result<void> FoliageStrokeActors::Show(ObjectHandle cell, uint32 block, TypeId type,
                                       Span<const FoliageInstance> instances) noexcept {
    ObjectHandle owner;
    Transform place;
    auto read = world_->With<SceneComponent>(cell, [&](const SceneComponent& component) noexcept {
        owner = component.GetOwner();
        place = component.WorldTransformOrComponents();
    });
    auto level = read ? world_->GetActorLevel(owner) : Result<ObjectHandle>::Failure(read.Error());
    if (!level) {
        return Result<void>::Failure(level.Error());
    }

    if (auto reserved = previews_.Reserve(previews_.Count() + instances.Size()); !reserved) {
        return reserved;
    }

    for (const FoliageInstance& instance : instances) {
        SpawnParams params = SpawnParams::At(FoliageActorTransform(place, instance), level.Value());
        params.replacesRootTransform = true;
        params.editorPreview = true;
        auto actor = world_->SpawnActor(type, params);
        if (!actor) {
            return Result<void>::Failure(actor.Error());
        }

        (void)previews_.Insert(FoliageInstanceKey{cell, block, instance.id}, actor.Value());
    }

    return Result<void>::Success();
}

Result<void> FoliageStrokeActors::Place(const FoliageInstanceKey& key,
                                        const Transform& place) noexcept {
    const ObjectHandle* preview = previews_.Find(key);
    return preview != nullptr ? MoveFoliageActor(*world_, *preview, place)
                              : Result<void>::Success();
}

void FoliageStrokeActors::Drop(const FoliageInstanceKey& key) noexcept {
    if (const ObjectHandle* preview = previews_.Find(key)) {
        (void)world_->DestroyActor(*preview);
        (void)previews_.Erase(key);
    }
}

Result<void> FoliageStrokeActors::Hide(ObjectHandle actor) noexcept {
    if (auto reserved = hidden_.TryReserve(hidden_.Size() + 1); !reserved) {
        return reserved;
    }

    if (auto* foliage = world_->GetSubsystem<FoliageWorldSubsystem>()) {
        if (auto held = foliage->HoldActor(actor); !held) {
            return held;
        }
    }

    Hidden hidden;
    hidden.actor = actor;
    (void)world_->With<Actor>(actor, [&hidden](Actor& value) noexcept {
        hidden.wasHidden = value.IsTemporarilyHiddenInEditor();
        value.SetTemporarilyHiddenInEditor(true);
    });
    return hidden_.TryPushBack(hidden);
}

void FoliageStrokeActors::Restore() noexcept {
    for (const auto& entry : previews_) {
        (void)world_->DestroyActor(entry.value);
    }

    auto* foliage = world_->GetSubsystem<FoliageWorldSubsystem>();
    for (const Hidden& hidden : hidden_) {
        if (!hidden.wasHidden) {
            (void)world_->With<Actor>(hidden.actor, [](Actor& value) noexcept {
                value.SetTemporarilyHiddenInEditor(false);
            });
        }

        if (foliage != nullptr) {
            foliage->ReleaseActor(hidden.actor);
        }
    }

    previews_.Clear();
    hidden_.Clear();
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
