#include "AbilityFeaturesLog.h"
#include "AddAbilitiesRun.h"

#include <Abilities/AbilityWorldSubsystem.h>
#include <Core/Move.h>
#include <GameFeatures/GameFeatureInstance.h>
#include <World/World.h>

namespace rocks::detail {

Result<void> AddAbilitiesRun::Prepare(StringView feature,
                                      Span<const GameFeatureAbilityEntry> entries) noexcept {
    if (auto named = feature_.TryAssign(feature); !named) {
        return named;
    }

    // 늘어나면 ActorKitGiver가 쥔 참조가 움직인다. 여기서만 채운다.
    if (auto reserved = entries_.TryReserve(entries.Size()); !reserved) {
        return reserved;
    }

    for (const GameFeatureAbilityEntry& entry : entries) {
        auto copy = entries_.TryEmplaceBack(allocator_);
        if (!copy) {
            return Result<void>::Failure(copy.Error());
        }

        GameFeatureAbilityEntry& kept = entries_.Last();
        kept.actorClass = entry.actorClass;
        for (const SoftObjectRef<AbilityKit>& kit : entry.kits) {
            auto clone = kit.TryClone(allocator_);
            if (!clone) {
                return Result<void>::Failure(clone.Error());
            }

            if (auto added = kept.kits.TryPushBack(Move(clone.Value())); !added) {
                return added;
            }
        }
    }

    return Result<void>::Success();
}

Result<void> AddAbilitiesRun::OnWorldAdded(GameFeatureInstance& instance, World& world) noexcept {
    // 클라이언트의 World는 서버가 준 것을 받는다.
    if (!world.HasAuthority()) {
        return Result<void>::Success();
    }

    if (world.GetSubsystem<AbilityWorldSubsystem>() == nullptr) {
        Log::Warning(LogAbilityFeatures,
                     "{Feature}: World {World} has no ability subsystem, so the feature gives no "
                     "abilities there",
                     feature_.View(), world.Name());
        return Result<void>::Success();
    }

    if (auto reserved = givers_.TryReserve(givers_.Size() + entries_.Size()); !reserved) {
        return reserved;
    }

    for (usize index = 0; index < entries_.Size(); ++index) {
        auto giver = SharedPtr<ActorKitGiver>::TryMake(allocator_, instance, world, feature_.View(),
                                                       entries_[index], index, allocator_);
        // Open이 Actor에 주는 가운데 게임 코드가 돈다. 자리는 위에서 잡았다.
        Result<void> opened = giver ? giver.Value()->Open() : Result<void>::Failure(giver.Error());
        if (!opened) {
            CloseIn(world);
            return opened;
        }

        (void)givers_.TryPushBack(Move(giver.Value()));
    }

    return Result<void>::Success();
}

void AddAbilitiesRun::OnWorldRemoved(GameFeatureInstance&, World& world) noexcept {
    CloseIn(world);
}

void AddAbilitiesRun::OnActorsRegenerated(GameFeatureInstance& instance, World& world) noexcept {
    // 주는 동안 게임 코드가 World를 없애면 목록이 줄어든다.
    for (usize index = 0; index < givers_.Size() && instance.CurrentWorld() == &world; ++index) {
        if (givers_[index]->IsFor(world)) {
            const SharedPtr<ActorKitGiver> giver = givers_[index];
            giver->GiveAgain();
        }
    }
}

void AddAbilitiesRun::CloseIn(World& world) noexcept {
    for (usize index = givers_.Size(); index-- > 0;) {
        if (index >= givers_.Size() || !givers_[index]->IsFor(world)) {
            continue;
        }

        // 거두는 가운데 이 목록을 보지 않게 먼저 뺀다.
        const SharedPtr<ActorKitGiver> giver = givers_[index];
        (void)givers_.TryRemoveAt(index);
        giver->Close();
    }
}

} // namespace rocks::detail
