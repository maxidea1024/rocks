#include <Abilities/AbilitiesLog.h>
#include <Abilities/AbilityDefinition.generated.h>
#include <Abilities/AbilityEffect.generated.h>
#include <Abilities/AbilityKit.generated.h>
#include <Abilities/AbilityWorldSubsystem.h>
#include <Abilities/Save/AbilitySaveState.h>
#include <Abilities/Save/AbilityStateLease.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>

namespace rocks {

AbilityStateLease::AbilityStateLease(Allocator& allocator) noexcept : entries_(allocator) {
}

AbilityStateLease::~AbilityStateLease() = default;
AbilityStateLease::AbilityStateLease(AbilityStateLease&& other) noexcept = default;
AbilityStateLease& AbilityStateLease::operator=(AbilityStateLease&& other) noexcept = default;

bool AbilityStateLease::IsFinished() const noexcept {
    for (const Entry& entry : entries_) {
        if (entry.error == ErrorCode::None && !entry.lease.IsFinished()) {
            return false;
        }
    }

    return true;
}

const AbilityStateLease::Entry* AbilityStateLease::Find(AssetId asset, TypeId type) const noexcept {
    for (const Entry& entry : entries_) {
        if (entry.asset == asset && entry.type == type) {
            return &entry;
        }
    }

    return nullptr;
}

template <class T>
Result<void> AbilityStateLease::Add(AbilityWorldSubsystem& abilities,
                                    const SoftObjectRef<T>& reference) noexcept {
    if (reference.asset.IsNull() || Find(reference.asset, TypeIdOf<T>()) != nullptr) {
        return Result<void>::Success();
    }

    Entry entry;
    entry.asset = reference.asset;
    entry.type = TypeIdOf<T>();
    auto lease = abilities.Preload(reference);
    if (lease) {
        entry.lease = Move(lease.Value());
    } else if (lease.Error() == ErrorCode::OutOfMemory) {
        return Result<void>::Failure(lease.Error());
    } else {
        entry.error = lease.Error();
        Log::Warning(LogAbilities,
                     "A saved ability state uses {Asset}, which can't be loaded: "
                     "{Error}",
                     reference.asset, ErrorCodeName(lease.Error()));
    }

    return entries_.TryPushBack(Move(entry));
}

Result<AbilityStateLease> AbilityStateLease::Load(AbilityWorldSubsystem& abilities,
                                                  const AbilitySaveState& state,
                                                  Allocator& allocator) noexcept {
    using Loaded = Result<AbilityStateLease>;
    AbilityStateLease made(allocator);
    for (const AbilitySavedEffect& effect : state.effects) {
        if (auto added = made.Add(abilities, effect.effect); !added) {
            return Loaded::Failure(added.Error());
        }
    }

    for (const AbilitySavedAbility& ability : state.abilities) {
        if (auto added = made.Add(abilities, ability.definition); !added) {
            return Loaded::Failure(added.Error());
        }
    }

    for (const AbilitySavedKit& kit : state.kits) {
        if (auto added = made.Add(abilities, kit.kit); !added) {
            return Loaded::Failure(added.Error());
        }
    }

    return Loaded::Success(Move(made));
}

} // namespace rocks
