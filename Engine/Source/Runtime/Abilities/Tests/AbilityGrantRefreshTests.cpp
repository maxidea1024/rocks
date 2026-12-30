#include "../Private/AbilityGrant.h"
#include "AbilityGrantPreloadTestSupport.h"

#include <Abilities/AbilityInputStart.h>
#include <Abilities/AbilityInstancing.h>
#include <Abilities/AbilityKitHandle.h>
#include <Abilities/EffectAbilityGrant.generated.h>
#include <Abilities/EffectAbilityGrant.h>
#include <Abilities/EffectGrantAbilities.generated.h>
#include <Abilities/EffectGrantAbilities.h>
#include <Abilities/EffectTagConditions.generated.h>
#include <Abilities/EffectTagConditions.h>
#include <Base/InitializerList.h>
#include <Core/Move.h>

// 다시 저장한 능력 정의를 이미 받은 능력이 따라가는 시험이다(Docs/Design/Abilities 3.7절).
namespace rocks::test {

namespace ability_grant_refresh_tests_file {

namespace {

using ability_test::AbilityLogs;
using ability_test::AssetVersion;
using ability_test::EffectScene;
using ability_test::GrantPreloadScene;
using ability_test::PreloadScene;
using ability_test::TestAbility;
using ability_test::TestAbilityCall;
using ability_test::TestVitalsSet;

// 시험하는 능력 정의의 순서다.
constexpr uint64 Dash = 1;
// 정의에 적지 않았을 때의 힘과, 다시 저장한 판의 힘이다.
constexpr int32 FirstPower = 1;
constexpr int32 NextPower = 7;
constexpr StringView DashTag = "Ability.Dash";
constexpr StringView HeavyTag = "Ability.Attack.Heavy";
constexpr StringView TeamTag = "Team";
constexpr StringView StunnedTag = "State.Stunned";
constexpr StringView InputTag = "Input.Dash";

void SetPower(EffectScene& assets, ObjectHandle definition, int32 power) noexcept {
    if (!assets.AddParameter(definition, "power", PropertyBagPropertyType::Int32)
             .SetInt64("power", power)) {
        platform::Fatal("Test parameter could not be set");
    }
}

// 힘이 power인 능력 정의의 판이다.
struct PowerVersion : AssetVersion {
    explicit PowerVersion(int32 power = NextPower) noexcept : definition(assets.Definition()) {
        SetPower(assets, definition, power);
    }

    AbilityDefinition& Data() noexcept {
        return assets.EditDefinition(definition);
    }

    ObjectHandle definition;
};

// 첫 패키지가 능력 정의이고, 다시 저장할 수 있는 장면이다.
struct AbilityRefreshScene : GrantPreloadScene {
    AbilityRefreshScene() noexcept : definition(assets.Definition()) {
        cooked.refreshable = true;
    }

    ~AbilityRefreshScene() {
        probe.hook.Reset();
        recording.Reset();
        EndWorld();
    }

    AbilityDefinition& Data() noexcept {
        return assets.EditDefinition(definition);
    }

    // 에셋을 내고 능력 컴포넌트를 시작한다.
    void Begin() noexcept {
        Publish();
        component = world.MakeWith<TestVitalsSet>();
        Record(component);
        Tick();
    }

    void Tick() noexcept {
        if (!world.Frame()) {
            platform::Fatal("Test world could not tick");
        }
    }

    AbilitySystemComponent& Abilities() noexcept {
        return world.Abilities(component);
    }

    // 능력을 주고 다 읽게 한다.
    AbilityHandle Give(float level = 1.0f, const AbilityGrantOptions& options = {}) noexcept {
        const auto given = Abilities().GiveAbility(Ability(Id(Dash)), level, options);
        if (!given) {
            platform::Fatal("Test ability could not be given");
        }

        Settle();
        journal.Clear();
        return given.Value();
    }

    bool Started(const AbilityHandle& ability) noexcept {
        const auto activated = Abilities().TryActivate(ability);
        return activated && activated.Value().IsStarted();
    }

    // order번째 에셋을 version으로 다시 저장하고, 컴포넌트가 새 판을 보게 한다.
    void Follow(AssetVersion& version, uint64 order = Dash) noexcept {
        version.Refresh(*this, order);
        Tick();
    }

    ObjectHandle Handle(const AbilityHandle& ability) noexcept {
        return Abilities().AbilityObject(ability);
    }

    TestAbility& Object(const AbilityHandle& ability) noexcept {
        return world.Get<TestAbility>(Handle(ability));
    }

    bool HasTag(const AbilityHandle& ability, StringView tag) noexcept {
        const detail::AbilityGrant* const grant =
            world.State(component).Abilities().Find(ability.serial);
        return grant != nullptr && grant->tags.Has(world.Tag(tag));
    }

    template <class Function>
    void OnCall(Function function) noexcept {
        auto made = decltype(probe.hook)::TryCreate(world.system, Move(function));
        if (!made) {
            platform::Fatal("Test function could not be made");
        }

        probe.hook = Move(made.Value());
    }

    void LeaveNow() noexcept {
        if (!world.world->DestroyComponent(component) || !world.world->Settle()) {
            platform::Fatal("Test component did not leave the World");
        }
    }

    ObjectHandle definition;
    ObjectHandle component;
};

} // namespace

// 돌지 않는 능력은 바로 새 객체가 된다. 받을 때 정한 것은 그대로다.
TEST(AbilityGrantRefresh_IdleAbilityGetsANewObject) {
    PowerVersion next;
    next.assets.AddTag(next.Data().abilityTags, HeavyTag);
    AbilityRefreshScene scene;
    AbilityLogs logs;
    scene.assets.AddTag(scene.Data().abilityTags, DashTag);
    scene.Begin();
    const tags::TagId team = scene.world.Tag(TeamTag);
    const AbilityHandle ability =
        scene.Give(3.0f, {.dynamicTags = Span<const tags::TagId>(&team, 1)});
    const ObjectHandle old = scene.Handle(ability);
    CHECK(scene.Object(ability).power == FirstPower && scene.HasTag(ability, DashTag));

    scene.Follow(next);
    // 받은 목록은 그대로라 Removed와 Granted를 알리지 않는다.
    CHECK(scene.journal.Took("removed1 granted1"));
    CHECK(!(scene.Handle(ability) == old) && scene.Object(ability).power == NextPower);
    CHECK(scene.HasTag(ability, HeavyTag) && scene.HasTag(ability, TeamTag));
    CHECK(!scene.HasTag(ability, DashTag));
    CHECK(scene.Abilities().AbilityLevel(ability).ValueOr(0.0f) == 3.0f);
    CHECK(scene.Started(ability) && scene.journal.Took("can1 Activated1 activate1"));
    CHECK(scene.Object(ability).End() && logs.Took(0));

    // 바뀐 것이 없으면 다시 만들지 않는다.
    scene.journal.Clear();
    scene.Tick();
    CHECK(scene.journal.Took(""));
}

TEST(AbilityGrantRefresh_RunningAbilityChangesWhenItEnds) {
    PowerVersion next;
    PowerVersion last(NextPower + 1);
    AbilityRefreshScene scene;
    scene.Begin();
    const AbilityHandle ability = scene.Give();
    REQUIRE(scene.Started(ability));
    scene.journal.Clear();
    const ObjectHandle old = scene.Handle(ability);
    scene.Follow(next);
    CHECK(scene.journal.Took("") && scene.Handle(ability) == old);
    CHECK(scene.Object(ability).power == FirstPower);

    // 도는 동안 또 저장하면 마지막 것이 된다.
    scene.Follow(last);
    REQUIRE(scene.Object(ability).End());
    CHECK(scene.journal.Took("end1 Ended1 removed1 granted1"));
    CHECK(scene.Object(ability).power == NextPower + 1);
}

TEST(AbilityGrantRefresh_WaitsForEveryExecution) {
    PowerVersion next;
    next.Data().instancing = AbilityInstancing::PerExecution;
    AbilityRefreshScene scene;
    scene.Data().instancing = AbilityInstancing::PerExecution;
    scene.Begin();
    const AbilityHandle ability = scene.Give();
    TestAbility* runs[2] = {};
    usize count = 0;
    scene.OnCall([&](TestAbilityCall call, TestAbility& object) noexcept {
        if (call == TestAbilityCall::Activate && count < 2) {
            runs[count++] = &object;
        }
    });
    REQUIRE(scene.Started(ability) && scene.Started(ability) && count == 2);
    scene.Follow(next);
    scene.journal.Clear();
    REQUIRE(runs[0]->End());
    CHECK(scene.journal.Took("end1 Ended1") && scene.Object(ability).power == FirstPower);
    REQUIRE(runs[1]->End());
    CHECK(scene.journal.Took("end1 Ended1 removed1 granted1"));
    CHECK(scene.Object(ability).power == NextPower);
}

// 스스로 시작하는 능력은 새 객체로 다시 시작한다.
TEST(AbilityGrantRefresh_PassiveStartsAgain) {
    PowerVersion next;
    next.Data().passive = true;
    AbilityRefreshScene scene;
    scene.Data().passive = true;
    scene.Begin();
    const AbilityHandle ability = scene.Give();
    REQUIRE(scene.Abilities().IsAbilityActive(ability));
    scene.Follow(next);
    CHECK(scene.journal.Took(""));
    REQUIRE(scene.Object(ability).End());
    CHECK(scene.journal.Took("end1 Ended1 removed1 granted1 can1 Activated1 activate1"));
    CHECK(scene.Object(ability).power == NextPower);
}

// 눌려 있던 입력은 그대로 눌린 것이다.
TEST(AbilityGrantRefresh_KeepsThePressedInput) {
    PowerVersion next;
    next.Data().inputStart = AbilityInputStart::WhileHeld;
    AbilityRefreshScene scene;
    scene.Data().inputStart = AbilityInputStart::WhileHeld;
    scene.Begin();
    const tags::TagId input = scene.world.Tag(InputTag);
    const AbilityHandle ability = scene.Give(1.0f, {.inputTag = input});
    REQUIRE(scene.Abilities().PressInput(input));
    REQUIRE(scene.Abilities().IsAbilityActive(ability));
    scene.Follow(next);
    scene.journal.Clear();
    REQUIRE(scene.Object(ability).End());
    CHECK(scene.journal.Took("end1 Ended1 removed1 granted1"));
    scene.Tick();
    CHECK(scene.Abilities().IsAbilityActive(ability));
    CHECK(scene.Object(ability).power == NextPower);
    scene.journal.Clear();
    REQUIRE(scene.Abilities().ReleaseInput(input));
    CHECK(scene.journal.Took("release1"));
}

// 바뀌는 가운데 능력이 스스로를 시작시키거나 뺀다.
TEST(AbilityGrantRefresh_CallsMayUseTheAbility) {
    const struct {
        TestAbilityCall call;
        bool removes;
        const char* journal;
    } cases[] = {
        {TestAbilityCall::Removed, false, "removed1 Failed1NotReady granted1"},
        {TestAbilityCall::Granted, false, "removed1 granted1 can1 Activated1 activate1"},
        {TestAbilityCall::Removed, true, "removed1 granted1 removed1 Removed1"},
        {TestAbilityCall::Granted, true, "removed1 granted1 removed1 Removed1"},
    };
    PowerVersion next;
    for (const auto& item : cases) {
        AbilityRefreshScene scene;
        AbilityLogs logs;
        scene.Begin();
        const AbilityHandle ability = scene.Give();
        bool used = false;
        scene.OnCall([&](TestAbilityCall call, TestAbility&) noexcept {
            if (call != item.call || used) {
                return;
            }

            used = true;
            if (item.removes) {
                CHECK(scene.Abilities().RemoveAbility(ability));
            } else {
                CHECK(scene.Abilities().TryActivate(ability));
            }
        });
        scene.Follow(next);
        CHECK(used && scene.journal.Took(item.journal) && logs.Took(0));
        CHECK(scene.Abilities().HasAbility(ability) == !item.removes);
    }
}

// 끝나며 바뀌는 가운데 컴포넌트가 World를 떠난다.
TEST(AbilityGrantRefresh_CallsMayLeaveTheWorld) {
    const struct {
        TestAbilityCall call;
        const char* journal;
    } cases[] = {
        {TestAbilityCall::Removed, "end1 Ended1 removed1 Removed1"},
        {TestAbilityCall::Granted, "end1 Ended1 removed1 granted1 removed1 Removed1"},
    };
    PowerVersion next;
    for (const auto& item : cases) {
        AbilityRefreshScene scene;
        AbilityLogs logs;
        scene.Begin();
        const AbilityHandle ability = scene.Give();
        // World의 Tick 안에서는 바로 떠날 수 없으므로, 도는 능력을 밖에서 끝내 바꾼다.
        REQUIRE(scene.Started(ability));
        scene.Follow(next);
        scene.journal.Clear();
        bool left = false;
        scene.OnCall([&](TestAbilityCall call, TestAbility&) noexcept {
            if (call == item.call && !left) {
                left = true;
                scene.LeaveNow();
            }
        });
        CHECK(scene.Object(ability).End());
        CHECK(left && scene.journal.Took(item.journal) && logs.Took(0));
        scene.Tick();
    }
}

// AbilityKit이 준 능력도 따라간다. 목록에서 뺀 능력은 옛것으로 남고, 다시 넣으면 따라간다.
TEST(AbilityGrantRefresh_FollowsAbilitiesOfAKit) {
    constexpr uint64 Kit = 2;
    const auto addKit = [](AssetVersion& version, ObjectHandle ability) noexcept {
        const ObjectHandle kit = version.assets.Kit();
        if (!ability.IsNull()) {
            version.assets.AddKitAbility(kit, ability);
        }
    };
    PowerVersion next;
    PowerVersion without;
    addKit(without, {});
    PowerVersion again(NextPower + 1);
    addKit(again, again.definition);
    AbilityRefreshScene scene;
    AbilityLogs logs;
    scene.assets.AddKitAbility(scene.assets.Kit(), scene.definition);
    scene.Begin();
    SoftObjectRef<AbilityKit> ref(scene.world.system);
    REQUIRE(ref.TryAssign(PreloadScene::Id(Kit), StringView()));
    const auto kit = scene.Abilities().GiveKit(ref);
    REQUIRE(kit);
    scene.Settle();
    Array<AbilityHandle> given(scene.world.system);
    REQUIRE(scene.Abilities().GivenAbilities(given) && given.Size() == 1);
    const AbilityHandle ability = given[0];
    scene.journal.Clear();

    // 정의만 저장해도 그것을 가리키는 AbilityKit이 새 판이 된다.
    scene.Follow(next);
    CHECK(scene.journal.Took("removed1 granted1"));
    CHECK(scene.Object(ability).power == NextPower);

    scene.Follow(without, Kit);
    CHECK(scene.journal.Took("") && scene.Abilities().HasAbility(ability));
    CHECK(scene.Started(ability) && scene.Object(ability).End());
    scene.journal.Clear();

    again.Save(scene, Dash);
    scene.Follow(again, Kit);
    CHECK(scene.Object(ability).power == NextPower + 1);
    scene.journal.Clear();
    REQUIRE(scene.Abilities().RemoveKit(kit.Value()));
    CHECK(scene.journal.Took("removed1 Removed1") && logs.Took(0));
}

// 저장하기 전에 붙은 효과가 저장한 뒤에 능력을 다시 주면 새 판을 준다.
TEST(AbilityGrantRefresh_AttachedEffectGivesTheNewAbility) {
    constexpr uint64 Giver = 2;
    PowerVersion next;
    AbilityRefreshScene scene;
    AbilityLogs logs;
    const ObjectHandle effect = scene.assets.Effect();
    scene.assets.Edit(effect).durationPolicy = EffectDurationPolicy::Infinite;
    auto& rule = scene.assets.AddRule<EffectGrantAbilities>(effect);
    const ObjectHandle entry = scene.assets.Sub<EffectAbilityGrant>(rule.Handle());
    scene.assets.Link<EffectAbilityGrant>(
        entry, scene.assets.Get<EffectAbilityGrant>(entry).ability, scene.definition);
    scene.assets.Append<EffectGrantAbilities>(rule.Handle(), rule.grants, entry);
    scene.assets.AddTag(scene.assets.AddRule<EffectTagConditions>(effect).ongoing.ignored,
                        StunnedTag);
    scene.Begin();
    const AbilityTemplateLease lease = scene.Preload(scene.component, PreloadScene::Id(Giver));
    scene.Settle();
    REQUIRE(scene.Abilities().ApplyEffect(scene.Ref(PreloadScene::Id(Giver))));
    CHECK(scene.journal.Took("granted1 Granted1"));
    const tags::TagId stunned = scene.world.Tag(StunnedTag);
    REQUIRE(scene.Abilities().AddLooseTag(stunned));
    CHECK(scene.journal.Took("removed1 Removed1"));

    scene.Follow(next);
    REQUIRE(scene.Abilities().RemoveLooseTag(stunned));
    CHECK(scene.journal.Took("granted2 Granted2"));
    Array<AbilityHandle> given(scene.world.system);
    REQUIRE(scene.Abilities().GivenAbilities(given) && given.Size() == 1);
    CHECK(scene.Object(given[0]).power == NextPower && logs.Took(0));
}

// 코드가 만든 사본으로 준 능력은 에셋을 저장해도 그대로다.
TEST(AbilityGrantRefresh_CodeBuiltAbilityStays) {
    PowerVersion next;
    AbilityRefreshScene scene;
    const auto built = scene.assets.BuildDefinition(scene.definition);
    REQUIRE(built);
    scene.Begin();
    const auto given = scene.Abilities().GiveAbility(built.Value());
    REQUIRE(given);
    // 같은 에셋을 읽은 사본도 있다.
    const AbilityHandle read = scene.Give();
    scene.Follow(next);
    CHECK(scene.Object(given.Value()).power == FirstPower);
    CHECK(scene.Object(read).power == NextPower && scene.journal.Took("removed2 granted2"));
    // 사본이 scene.assets의 메모리에 있다.
    scene.EndWorld();
}

// 어느 할당이 실패해도 옛 객체로 남거나 온전히 바뀐다.
TEST(AbilityGrantRefresh_SurvivesOutOfMemory) {
    constexpr usize MaxAttempts = 200;
    PowerVersion next;
    next.assets.AddTag(next.Data().abilityTags, HeavyTag);
    usize attempt = 1;
    for (; attempt < MaxAttempts; ++attempt) {
        AbilityRefreshScene scene;
        AbilityLogs logs;
        scene.Begin();
        const AbilityHandle ability = scene.Give();
        next.Refresh(scene, Dash);
        scene.world.memory.FailOnAttempt(attempt);
        const bool ticked = scene.world.Frame();
        scene.world.memory.DisableFailure();
        REQUIRE(ticked);
        const int32 power = scene.Object(ability).power;
        CHECK(scene.Started(ability) && scene.Object(ability).End());
        if (power == NextPower) {
            CHECK(logs.Took(0));
            break;
        }

        CHECK(logs.Took(1, 0, "OutOfMemory") && !scene.HasTag(ability, HeavyTag));
    }

    CHECK(attempt > 3 && attempt < MaxAttempts);
}

} // namespace ability_grant_refresh_tests_file

} // namespace rocks::test
