#include "AbilityGrantPreloadTestSupport.h"

#include <AbilitiesTestFixtures/AbilitiesTestFixtures.module.generated.h>
#include <AbilitiesTestFixtures/TestPowerSet.generated.h>
#include <AbilitiesTestFixtures/TestPowerSet.h>
#include <Abilities/AbilityKitHandle.h>
#include <Base/InitializerList.h>
#include <Gameplay/GameplayTypes.h>

// AbilityKit 에셋을 읽어 주는 시험이다(Docs/Design/Abilities 11.2.1절).
namespace rocks::test {

namespace ability_kit_preload_tests_file {

namespace {

using abilities_fixture::TestPowerSet;
using ability_test::AbilityLogs;
using ability_test::GrantPreloadScene;
using ability_test::PreloadScene;
using ability_test::TestVitalsSet;

// 매니페스트에 없는 에셋이다.
constexpr uint64 MissingPackage = 0x3f;

Result<void> RegisterAbilityFixtures(ModuleRegistration& modules) noexcept {
    return generated::AbilitiesTestFixtures::RegisterModuleTypes(modules);
}

// 셋째 패키지가 묶음 하나, 효과 하나, 능력 하나를 주는 AbilityKit이다.
struct KitPreloadScene : GrantPreloadScene {
    static constexpr uint64 Buff = 1;
    static constexpr uint64 Kit = 3;

    KitPreloadScene() noexcept {
        const ObjectHandle buff = AddMaxHealth(50.0f, EffectDurationPolicy::Infinite);
        const ObjectHandle dash = assets.Definition();
        kit = assets.Kit();
        assets.AddInitial(assets.AddKitSet(kit, TypeIdOf<TestPowerSet>()), "strength", 25.0f);
        assets.AddKitEffect(kit, buff);
        assets.AddKitAbility(kit, dash);
    }

    // 쿠킹한 에셋을 내고 능력 컴포넌트를 만든다.
    void Begin() noexcept {
        Publish();
        component = world.MakeWith<TestVitalsSet>();
        Record(component);
    }

    AbilitySystemComponent& Abilities() noexcept {
        return world.Abilities(component);
    }

    SoftObjectRef<AbilityKit> KitRef(AssetId asset, StringView path = {}) noexcept {
        SoftObjectRef<AbilityKit> ref(world.system);
        if (!ref.TryAssign(asset, path)) {
            platform::Fatal("Test asset reference could not be made");
        }

        return ref;
    }

    // 모두 받았는지다.
    bool HasAll() noexcept {
        Array<AbilityHandle> given(world.system);
        return Abilities().GivenAbilities(given) && given.Size() == 1 &&
               world.Current(component, keys.maxHealth) == 150.0f &&
               world.Current(component, AttributeKey::Of<TestPowerSet>("strength")) == 25.0f;
    }

    bool HasNothing() noexcept {
        Array<AbilityHandle> given(world.system);
        return Abilities().GivenAbilities(given) && given.IsEmpty() &&
               world.Current(component, keys.maxHealth) == 100.0f &&
               Abilities().FindAttributeSet(TypeIdOf<TestPowerSet>()).IsNull();
    }

    ObjectHandle kit;
    ObjectHandle component;
};

} // namespace

TEST(AbilityKitPreload_GivesWhenRead) {
    KitPreloadScene scene;
    AbilityLogs logs;
    scene.Begin();
    AbilitySystemComponent& abilities = scene.Abilities();
    const AssetId asset = PreloadScene::Id(KitPreloadScene::Kit);
    const auto given = abilities.GiveKit(scene.KitRef(asset));
    REQUIRE(given);
    // handle은 바로 준다.
    CHECK(abilities.HasKit(given.Value()) && !abilities.IsKitReady(given.Value()));
    CHECK(abilities.KitAsset(given.Value()) == asset);
    CHECK(abilities.FindKit(scene.KitRef(asset)) == given.Value() && scene.HasNothing());
    scene.Settle();
    CHECK(abilities.IsKitReady(given.Value()) && scene.HasAll());
    CHECK(scene.journal.Took("granted1 Granted1"));
    REQUIRE(abilities.RemoveKit(given.Value()));
    CHECK(scene.HasNothing() && scene.journal.Took("removed1 Removed1"));

    // 미리 읽어 두었으면 그 자리에서 준다.
    auto lease = scene.Subsystem().Preload(scene.KitRef(asset));
    REQUIRE(lease);
    scene.Settle();
    const auto second = abilities.GiveKit(scene.KitRef(asset));
    REQUIRE(second);
    CHECK(abilities.IsKitReady(second.Value()) && scene.HasAll() && logs.Took(0));
}

TEST(AbilityKitPreload_RefusesWrongReferences) {
    KitPreloadScene scene;
    scene.Begin();
    AbilitySystemComponent& abilities = scene.Abilities();
    CHECK(abilities.GiveKit(scene.KitRef({})).Error() == ErrorCode::InvalidArgument);
    CHECK(abilities.GiveKit(scene.KitRef(PreloadScene::Id(KitPreloadScene::Kit), "Sub")).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(abilities.GiveKit(scene.KitRef(PreloadScene::Id(MissingPackage))).Error() ==
          ErrorCode::NotFound);
    Array<AbilityKitHandle> kits(scene.world.system);
    CHECK(abilities.GivenKits(kits) && kits.IsEmpty());
}

// 읽지 못하면 Error를 남기고 뺀다.
TEST(AbilityKitPreload_DropsWhatCannotLoad) {
    KitPreloadScene scene;
    AbilityLogs logs;
    scene.assets.AddKitEffect(scene.kit, {});
    scene.Begin();
    AbilitySystemComponent& abilities = scene.Abilities();
    const auto broken = abilities.GiveKit(scene.KitRef(PreloadScene::Id(KitPreloadScene::Kit)));
    // 타입이 다른 에셋은 읽고 나서 안다.
    const auto effect = abilities.GiveKit(scene.KitRef(PreloadScene::Id(KitPreloadScene::Buff)));
    REQUIRE(broken && effect);
    scene.Settle();
    CHECK(!abilities.HasKit(broken.Value()) && !abilities.HasKit(effect.Value()));
    CHECK(scene.HasNothing() && scene.journal.Took(""));
    // AbilityKit의 잘못 하나와, 에셋마다 저장소와 컴포넌트가 한 줄씩이다.
    CHECK(logs.Took(5, 0, "can't use Ability Kit"));
}

TEST(AbilityKitPreload_CanBeRemovedWhileReading) {
    KitPreloadScene scene;
    AbilityLogs logs;
    scene.Begin();
    AbilitySystemComponent& abilities = scene.Abilities();
    const auto given = abilities.GiveKit(scene.KitRef(PreloadScene::Id(KitPreloadScene::Kit)));
    REQUIRE(given);
    scene.BeginReading();
    REQUIRE(abilities.RemoveKit(given.Value()));
    CHECK(!abilities.HasKit(given.Value()));
    scene.cooked.io.hold = false;
    scene.cooked.io.Complete();
    scene.Settle();
    CHECK(scene.HasNothing() && scene.journal.Took("") && logs.Took(0));
}

TEST(AbilityKitPreload_WorldMayEndWhileReading) {
    KitPreloadScene scene;
    AbilityLogs logs;
    scene.Begin();
    REQUIRE(scene.Abilities().GiveKit(scene.KitRef(PreloadScene::Id(KitPreloadScene::Kit))));
    scene.BeginReading();
    scene.EndWorld();
    // 늦게 온 답은 버린다.
    scene.Settle();
    CHECK(scene.journal.Took("") && logs.Took(0));
}

TEST(AbilityKitPreload_OnlyTheAuthorityGives) {
    AbilityLogs logs;
    for (const NetMode mode : {NetMode::Standalone, NetMode::DedicatedServer, NetMode::Client}) {
        PreloadScene cooked;
        cooked.Publish();
        ai_cooked::AiAssetWorld game(&cooked.assets.env.allocator);
        game.game.netMode = mode;
        game.config.registerModuleTypes = &RegisterAbilityFixtures;
        game.subsystems[1] = AbilityWorldSubsystem::Type();
        REQUIRE(game.Start(*cooked.cooked.manager));
        World& world = game.Current();
        REQUIRE(world.Tags() != nullptr);
        ability_test::EffectScene assets(world.Tags());
        const auto built = assets.BuildKit(assets.Kit());
        const auto actor = world.SpawnActor<Actor>();
        REQUIRE(built && actor);
        const ObjectHandle component = ability_test::AddAbilities(world, actor.Value(), {});
        (void)logs.Took(0);
        auto borrowed = world.Resolve<AbilitySystemComponent>(component);
        REQUIRE(borrowed && borrowed.Value().Get());
        AbilitySystemComponent& abilities = *borrowed.Value().Get().Value();
        const auto given = abilities.GiveKit(built.Value());
        CHECK(given.IsOk() == (mode != NetMode::Client));
        CHECK(given || given.Error() == ErrorCode::Unsupported);
        // 사본은 assets의 메모리에 있다.
        CHECK(!given || abilities.RemoveKit(given.Value()));
        CHECK(logs.Took(0));
    }
}

} // namespace ability_kit_preload_tests_file
} // namespace rocks::test
