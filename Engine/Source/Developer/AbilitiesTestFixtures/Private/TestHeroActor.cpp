#include <Abilities/AbilitySystemComponent.generated.h>
#include <AbilitiesTestFixtures/TestHeroActor.generated.h>
#include <AbilitiesTestFixtures/TestHeroActor.h>
#include <AbilitiesTestFixtures/TestVitalsSet.generated.h>
#include <AbilitiesTestFixtures/TestVitalsSet.h>
#include <World/SceneComponent.generated.h>
#include <World/World.h>

namespace rocks::abilities_fixture {

namespace {

TestHeroActor::AwakeHook heroHook = nullptr;
void* heroHookUser = nullptr;

} // namespace

TestHeroActor::TestHeroActor(Allocator& allocator) noexcept : Actor(allocator) {
}

TestHeroActor::~TestHeroActor() noexcept {
}

Result<void> TestHeroActor::InitSubobjectDefaults(SubobjectDefaultsContext& context) noexcept {
    return context.With(&TestHeroActor::abilities,
                        [](AbilitySystemComponent& component) noexcept -> Result<void> {
                            component.SetSavesWithWorld(true);
                            return Result<void>::Success();
                        });
}

Result<void> TestHeroActor::OnAwake() noexcept {
    if (auto awake = Actor::OnAwake(); !awake) {
        return awake;
    }

    if (heroHook != nullptr) {
        heroHook(GetWorld(), abilities.Handle(), heroHookUser);
    }

    return GetWorld().With<AbilitySystemComponent>(
        abilities.Handle(), [](AbilitySystemComponent& component) noexcept -> Result<void> {
            const auto added = component.AddAttributeSet<TestVitalsSet>();
            return added ? Result<void>::Success() : Result<void>::Failure(added.Error());
        });
}

void TestHeroActor::SetAwakeHook(AwakeHook hook, void* user) noexcept {
    heroHook = hook;
    heroHookUser = user;
}

} // namespace rocks::abilities_fixture
