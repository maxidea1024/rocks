#include "AbilityListTestSupport.h"
#include "AbilityPreloadTestSupport.h"

#include <Abilities/EffectGrantedTags.generated.h>
#include <Abilities/EffectGrantedTags.h>
#include <Base/InitializerList.h>

// 에셋으로 준 능력과 처음 능력이다(Docs/Design/Abilities 6.3절).
namespace rocks::test {

namespace ability_grant_preload_tests_file {

namespace {

using ability_test::AbilityJournal;
using ability_test::AbilityLogs;
using ability_test::AddAbilities;
using ability_test::PreloadScene;
using ability_test::SetSpec;
using ability_test::StartingSpec;
using ability_test::TestAbility;
using ability_test::TestAbilityCall;
using ability_test::TestAbilityProbe;
using ability_test::TestVitalsSet;

// 매니페스트에 없는 에셋이다.
constexpr uint64 MissingPackage = 0x3f;

// 쿠킹한 능력과 효과를 읽는 World이고, 능력의 기록이다.
struct GrantPreloadScene : PreloadScene {
    GrantPreloadScene() noexcept : journal(world.system) {
        auto heard = decltype(probe.onCall)::TryCreate(
            world.system,
            [this](TestAbilityCall call, const TestAbility& ability, bool cancelled) noexcept {
                journal.Add(call, ability, cancelled);
            });
        if (!heard) {
            platform::Fatal("Test function could not be made");
        }

        probe.onCall = Move(heard.Value());
    }

    ~GrantPreloadScene() {
        recording.Reset();
        EndWorld();
    }

    void Record(ObjectHandle component) noexcept {
        auto made = AbilitySystemComponent::AbilityWatcher::TryCreate(
            world.system, [this](const AbilityEvent& event) noexcept { journal.Add(event); });
        if (!made) {
            platform::Fatal("Test watcher could not be made");
        }

        auto watch = world.Abilities(component).WatchAbilities(Move(made.Value()));
        if (!watch) {
            platform::Fatal("Test watcher could not be added");
        }

        recording = Move(watch.Value());
    }

    SoftObjectRef<AbilityDefinition> Ability(AssetId asset, StringView path = {}) noexcept {
        SoftObjectRef<AbilityDefinition> ref(world.system);
        if (!ref.TryAssign(asset, path)) {
            platform::Fatal("Test asset reference could not be made");
        }

        return ref;
    }

    TestAbilityProbe probe;
    AbilityJournal journal;
    AbilityWatchHandle recording;
};

} // namespace

TEST(AbilityGrantPreload_WaitsForTheAsset) {
    GrantPreloadScene scene;
    (void)scene.assets.Definition();
    scene.Publish();
    const ObjectHandle component = scene.world.MakeWith<TestVitalsSet>();
    AbilitySystemComponent& abilities = scene.world.Abilities(component);
    scene.Record(component);
    const auto given = abilities.GiveAbility(scene.Ability(PreloadScene::Id(1)), 2.0f);
    REQUIRE(given);
    const AbilityHandle ability = given.Value();
    // handle은 바로 준다.
    CHECK(abilities.HasAbility(ability) && abilities.AbilityData(ability) == nullptr);
    CHECK(abilities.AbilityObject(ability).IsNull());
    CHECK(abilities.AbilityLevel(ability).ValueOr(0.0f) == 2.0f);
    const auto early = abilities.TryActivate(ability);
    CHECK(early && early.Value().failure == AbilityFailure::NotReady);
    const auto asked = abilities.CanActivate(ability);
    CHECK(asked && asked.Value() == AbilityFailure::NotReady);
    CHECK(!abilities.CooldownRemaining(ability).HasValue());
    CHECK(abilities.CancelAbility(ability).Value() == 0);
    CHECK(scene.journal.Took("Failed1NotReady"));
    scene.Settle();
    CHECK(scene.journal.Took("granted1 Granted1") && abilities.AbilityData(ability) != nullptr);
    const auto activated = abilities.TryActivate(ability);
    CHECK(activated && activated.Value().IsStarted());

    // 이미 읽은 능력은 바로 받는다.
    const auto second = abilities.GiveAbility(scene.Ability(PreloadScene::Id(1)));
    REQUIRE(second);
    CHECK(scene.journal.Took("can1 Activated1 activate1 granted2 Granted2"));
    CHECK(abilities.AbilityData(second.Value()) == abilities.AbilityData(ability));
}

TEST(AbilityGrantPreload_RefusesWrongReferences) {
    GrantPreloadScene scene;
    (void)scene.assets.Definition();
    (void)scene.AddMaxHealth(10.0f, EffectDurationPolicy::Infinite);
    scene.Publish();
    AbilitySystemComponent& abilities =
        scene.world.Abilities(scene.world.MakeWith<TestVitalsSet>());
    CHECK(abilities.GiveAbility(scene.Ability({})).Error() == ErrorCode::InvalidArgument);
    CHECK(abilities.GiveAbility(scene.Ability(PreloadScene::Id(1), "Sub")).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(abilities.GiveAbility(scene.Ability(PreloadScene::Id(MissingPackage))).Error() ==
          ErrorCode::NotFound);
}

// 읽지 못하면 Error를 남기고 뺀다. Granted 없이 Removed만 온다.
TEST(AbilityGrantPreload_DropsWhatCannotLoad) {
    GrantPreloadScene scene;
    AbilityLogs logs;
    scene.assets.EditDefinition(scene.assets.Definition()).ability = {};
    (void)scene.AddMaxHealth(10.0f, EffectDurationPolicy::Infinite);
    scene.Publish();
    const ObjectHandle component = scene.world.MakeWith<TestVitalsSet>();
    AbilitySystemComponent& abilities = scene.world.Abilities(component);
    scene.Record(component);
    const auto broken = abilities.GiveAbility(scene.Ability(PreloadScene::Id(1)));
    // 타입이 다른 에셋은 읽고 나서 안다.
    const auto effect = abilities.GiveAbility(scene.Ability(PreloadScene::Id(2)));
    REQUIRE(broken && effect);
    scene.Settle();
    CHECK(!abilities.HasAbility(broken.Value()) && !abilities.HasAbility(effect.Value()));
    CHECK(scene.journal.Took("Removed1 Removed2"));
    // 정의의 잘못 하나와, 에셋마다 저장소와 컴포넌트가 한 줄씩이다.
    CHECK(logs.Took(5, 0, "can't use Ability"));
}

TEST(AbilityGrantPreload_CanBeRemovedWhileReading) {
    GrantPreloadScene scene;
    (void)scene.assets.Definition();
    scene.Publish();
    const ObjectHandle component = scene.world.MakeWith<TestVitalsSet>();
    AbilitySystemComponent& abilities = scene.world.Abilities(component);
    scene.Record(component);
    const auto given = abilities.GiveAbility(scene.Ability(PreloadScene::Id(1)));
    REQUIRE(given);
    scene.BeginReading();
    REQUIRE(abilities.RemoveAbility(given.Value(), AbilityRemoval::WhenEnded));
    CHECK(scene.journal.Took("Removed1"));
    scene.cooked.io.hold = false;
    scene.cooked.io.Complete();
    scene.Settle();
    CHECK(scene.journal.Took(""));
}

TEST(AbilityGrantPreload_WorldMayEndWhileReading) {
    GrantPreloadScene scene;
    AbilityLogs logs;
    (void)scene.assets.Definition();
    scene.Publish();
    const ObjectHandle component = scene.world.MakeWith<TestVitalsSet>();
    scene.Record(component);
    REQUIRE(scene.world.Abilities(component).GiveAbility(scene.Ability(PreloadScene::Id(1))));
    scene.BeginReading();
    scene.EndWorld();
    // 늦게 온 답은 버린다.
    scene.Settle();
    CHECK(scene.journal.Took("Removed1") && logs.Took(0));
}

// 처음 효과를 건 뒤에 처음 능력을 준다. 모두 읽어야 컴포넌트가 시작한다.
TEST(AbilityStartingAbility_GivesOnceAtTheStart) {
    GrantPreloadScene scene;
    AbilityLogs logs;
    const ObjectHandle passive = scene.assets.Definition();
    scene.assets.EditDefinition(passive).passive = true;
    // 효과가 주는 태그가 있어야 시작한다.
    scene.assets.AddTag(scene.assets.EditDefinition(passive).activation.required, "Team");
    const ObjectHandle buff = scene.AddMaxHealth(50.0f, EffectDurationPolicy::Infinite);
    scene.assets.AddTag(scene.assets.AddRule<EffectGrantedTags>(buff).tags, "Team");
    (void)scene.assets.Definition();
    scene.Publish();
    const SetSpec vitals{TypeIdOf<TestVitalsSet>(), {}};
    const StartingSpec effects[] = {{PreloadScene::Id(2)}};
    const StartingSpec starting[] = {
        {PreloadScene::Id(1), 4.0f}, {PreloadScene::Id(MissingPackage)}, {PreloadScene::Id(3)}};
    const ObjectHandle component = AddAbilities(
        *scene.world.world, scene.world.Spawn(), Span<const SetSpec>(&vitals, 1),
        Span<const StartingSpec>(effects, 1), {}, Span<const StartingSpec>(starting, 3));
    CHECK(logs.Took(1, 0, "starts without Ability Definition"));
    AbilitySystemComponent& abilities = scene.world.Abilities(component);
    scene.Record(component);
    CHECK(abilities.StartingAbilities().Size() == 3 && !abilities.IsReadyToStart());
    REQUIRE(scene.world.Frame());
    CHECK(scene.journal.Took(""));
    scene.Settle();
    CHECK(abilities.IsReadyToStart() && scene.journal.Took(""));
    REQUIRE(scene.world.Frame());
    // 능력을 모두 받은 뒤에 스스로 시작하는 능력이 시작한다.
    CHECK(scene.journal.Took("granted1 Granted1 granted2 Granted2 can1 Activated1 activate1"));
    Array<AbilityHandle> all(scene.world.system);
    REQUIRE(abilities.GivenAbilities(all));
    REQUIRE(all.Size() == 2);
    CHECK(abilities.AbilityLevel(all[0]).ValueOr(0.0f) == 4.0f);
    REQUIRE(scene.world.Frame());
    CHECK(scene.journal.Took("") && logs.Took(0));
}

} // namespace ability_grant_preload_tests_file
} // namespace rocks::test
