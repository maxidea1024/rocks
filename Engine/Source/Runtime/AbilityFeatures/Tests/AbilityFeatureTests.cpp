#include "../../ModularGameplay/Tests/ActorRegenerationTestSupport.h"
#include "AbilityFeatureGame.h"

#include <Abilities/AbilityEffectEvent.h>
#include <Abilities/AbilitySystemComponent.generated.h>
#include <Abilities/AbilityWatchHandle.h>
#include <Abilities/FindAbilitySystem.h>
#include <Abilities/Save/AbilityRestoreReport.h>
#include <Abilities/Save/AbilitySaveState.h>
#include <Abilities/Save/AbilityStateLease.h>
#include <AbilitiesTestFixtures/TestAbilityOwnerActor.generated.h>
#include <AbilitiesTestFixtures/TestAbilityOwnerActor.h>
#include <Base/InitializerList.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/Component.generated.h>

// Actor에 AbilityKit을 주는 action의 시험이다(Docs/Design/Abilities 11.2.2절).
using namespace rocks;

namespace ability_feature_tests_file {

using abilities_fixture::TestAbilityOwnerActor;
using namespace ability_feature_test;
using Game = AbilityFeatureGame;
using Entry = AbilityFeatureGame::Entry;

namespace {

constexpr uint64 PowerAndGuard[] = {Game::Power, Game::Guard};

// 능력 컴포넌트가 다른 Actor에 있는 수신 Actor다.
struct RemoteOwner {
    explicit RemoteOwner(Game& owner) noexcept : game(owner) {
        actor = game.Spawn<TestAbilityOwnerActor>();
        for (usize index = 0; index < 2; ++index) {
            bodies[index] = game.Spawn<RockActor>();
            systems[index] = game.GiveAbilitySystem(bodies[index]);
        }
    }

    // 능력 컴포넌트를 index번째 것으로 바꾼다.
    void Use(usize index) noexcept {
        Set(systems[index]);
    }

    void Set(ObjectHandle system) noexcept {
        Link(game, actor, system);
    }

    // owner가 다른 Actor의 능력 컴포넌트 system을 쓴다.
    static void Link(Game& game, ObjectHandle owner, ObjectHandle system) noexcept {
        REQUIRE(game.Current().With<TestAbilityOwnerActor>(
            owner, [system](TestAbilityOwnerActor& actor) noexcept { actor.abilities = system; }));
    }

    Game& game;
    ObjectHandle actor;
    ObjectHandle bodies[2];
    ObjectHandle systems[2];
};

} // namespace

// --- 주고 거두기 ---

// 켜면 있던 Actor와 새 Actor가 받고, 끄면 받은 것만 잃고, 다시 켜면 다시 받는다.
TEST(AbilityFeature_FollowsTheFeature) {
    GameFeatureLogs logs("AbilityFeatures");
    const HeroAbilities abilities;
    Game game("abilityfollow");
    REQUIRE(game.AddAbilityFeature("Fish", Game::For<HeroActor>(Game::Power, Game::Guard)));
    REQUIRE(game.Start({.play = true}));
    const ObjectHandle hero = game.Spawn<SquireActor>();
    const ObjectHandle cart = game.Spawn<CartActor>();
    const ObjectHandle rock = game.Spawn<RockActor>();
    (void)game.GiveAbilitySystem(cart);
    (void)game.GiveAbilitySystem(rock);
    REQUIRE(game.Settle());
    // 게임이 스스로 준 것은 기능과 상관없다.
    SoftObjectRef<AbilityKit> blessing(game.disk.env.allocator);
    REQUIRE(blessing.TryAssign(asset_test::FixedId(Game::Blessing), ""));
    REQUIRE(game.FindAbilities(hero)->GiveKit(blessing));
    REQUIRE(game.Settle() && game.HasKit(hero, Game::Blessing));
    for (uint32 round = 0; round < 2; ++round) {
        REQUIRE(game.Activate("Fish"));
        const uint64 all[] = {Game::Blessing, Game::Power, Game::Guard};
        CHECK(game.HasKits(hero, all) && game.Strength(hero) == Game::PowerStrength);
        CHECK(game.KitCount(cart) == 0 && game.KitCount(rock) == 0);
        const ObjectHandle late = game.Spawn<HeroActor>();
        REQUIRE(game.Settle());
        CHECK(game.HasKits(late, PowerAndGuard));
        REQUIRE(game.Reach("Fish", State::Loaded));
        CHECK(game.HasKit(hero, Game::Blessing) && game.Strength(hero) == 0.0f);
        CHECK(game.KitCount(late) == 0);
    }

    CHECK(logs.IsQuiet());
}

// 항목마다 클래스를 따로 고른다. 파생 클래스는 기반 클래스의 것도 받는다.
TEST(AbilityFeature_EntriesChooseTheClass) {
    const HeroAbilities abilities;
    Game game("abilityentries");
    const Entry entries[] = {Game::For<HeroActor>(Game::Power),
                             Game::For<SquireActor>(Game::Blessing)};
    REQUIRE(game.AddAbilityFeature("Fish", entries) && game.Start({.play = true}));
    const ObjectHandle squire = game.Spawn<SquireActor>();
    const ObjectHandle hero = game.Spawn<HeroActor>();
    REQUIRE(game.Activate("Fish"));
    const uint64 both[] = {Game::Power, Game::Blessing};
    CHECK(game.HasKits(squire, both) && game.HasKit(hero, Game::Power));
    REQUIRE(game.Reach("Fish", State::Loaded));
    CHECK(game.KitCount(squire) == 0 && game.KitCount(hero) == 0);
}

// 두 기능이 같은 AbilityKit을 주면 두 번 받고, 하나를 끄면 하나가 남는다.
TEST(AbilityFeature_FeaturesShareAKit) {
    const HeroAbilities abilities;
    Game game("abilityshare");
    REQUIRE(game.AddAbilityFeature("Fish", Game::For<HeroActor>(Game::Power)));
    REQUIRE(game.AddAbilityFeature("Boat", Game::For<HeroActor>(Game::Power, Game::Blessing)));
    REQUIRE(game.Start({.play = true}));
    const ObjectHandle hero = game.Spawn<HeroActor>();
    REQUIRE(game.Activate("Fish") && game.Activate("Boat"));
    const uint64 all[] = {Game::Power, Game::Power, Game::Blessing};
    CHECK(game.HasKits(hero, all) && game.Strength(hero) == Game::PowerStrength);
    REQUIRE(game.Reach("Fish", State::Loaded));
    const uint64 left[] = {Game::Power, Game::Blessing};
    CHECK(game.HasKits(hero, left) && game.Strength(hero) == Game::PowerStrength);
    REQUIRE(game.Reach("Boat", State::Loaded));
    CHECK(game.KitCount(hero) == 0 && game.Strength(hero) == 0.0f);
}

// --- 능력 컴포넌트 찾기 ---

// 능력 컴포넌트가 늦게 생기는 Actor는 ExtensionActorReady 때 받는다.
TEST(AbilityFeature_WaitsForActorReady) {
    GameFeatureLogs logs("AbilityFeatures");
    Game game("abilityready");
    REQUIRE(game.AddAbilityFeature("Fish", Game::For<CartActor>(Game::Power)));
    REQUIRE(game.Start({.play = true}) && game.Activate("Fish"));
    const ObjectHandle cart = game.Spawn<CartActor>();
    (void)game.GiveAbilitySystem(cart);
    REQUIRE(game.Settle());
    CHECK(game.KitCount(cart) == 0);
    // 다시 알려도 한 번만 받는다.
    for (uint32 round = 0; round < 2; ++round) {
        REQUIRE(game.SendReady(cart) && game.Settle());
        CHECK(game.HasKit(cart, Game::Power));
    }

    CHECK(logs.IsQuiet());

    // 준비되었는데 없으면 알린다. 그 뒤에 생겨도 다시 알리면 받는다.
    const ObjectHandle empty = game.Spawn<CartActor>();
    REQUIRE(game.SendReady(empty));
    logs.Pump();
    CHECK(logs.text.Count("Warning: Fish: ability entry 0") == 1);
    CHECK(logs.text.Count("has no ability system, so it receives no abilities") == 1);
    logs.text.Clear();
    (void)game.GiveAbilitySystem(empty);
    REQUIRE(game.SendReady(empty) && game.Settle());
    CHECK(game.HasKit(empty, Game::Power));
    REQUIRE(game.Reach("Fish", State::Loaded));
    CHECK(game.KitCount(cart) == 0 && game.KitCount(empty) == 0);
    CHECK(logs.IsQuiet());
}

// 능력 컴포넌트가 바뀌면 옛것에서 거두고 새것에 준다.
TEST(AbilityFeature_FollowsTheAbilitySystem) {
    GameFeatureLogs logs("AbilityFeatures");
    Game game("abilityswap");
    REQUIRE(game.AddAbilityFeature("Fish", Game::For<TestAbilityOwnerActor>(Game::Power)));
    REQUIRE(game.Start({.play = true}) && game.Activate("Fish"));
    World& world = game.Current();
    RemoteOwner owner(game);
    owner.Use(0);
    REQUIRE(game.Extensions().AddReceiver(world, owner.actor) && game.Settle());
    CHECK(game.HasKit(owner.bodies[0], Game::Power) && game.KitCount(owner.bodies[1]) == 0);
    // 알리기 전에는 그대로다.
    owner.Use(1);
    REQUIRE(game.Settle());
    CHECK(game.HasKit(owner.bodies[0], Game::Power));
    REQUIRE(game.SendReady(owner.actor) && game.Settle());
    CHECK(game.KitCount(owner.bodies[0]) == 0 && game.HasKit(owner.bodies[1], Game::Power));
    // 잠깐 없어진 것으로는 거두지 않는다.
    owner.Set({});
    REQUIRE(game.SendReady(owner.actor) && game.Settle());
    CHECK(game.HasKit(owner.bodies[1], Game::Power));
    REQUIRE(game.Extensions().RemoveReceiver(world, owner.actor));
    CHECK(game.KitCount(owner.bodies[1]) == 0);
    CHECK(logs.IsQuiet());
}

// Pawn이 PlayerState와 늦게 이어지는 것과 같다. 이어진 뒤에 알리면 받는다.
TEST(AbilityFeature_WaitsForTheLink) {
    GameFeatureLogs logs("AbilityFeatures");
    Game game("abilitylink");
    REQUIRE(game.AddAbilityFeature("Fish", Game::For<TestAbilityOwnerActor>(Game::Power)));
    REQUIRE(game.Start({.play = true}) && game.Activate("Fish"));
    RemoteOwner owner(game);
    REQUIRE(game.Extensions().AddReceiver(game.Current(), owner.actor) && game.Settle());
    CHECK(game.KitCount(owner.bodies[0]) == 0);
    owner.Use(0);
    REQUIRE(game.SendReady(owner.actor) && game.Settle());
    CHECK(game.HasKit(owner.bodies[0], Game::Power) && logs.IsQuiet());
}

// 능력을 쓰던 Actor가 바뀌어도 한 벌이다. 뺐다가 다시 주지 않고 새 Actor가 이어 갖는다.
TEST(AbilityFeature_NextActorTakesOver) {
    GameFeatureLogs logs("AbilityFeatures");
    for (const bool isDestroyed : {true, false}) {
        Game game("abilitynext");
        REQUIRE(game.AddAbilityFeature("Fish", Game::For<TestAbilityOwnerActor>(Game::Power)));
        REQUIRE(game.Start({.play = true}) && game.Activate("Fish"));
        World& world = game.Current();
        RemoteOwner first(game);
        const ObjectHandle body = first.bodies[0];
        first.Use(0);
        REQUIRE(game.Extensions().AddReceiver(world, first.actor) && game.Settle());
        REQUIRE(game.HasKit(body, Game::Power));
        Array<AbilityKitHandle> before(game.disk.env.allocator);
        REQUIRE(game.FindAbilities(body)->GivenKits(before));

        // 수신을 그만두는 것을 잊었다.
        if (isDestroyed) {
            REQUIRE(world.DestroyActor(first.actor));
        } else {
            first.Set({});
        }

        const ObjectHandle second = game.Spawn<TestAbilityOwnerActor>();
        RemoteOwner::Link(game, second, first.systems[0]);
        REQUIRE(game.Extensions().AddReceiver(world, second) && game.Settle());
        CHECK(game.HasKit(body, Game::Power) && game.FindAbilities(body)->HasKit(before[0]));
        // 넘겨준 쪽이 떠나도 그대로다.
        if (!isDestroyed) {
            REQUIRE(game.Extensions().RemoveReceiver(world, first.actor));
            CHECK(game.HasKit(body, Game::Power));
        }

        REQUIRE(game.Extensions().RemoveReceiver(world, second));
        CHECK(game.KitCount(body) == 0);
    }

    CHECK(logs.IsQuiet());
}

// 떠난 Actor가 둘이면 하나는 이어 갖고 나머지는 거둔다.
TEST(AbilityFeature_NextActorLeavesOneOfMany) {
    GameFeatureLogs logs("AbilityFeatures");
    Game game("abilitymany");
    REQUIRE(game.AddAbilityFeature("Fish", Game::For<TestAbilityOwnerActor>(Game::Power)));
    REQUIRE(game.Start({.play = true}) && game.Activate("Fish"));
    World& world = game.Current();
    RemoteOwner first(game);
    const ObjectHandle body = first.bodies[0];
    first.Use(0);
    const ObjectHandle second = game.Spawn<TestAbilityOwnerActor>();
    RemoteOwner::Link(game, second, first.systems[0]);
    REQUIRE(game.Extensions().AddReceiver(world, first.actor));
    REQUIRE(game.Extensions().AddReceiver(world, second) && game.Settle());
    REQUIRE(game.KitCount(body) == 2);
    REQUIRE(world.DestroyActor(first.actor) && world.DestroyActor(second));
    const ObjectHandle third = game.Spawn<TestAbilityOwnerActor>();
    RemoteOwner::Link(game, third, first.systems[0]);
    REQUIRE(game.Extensions().AddReceiver(world, third) && game.Settle());
    CHECK(game.KitCount(body) == 1 && game.HasKit(body, Game::Power));
    REQUIRE(game.Extensions().RemoveReceiver(world, third));
    CHECK(game.KitCount(body) == 0 && logs.IsQuiet());
}

// 두 Actor가 한 능력 컴포넌트를 함께 쓰는 동안에는 저마다 받는다.
TEST(AbilityFeature_SharedSystemsReceiveTwice) {
    Game game("abilityboth");
    REQUIRE(game.AddAbilityFeature("Fish", Game::For<TestAbilityOwnerActor>(Game::Power)));
    REQUIRE(game.Start({.play = true}) && game.Activate("Fish"));
    World& world = game.Current();
    RemoteOwner first(game);
    first.Use(0);
    const ObjectHandle second = game.Spawn<TestAbilityOwnerActor>();
    RemoteOwner::Link(game, second, first.systems[0]);
    REQUIRE(game.Extensions().AddReceiver(world, first.actor));
    REQUIRE(game.Extensions().AddReceiver(world, second) && game.Settle());
    CHECK(game.KitCount(first.bodies[0]) == 2);
    REQUIRE(game.Extensions().RemoveReceiver(world, first.actor));
    CHECK(game.HasKit(first.bodies[0], Game::Power));
    REQUIRE(game.Reach("Fish", State::Loaded));
    CHECK(game.KitCount(first.bodies[0]) == 0);
}

// 받은 Actor가 사라져도 다른 Actor의 컴포넌트에 준 것은 기능을 끌 때 거둔다.
TEST(AbilityFeature_TakesFromAComponentThatStays) {
    Game game("abilitystays");
    REQUIRE(game.AddAbilityFeature("Fish", Game::For<TestAbilityOwnerActor>(Game::Power)));
    REQUIRE(game.Start({.play = true}) && game.Activate("Fish"));
    World& world = game.Current();
    RemoteOwner owner(game);
    owner.Use(0);
    REQUIRE(game.Extensions().AddReceiver(world, owner.actor) && game.Settle());
    REQUIRE(game.HasKit(owner.bodies[0], Game::Power));
    // 수신을 그만두는 것을 잊은 Actor다.
    REQUIRE(world.DestroyActor(owner.actor) && game.Settle() && !world.HasActor(owner.actor));
    REQUIRE(game.Reach("Fish", State::Loaded));
    CHECK(game.KitCount(owner.bodies[0]) == 0);
}

// 그런 기록이 쌓이면 기능을 끄기 전에도 거둔다.
TEST(AbilityFeature_ForgetsManyActorsThatAreGone) {
    constexpr usize GoneActors = 15;
    Game game("abilityprune");
    REQUIRE(game.AddAbilityFeature("Fish", Game::For<TestAbilityOwnerActor>(Game::Power)));
    REQUIRE(game.Start({.play = true}) && game.Activate("Fish"));
    World& world = game.Current();
    ObjectHandle bodies[GoneActors + 1];
    ObjectHandle owners[GoneActors + 1];
    for (usize index = 0; index <= GoneActors; ++index) {
        bodies[index] = game.Spawn<RockActor>();
        owners[index] = game.Spawn<TestAbilityOwnerActor>();
        RemoteOwner::Link(game, owners[index], game.GiveAbilitySystem(bodies[index]));
    }

    for (usize index = 0; index < GoneActors; ++index) {
        REQUIRE(game.Extensions().AddReceiver(world, owners[index]));
    }

    REQUIRE(game.Settle());
    for (usize index = 0; index < GoneActors; ++index) {
        REQUIRE(game.HasKit(bodies[index], Game::Power) && world.DestroyActor(owners[index]));
    }

    REQUIRE(game.Settle() && game.HasKit(bodies[0], Game::Power));
    REQUIRE(game.Extensions().AddReceiver(world, owners[GoneActors]) && game.Settle());
    for (usize index = 0; index < GoneActors; ++index) {
        CHECK(game.KitCount(bodies[index]) == 0);
    }

    CHECK(game.HasKit(bodies[GoneActors], Game::Power));
}

// --- 맵과 모드 ---

// 시작 때 켜는 기능이다. 새 맵의 Actor도 받는다.
TEST(AbilityFeature_EveryMap) {
    const HeroAbilities abilities;
    Game game("abilitymaps");
    REQUIRE(game.AddAbilityFeature("Fish", Game::For<HeroActor>(Game::Power), "Active"));
    ObjectHandle hero;
    game.Populate([&hero](World& world) noexcept {
        auto spawned = world.SpawnActor(ObjectTypeIdOf<HeroActor>());
        REQUIRE(spawned);
        hero = spawned.Value();
    });
    REQUIRE(game.Start({.warm = false, .play = true}) && game.Settle());
    CHECK(game.HasKit(hero, Game::Power));
    REQUIRE(game.OpenNext() && game.Settle());
    CHECK(game.HasKit(hero, Game::Power));
    REQUIRE(game.Reach("Fish", State::Loaded));
    CHECK(game.KitCount(hero) == 0);
}

// 게임 규칙을 정하는 World에서만 준다. 전용 서버는 Server bundle로 에셋을 미리 올린다.
TEST(AbilityFeature_OnlyWithAuthority) {
    for (const NetMode mode : {NetMode::DedicatedServer, NetMode::Client}) {
        GameFeatureLogs logs("AbilityFeatures");
        const HeroAbilities abilities;
        const bool isServer = mode == NetMode::DedicatedServer;
        Game game("abilitymode");
        REQUIRE(game.AddAbilityFeature("Fish", Game::For<HeroActor>(Game::Power), "Active"));
        game.game.netMode = mode;
        REQUIRE(game.Start(
            {.target = isServer ? DescriptorTargetType::Server : DescriptorTargetType::Client,
             .warm = false,
             .play = true}));
        REQUIRE(game.BeginReplicatedPlay());
        const ObjectHandle hero = game.Spawn<HeroActor>();
        REQUIRE(!hero.IsNull() && game.Settle());
        REQUIRE(game.FindAbilities(hero) != nullptr);
        CHECK(game.KitCount(hero) == (isServer ? 1u : 0u));
        CHECK(game.Reach("Fish", State::Loaded) && game.KitCount(hero) == 0);
        CHECK(logs.IsQuiet());
    }
}

// --- 다시 읽기와 저장 ---

// 타입을 다시 읽어 새 객체가 된 컴포넌트는 받은 것을 잃는다. 다음 프레임에 다시 준다.
TEST(AbilityFeature_GivesAgainAfterRegeneration) {
    GameFeatureLogs logs("AbilityFeatures");
    Game game("abilityregen");
    REQUIRE(game.AddAbilityFeature("Fish", Game::For<CartActor>(Game::Power)));
    REQUIRE(game.Start({.play = true}) && game.Activate("Fish"));
    const ObjectHandle old = game.Spawn<CartActor>();
    const ObjectHandle oldSystem = game.GiveAbilitySystem(old);
    REQUIRE(game.SendReady(old) && game.Settle() && game.HasKit(old, Game::Power));
    const auto fresh =
        Regenerate(game.Current(), game.disk.env.allocator, old, oldSystem, []() noexcept {});
    REQUIRE(fresh);
    const ObjectHandle cart = fresh.Value();
    CHECK(game.KitCount(cart) == 0);
    REQUIRE(game.Settle());
    CHECK(game.HasKit(cart, Game::Power) && game.Strength(cart) == Game::PowerStrength);
    REQUIRE(game.SendReady(cart) && game.Settle());
    CHECK(game.HasKit(cart, Game::Power));
    REQUIRE(game.Reach("Fish", State::Loaded));
    CHECK(game.KitCount(cart) == 0);
    CHECK(logs.IsQuiet());
}

// 다른 Actor의 능력 컴포넌트가 새 객체가 되어도 다시 준다.
TEST(AbilityFeature_GivesAgainToARemoteSystem) {
    GameFeatureLogs logs("AbilityFeatures");
    Game game("abilityregenremote");
    REQUIRE(game.AddAbilityFeature("Fish", Game::For<TestAbilityOwnerActor>(Game::Power)));
    REQUIRE(game.Start({.play = true}) && game.Activate("Fish"));
    World& world = game.Current();
    RemoteOwner owner(game);
    owner.Use(0);
    REQUIRE(game.Extensions().AddReceiver(world, owner.actor) && game.Settle());
    REQUIRE(game.HasKit(owner.bodies[0], Game::Power));
    const auto fresh = Regenerate(world, game.disk.env.allocator, owner.bodies[0], owner.systems[0],
                                  []() noexcept {});
    REQUIRE(fresh);
    owner.Set(FindAbilitySystem(world, fresh.Value()));
    REQUIRE(game.Settle());
    CHECK(game.HasKit(fresh.Value(), Game::Power));
    REQUIRE(game.Extensions().RemoveReceiver(world, owner.actor));
    CHECK(game.KitCount(fresh.Value()) == 0 && logs.IsQuiet());
}

// 기능이 준 것은 저장하지 않는다. 불러와도 한 벌이고, 끄면 거둔다.
TEST(AbilityFeature_IsNotSaved) {
    const HeroAbilities abilities;
    Game game("abilitysave");
    REQUIRE(game.AddAbilityFeature("Fish", Game::For<HeroActor>(Game::Power)));
    REQUIRE(game.Start({.play = true}) && game.Activate("Fish"));
    const ObjectHandle hero = game.Spawn<HeroActor>();
    REQUIRE(game.Settle() && game.HasKit(hero, Game::Power));
    AbilitySystemComponent& system = *game.FindAbilities(hero);
    const auto saved = system.SaveState();
    REQUIRE(saved);
    CHECK(saved.Value().kits.IsEmpty() && saved.Value().attributes.IsEmpty());
    const auto lease = system.PreloadState(saved.Value());
    REQUIRE(lease && game.Settle());
    const auto restored = system.RestoreState(saved.Value(), lease.Value());
    REQUIRE(restored);
    CHECK(restored.Value().IsClean() && game.HasKit(hero, Game::Power));
    REQUIRE(game.Reach("Fish", State::Loaded));
    CHECK(game.KitCount(hero) == 0 && game.Strength(hero) == 0.0f);
}

// --- 도는 게임 코드와 실패 ---

// 받는 가운데 수신을 그만두면 받던 것까지 거두고 나머지는 주지 않는다.
TEST(AbilityFeature_ActorMayLeaveWhileReceiving) {
    GameFeatureLogs logs("AbilityFeatures");
    Game game("abilityleave");
    REQUIRE(game.AddAbilityFeature("Fish",
                                   Game::For<TestAbilityOwnerActor>(Game::Blessing, Game::Power)));
    REQUIRE(game.Start({.play = true}) && game.Activate("Fish"));
    World& world = game.Current();
    RemoteOwner owner(game);
    owner.Use(0);
    REQUIRE(game.Settle());
    AbilitySystemComponent& system = *game.FindAbilities(owner.bodies[0]);
    uint32 applied = 0;
    auto watcher = AbilitySystemComponent::EffectWatcher::TryCreate(
        game.disk.env.allocator, [&](const AbilityEffectEvent& event) noexcept {
            if (event.kind == AbilityEffectEventKind::Applied) {
                ++applied;
                CHECK(game.Extensions().RemoveReceiver(world, owner.actor));
            }
        });
    REQUIRE(watcher);
    auto watch = system.WatchEffects(Move(watcher.Value()));
    REQUIRE(watch);
    REQUIRE(game.Extensions().AddReceiver(world, owner.actor));
    CHECK(applied == 1 && game.KitCount(owner.bodies[0]) == 0);
    REQUIRE(game.Settle());
    CHECK(game.KitCount(owner.bodies[0]) == 0 && game.Strength(owner.bodies[0]) == 0.0f);
    // 다음에는 모두 받는다.
    watch.Value().Reset();
    REQUIRE(game.Extensions().AddReceiver(world, owner.actor) && game.Settle());
    const uint64 both[] = {Game::Blessing, Game::Power};
    CHECK(game.HasKits(owner.bodies[0], both));
    CHECK(logs.IsQuiet());
}

// 능력 컴포넌트가 상태를 바꾸는 가운데 오간 Actor는 다음 프레임에 이어서 한다.
TEST(AbilityFeature_WaitsWhileTheSystemIsBusy) {
    GameFeatureLogs logs("AbilityFeatures");
    Game game("abilitybusy");
    REQUIRE(
        game.AddAbilityFeature("Fish", Game::For<TestAbilityOwnerActor>(Game::Power, Game::Guard)));
    REQUIRE(game.Start({.play = true}) && game.Activate("Fish"));
    World& world = game.Current();
    RemoteOwner owner(game);
    owner.Use(0);
    const ObjectHandle body = owner.bodies[0];
    SoftObjectRef<AbilityKit> blessing(game.disk.env.allocator);
    REQUIRE(blessing.TryAssign(asset_test::FixedId(Game::Blessing), ""));
    REQUIRE(game.Settle());
    AbilitySystemComponent& system = *game.FindAbilities(body);
    REQUIRE(system.GiveKit(blessing) && game.Settle());
    REQUIRE(game.Extensions().AddReceiver(world, owner.actor) && game.Settle());
    const uint64 all[] = {Game::Blessing, Game::Power, Game::Guard};
    REQUIRE(game.HasKits(body, all));
    const auto saved = system.SaveState();
    REQUIRE(saved);
    const auto lease = system.PreloadState(saved.Value());
    REQUIRE(lease && game.Settle());

    struct Step {
        bool leaves = false;
        bool comes = false;
        // 복구가 끝난 때와 그 뒤에 받아 둔 것의 수다.
        usize atOnce = 0;
        usize later = 0;
    };

    const Step steps[] = {{.leaves = true, .atOnce = 3, .later = 1},
                          {.comes = true, .atOnce = 1, .later = 3},
                          {.leaves = true, .comes = true, .atOnce = 3, .later = 3}};
    for (const Step& step : steps) {
        uint32 removed = 0;
        auto watcher = AbilitySystemComponent::EffectWatcher::TryCreate(
            game.disk.env.allocator, [&](const AbilityEffectEvent& event) noexcept {
                // 복구하며 축복의 효과를 떼는 때다.
                if (event.kind != AbilityEffectEventKind::Removed) {
                    return;
                }

                ++removed;
                if (step.leaves) {
                    CHECK(game.Extensions().RemoveReceiver(world, owner.actor));
                }

                if (step.comes) {
                    CHECK(game.Extensions().AddReceiver(world, owner.actor));
                }
            });
        REQUIRE(watcher);
        auto watch = system.WatchEffects(Move(watcher.Value()));
        REQUIRE(watch);
        CHECK(system.RestoreState(saved.Value(), lease.Value()) && removed == 1);
        CHECK(game.KitCount(body) == step.atOnce);
        watch.Value().Reset();
        REQUIRE(game.Settle());
        CHECK(game.KitCount(body) == step.later);
    }

    CHECK(game.HasKits(body, all) && logs.IsQuiet());
    REQUIRE(game.Reach("Fish", State::Loaded));
    CHECK(game.HasKit(body, Game::Blessing) && game.Strength(body) == 0.0f);
}

// 없는 AbilityKit은 알리고 나머지는 준다.
TEST(AbilityFeature_ReportsAMissingKit) {
    GameFeatureLogs logs("AbilityFeatures");
    const HeroAbilities abilities;
    Game game("abilitymissing");
    REQUIRE(game.AddAbilityFeature("Fish", Game::For<HeroActor>(Game::Missing, Game::Power)));
    REQUIRE(game.Start({.play = true}));
    const ObjectHandle hero = game.Spawn<HeroActor>();
    REQUIRE(game.Activate("Fish"));
    CHECK(game.HasKit(hero, Game::Power));
    logs.Pump();
    CHECK(logs.text.Count("Warning: Fish: ability entry 0 could not read the kit") == 1);
    CHECK(logs.text.Count("Error: Fish: ability entry 0: Actor #") == 1);
    CHECK(logs.text.Count("could not receive the kit") == 1);
    CHECK(logs.text.Count("(NotFound)") == 2);
    logs.text.Clear();
    REQUIRE(game.Reach("Fish", State::Loaded));
    CHECK(game.KitCount(hero) == 0 && logs.IsQuiet());
}

// 켜는 길의 할당을 하나씩 실패시킨다. 덜 줄 수는 있어도 끄면 아무것도 남지 않는다.
TEST(AbilityFeature_SurvivesAllocationFailure) {
    constexpr uint32 RoundFrames = 8;
    constexpr uint64 MaxAttempts = 2000;
    SystemAllocator allocator;
    test::NFailAllocator failing(allocator);
    const HeroAbilities abilities;
    Game game("abilitymemory");
    REQUIRE(game.AddAbilityFeature("Fish", Game::For<HeroActor>(Game::Power, Game::Blessing)));
    REQUIRE(game.Start({.allocator = &failing, .play = true}));
    const ObjectHandle hero = game.Spawn<HeroActor>();
    REQUIRE(game.Settle());
    uint64 incomplete = 0;
    bool finished = false;
    for (uint64 attempt = 1; attempt < MaxAttempts && !finished; ++attempt) {
        REQUIRE(game.Reach("Fish", State::Loaded) && game.KitCount(hero) == 0);
        REQUIRE(game.features->SetTargetState("Fish", State::Active));
        failing.FailOnAttempt(attempt);
        game.engine->GetSubsystem<EngineAssetsSubsystem>()->OnFrameBegin(*game.engine);
        game.features->OnFrameBegin(*game.engine);
        finished = failing.Attempts() < attempt;
        failing.DisableFailure();
        REQUIRE(game.Frame(RoundFrames));
        const uint64 both[] = {Game::Power, Game::Blessing};
        const bool hasAll = game.HasKits(hero, both);
        incomplete += hasAll ? 0 : 1;
        CHECK(hasAll || !finished);
    }

    CHECK(finished && incomplete != 0);
    REQUIRE(game.Reach("Fish", State::Loaded));
    CHECK(game.KitCount(hero) == 0 && game.Strength(hero) == 0.0f);
}

} // namespace ability_feature_tests_file
