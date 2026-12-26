#include "AbilityFeatureGame.h"

#include <AbilitiesTestFixtures/AbilitiesTestFixtures.module.generated.h>
#include <AbilitiesTestFixtures/TestGuardVitalsSet.generated.h>
#include <AbilitiesTestFixtures/TestGuardVitalsSet.h>
#include <AbilitiesTestFixtures/TestPowerSet.generated.h>
#include <AbilitiesTestFixtures/TestPowerSet.h>
#include <Abilities/AbilityEffect.generated.h>
#include <Abilities/AbilityEffect.h>
#include <Abilities/AbilityKit.generated.h>
#include <Abilities/AbilitySystemComponent.generated.h>
#include <Abilities/AbilityWorldSubsystem.h>
#include <Abilities/FindAbilitySystem.h>
#include <AbilityFeatures/AbilityFeaturesModule.h>
#include <AbilityFeatures/GameFeatureActionAddAbilities.generated.h>
#include <AbilityFeatures/GameFeatureActionAddAbilities.h>
#include <Core/Algorithms.h>
#include <Core/Text/NamePool.h>
#include <Gameplay/GameInstance.generated.h>
#include <Gameplay/GameplayWorldSubsystem.h>
#include <ModularGameplay/ActorExtensionTags.h>
#include <Platform/Fatal.h>
#include <World/Actor.generated.h>

namespace rocks::ability_feature_test {

namespace {

using abilities_fixture::TestGuardVitalsSet;
using abilities_fixture::TestPowerSet;

Result<void> RegisterAbilityFeatureTypes(ModuleRegistration& modules) noexcept {
    if (auto game = game_feature_test::RegisterFeatureGameTypes(modules); !game) {
        return game;
    }

    if (auto fixtures = generated::AbilitiesTestFixtures::RegisterModuleTypes(modules); !fixtures) {
        return fixtures;
    }

    return RegisterAbilityFeaturesTypes(modules);
}

// kit이 묶음 set을 준다. 더하지 못하면 null이다.
AttributeSetEntry* AddKitSet(AbilityKit& kit, TypeId set) noexcept {
    auto entry = kit.attributeSets.TryEmplaceBack(kit.attributeSets.GetAllocator());
    if (!entry) {
        return nullptr;
    }

    entry.Value()->set = ClassRef<AttributeSet>(set);
    return entry.Value();
}

} // namespace

HeroAbilities::HeroAbilities() noexcept {
    HeroActor::prepare = [](HeroActor& hero) noexcept {
        auto added = hero.GetWorld().AddComponent<AbilitySystemComponent>(hero.Handle());
        return added ? Result<void>::Success() : Result<void>::Failure(added.Error());
    };
}

HeroAbilities::~HeroAbilities() {
    HeroActor::prepare = nullptr;
}

AbilityFeatureGame::AbilityFeatureGame(const char* tag) noexcept
    : FeatureGame(tag, &RegisterAbilityFeatureTypes) {
    static const WorldSubsystemType worldTypes[] = {AbilityWorldSubsystem::Type()};
    game.worldSubsystems = worldTypes;
    kitsReady_ = AddKits();
}

bool AbilityFeatureGame::AddKits() noexcept {
    ObjectRegistry& registry = *disk.env.target;
    const ObjectHandle calm = AddAsset<AbilityEffect>(Calm, [](AbilityEffect& effect) noexcept {
        effect.durationPolicy = EffectDurationPolicy::Infinite;
        return true;
    });
    const ObjectHandle power = AddAsset<AbilityKit>(Power, [&registry](AbilityKit& kit) noexcept {
        AttributeSetEntry* const entry = AddKitSet(kit, TypeIdOf<TestPowerSet>());
        const auto strength = registry.Names()->TryIntern("strength");
        return entry != nullptr && strength &&
               entry->initial.TryPushBack(AttributeInitial{strength.Value(), PowerStrength}).IsOk();
    });
    const ObjectHandle guard = AddAsset<AbilityKit>(Guard, [](AbilityKit& kit) noexcept {
        return AddKitSet(kit, TypeIdOf<TestGuardVitalsSet>()) != nullptr;
    });
    const ObjectHandle blessing =
        AddAsset<AbilityKit>(Blessing, [](AbilityKit&) noexcept { return true; });
    if (calm.IsNull() || power.IsNull() || guard.IsNull() || blessing.IsNull()) {
        return false;
    }

    return asset_test::WithBorrow<AbilityKit>(registry, blessing, [&](AbilityKit& kit) noexcept {
        const auto index = registry.AddElement(registry.OwnerAccess(), blessing, kit.effects);
        return index &&
               registry
                   .SetElementReference(registry.OwnerAccess(), blessing, kit.effects,
                                        index.Value(), kit.effects[index.Value()].effect, calm)
                   .IsOk();
    });
}

bool AbilityFeatureGame::AddAbilityFeature(StringView name, Span<const Entry> entries,
                                           StringView initial) noexcept {
    using Action = GameFeatureActionAddAbilities;
    Allocator& allocator = disk.env.allocator;
    Array<uint64> bundled(allocator);
    if (!kitsReady_ || Add(name, "", "", initial) == nullptr) {
        return false;
    }

    const bool added = AddAction<Action>(name, "Abilities", [&](Action& action) noexcept {
        for (const Entry& entry : entries) {
            GameFeatureAbilityEntry made(allocator);
            made.actorClass = ClassRef<Actor>(entry.actorClass);
            for (const uint64 kit : entry.kits) {
                if (kit == 0) {
                    continue;
                }

                auto ref = made.kits.TryEmplaceBack(allocator);
                if (!ref || !ref.Value()->TryAssign(asset_test::FixedId(kit), "")) {
                    return false;
                }

                const bool isListed = kit == Missing || bundled.Contains(kit);
                if (!isListed && !bundled.TryPushBack(kit)) {
                    return false;
                }
            }

            if (!action.abilities.TryPushBack(Move(made))) {
                return false;
            }
        }

        return true;
    });
    algo::Sort(bundled.View(), [](uint64 left, uint64 right) noexcept { return left < right; });
    // 구성원이 없는 bundle은 매니페스트에 적지 않는다.
    return added && (bundled.IsEmpty() || (PutInBundle(name, "Client", bundled.View()) &&
                                           PutInBundle(name, "Server", bundled.View())));
}

bool AbilityFeatureGame::BeginReplicatedPlay() noexcept {
    if (Current().State() != WorldState::Playing) {
        auto* const gameplay = Current().GetSubsystem<GameplayWorldSubsystem>();
        if (gameplay == nullptr) {
            return false;
        }

        gameplay->RequestReplicatedBeginPlay();
    }

    return Settle();
}

ObjectHandle AbilityFeatureGame::GiveAbilitySystem(ObjectHandle actor) noexcept {
    auto added = Current().AddComponent<AbilitySystemComponent>(actor);
    if (!added) {
        platform::Fatal("Test ability system could not be added");
    }

    return added.Value();
}

bool AbilityFeatureGame::SendReady(ObjectHandle actor) noexcept {
    return Extensions().SendExtensionEvent(Current(), actor, ExtensionActorReady.Id()).IsOk();
}

AbilitySystemComponent* AbilityFeatureGame::FindAbilities(ObjectHandle object) noexcept {
    World& world = Current();
    auto borrow = world.Resolve<AbilitySystemComponent>(FindAbilitySystem(world, object));
    if (!borrow) {
        return nullptr;
    }

    auto pointer = borrow.Value().Get();
    return pointer ? pointer.Value() : nullptr;
}

usize AbilityFeatureGame::KitCount(ObjectHandle object) noexcept {
    const AbilitySystemComponent* const abilities = FindAbilities(object);
    Array<AbilityKitHandle> kits(disk.env.allocator);
    return abilities != nullptr && abilities->GivenKits(kits) ? kits.Size() : 0;
}

bool AbilityFeatureGame::HasKits(ObjectHandle object, Span<const uint64> kits) noexcept {
    const AbilitySystemComponent* const abilities = FindAbilities(object);
    Array<AbilityKitHandle> given(disk.env.allocator);
    if (abilities == nullptr || !abilities->GivenKits(given) || given.Size() != kits.Size()) {
        return false;
    }

    for (usize index = 0; index < kits.Size(); ++index) {
        if (!abilities->IsKitReady(given[index]) ||
            !(abilities->KitAsset(given[index]) == asset_test::FixedId(kits[index]))) {
            return false;
        }
    }

    return true;
}

float AbilityFeatureGame::Strength(ObjectHandle object) noexcept {
    const AbilitySystemComponent* const abilities = FindAbilities(object);
    if (abilities == nullptr) {
        return 0.0f;
    }

    const auto value = abilities->Attribute(AttributeKey::Of<TestPowerSet>("strength"));
    return value.HasValue() ? value.Value().currentValue : 0.0f;
}

} // namespace rocks::ability_feature_test
