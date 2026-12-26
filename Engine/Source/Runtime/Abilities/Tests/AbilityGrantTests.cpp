#include "../Private/AbilityList.h"
#include "AbilityListTestSupport.h"

#include <Abilities/AbilityDefinitionTemplate.h>
#include <Abilities/AbilityWorldSubsystem.h>
#include <Base/InitializerList.h>
#include <Platform/PlatformMath.h>
#include <Tags/Tests/TagsTestSupport.h>

// 능력을 주고 빼는 시험이다(Docs/Design/Abilities 6.3절).
namespace rocks::test {

namespace ability_grant_tests_file {

namespace {

using ability_test::AbilityListScene;
using ability_test::AbilityLogs;
using ability_test::AbilityScene;
using ability_test::EffectScene;
using ability_test::TestAbility;
using ability_test::TestAbilityCall;
using ability_test::TestVitalsSet;

} // namespace

TEST(AbilityGrant_GivesAndRemoves) {
    AbilityListScene scene;
    AbilityLogs logs;
    const ObjectHandle weapon = scene.world.Spawn();
    const ObjectHandle definition = scene.Definition();
    const tags::TagId dash = scene.world.Tag("Ability.Dash");
    AbilitySystemComponent& abilities = scene.Abilities();
    const AbilityHandle given =
        scene.Give(definition, 3.0f,
                   {.sourceObject = weapon, .dynamicTags = Span<const tags::TagId>(&dash, 1)});
    CHECK(scene.journal.Took("granted1 Granted1"));
    CHECK(!given.IsNull() && given.Component() == scene.component);
    CHECK(abilities.HasAbility(given) && !abilities.IsAbilityActive(given));
    CHECK(abilities.AbilityLevel(given).ValueOr(0.0f) == 3.0f);
    REQUIRE(abilities.AbilityData(given) != nullptr);
    CHECK(abilities.AbilityData(given)->ability == TypeIdOf<TestAbility>());

    const TestAbility& ability = scene.Object(given);
    CHECK(ability.AbilitySystem() == &abilities && ability.GrantHandle() == given);
    CHECK(ability.OwnerActor() == abilities.OwnerActor());
    CHECK(ability.AvatarActor() == abilities.AvatarActor() && ability.Level() == 3.0f);
    CHECK(ability.SourceObject() == weapon && !ability.IsActive());
    CHECK(ability.Definition() == abilities.AbilityData(given));

    // 같은 정의를 두 번 받아도 된다.
    const AbilityHandle second = scene.Give(definition);
    CHECK(!(second == given) && scene.journal.Took("granted2 Granted2"));
    Array<AbilityHandle> all(scene.world.system);
    REQUIRE(abilities.GivenAbilities(all));
    REQUIRE(all.Size() == 2);
    CHECK(all[0] == given && all[1] == second);

    REQUIRE(abilities.RemoveAbility(given));
    CHECK(scene.journal.Took("removed1 Removed1"));
    CHECK(!abilities.HasAbility(given) && abilities.HasAbility(second));
    CHECK(!abilities.AbilityLevel(given).HasValue() && abilities.AbilityData(given) == nullptr);
    CHECK(abilities.AbilityObject(given).IsNull());
    CHECK(abilities.RemoveAbility(given).Error() == ErrorCode::NotFound);
    CHECK(abilities.TryActivate(given).Error() == ErrorCode::NotFound);
    CHECK(abilities.CancelAbility(given).Error() == ErrorCode::NotFound);
    // 번호는 다시 쓰지 않는다.
    CHECK(scene.Give(definition).serial == 3);
    CHECK(scene.journal.Took("granted3 Granted3") && logs.Took(0));
}

TEST(AbilityGrant_RefusesWrongInput) {
    AbilityListScene scene;
    AbilitySystemComponent& abilities = scene.Abilities();
    const auto built = scene.Built(scene.Definition());
    CHECK(abilities.GiveAbility(SharedPtr<const AbilityTemplateSet>{}).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(abilities.GiveAbility(scene.assets.Built(scene.assets.Effect())).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(abilities.GiveAbility(built, platform::PlatformMath::QuietNaN<float>()).Error() ==
          ErrorCode::InvalidArgument);
    const tags::TagId unknown{scene.world.dictionary.Count() + 1};
    CHECK(abilities.GiveAbility(built, 1.0f, {.dynamicTags = Span<const tags::TagId>(&unknown, 1)})
              .Error() == ErrorCode::InvalidArgument);
    // 다른 사전의 태그로 만든 사본이다.
    EffectScene other;
    CHECK(abilities.GiveAbility(other.BuildDefinition(other.Definition()).Value()).Error() ==
          ErrorCode::InvalidArgument);
    // 다른 컴포넌트의 handle은 듣지 않는다.
    const AbilityHandle given = scene.Give(scene.Definition());
    AbilitySystemComponent& neighbor = scene.world.Abilities(scene.world.MakeWith<TestVitalsSet>());
    CHECK(!neighbor.HasAbility(given) && neighbor.AbilityObject(given).IsNull());
    CHECK(neighbor.TryActivate(given).Error() == ErrorCode::NotFound);
    CHECK(neighbor.RemoveAbility(given).Error() == ErrorCode::NotFound);
    CHECK(neighbor.CancelAbility(given).Error() == ErrorCode::NotFound);
    CHECK(scene.journal.Took("granted1 Granted1"));
}

TEST(AbilityGrant_NeedsAWorldThatRunsAbilities) {
    // 편집 World에는 능력이 없다.
    AbilityScene editor(WorldKind::Editor);
    EffectScene assets(&editor.dictionary);
    const auto built = assets.BuildDefinition(assets.Definition());
    REQUIRE(built);
    AbilitySystemComponent& idle = editor.Abilities(editor.Make());
    CHECK(idle.GiveAbility(built.Value()).Error() == ErrorCode::NotReady);
    CHECK(idle.TryActivateByTags(tags::TagIdSet(editor.dictionary, editor.system)).Error() ==
          ErrorCode::NotReady);

    // 태그 사전이 없는 World다.
    AbilityScene untagged(WorldKind::Game, false);
    AbilitySystemComponent& bare = untagged.Abilities(untagged.Make());
    CHECK(bare.GiveAbility(built.Value()).Error() == ErrorCode::Unsupported);
    CHECK(bare.BlockAbilities(tags::TagIdSet(editor.dictionary, editor.system)).Error() ==
          ErrorCode::Unsupported);
}

TEST(AbilityGrant_ParametersGoIntoTheObject) {
    AbilityListScene scene;
    const ObjectHandle strong = scene.Definition();
    REQUIRE(scene.assets.AddParameter(strong, "power", PropertyBagPropertyType::Int32)
                .SetInt64("power", 40));
    REQUIRE(scene.assets.AddParameter(strong, "endsAtOnce", PropertyBagPropertyType::Bool)
                .SetBool("endsAtOnce", true));
    int32 seen = 0;
    scene.OnCall([&](TestAbilityCall call, TestAbility& ability) noexcept {
        // 값은 OnGranted보다 먼저 들어온다.
        if (call == TestAbilityCall::Granted) {
            seen = ability.power;
        }
    });
    const AbilityHandle first = scene.Give(strong);
    CHECK(seen == 40 && scene.Object(first).endsAtOnce);
    // 정의마다 다르다.
    CHECK(scene.Object(scene.Give(scene.Definition())).power == 1);
}

TEST(AbilityGrant_RemovalCanWaitForTheEnd) {
    AbilityListScene scene;
    AbilitySystemComponent& abilities = scene.Abilities();
    const AbilityHandle idle = scene.Give(scene.Definition());
    const AbilityHandle running = scene.Give(scene.Definition());
    REQUIRE(scene.Started(running));
    CHECK(scene.journal.Took("granted1 Granted1 granted2 Granted2 can2 Activated2 activate2"));
    // 돌지 않으면 바로 뺀다.
    REQUIRE(abilities.RemoveAbility(idle, AbilityRemoval::WhenEnded));
    CHECK(scene.journal.Took("removed1 Removed1"));
    REQUIRE(abilities.RemoveAbility(running, AbilityRemoval::WhenEnded));
    CHECK(scene.journal.Took("") && abilities.IsAbilityActive(running));
    CHECK(abilities.TryActivate(running).Error() == ErrorCode::NotFound);
    REQUIRE(scene.Object(running).End());
    CHECK(scene.journal.Took("end2 Ended2 removed2 Removed2") && !abilities.HasAbility(running));
}

// 빼는 것은 취소되지 않는 능력도 끝낸다.
TEST(AbilityGrant_RemovalCancelsARunningAbility) {
    AbilityListScene scene;
    const AbilityHandle ability = scene.Give(scene.Definition());
    REQUIRE(scene.Started(ability));
    REQUIRE(scene.Object(ability).SetCancelable(false));
    scene.journal.Clear();
    REQUIRE(scene.Abilities().RemoveAbility(ability));
    CHECK(scene.journal.Took("end1! Ended1! removed1 Removed1"));
}

TEST(AbilityGrant_CanLastForOneActivation) {
    AbilityListScene scene;
    const ObjectHandle definition = scene.Definition();
    REQUIRE(scene.assets.AddParameter(definition, "endsAtOnce", PropertyBagPropertyType::Bool)
                .SetBool("endsAtOnce", true));
    const AbilityHandle once = scene.Give(definition, 1.0f, {.removeAfterActivation = true});
    scene.probe.allows = false;
    // 시작하지 못한 것은 세지 않는다.
    CHECK(scene.Refused(once, AbilityFailure::Rejected) && scene.Abilities().HasAbility(once));
    scene.probe.allows = true;
    scene.journal.Clear();
    CHECK(scene.Started(once) && !scene.Abilities().HasAbility(once));
    CHECK(scene.journal.Took("can1 Activated1 activate1 end1 Ended1 removed1 Removed1"));
}

// 한 번만 도는 능력은 다시 시작하는 방식이어도 도는 동안 또 시작하지 않는다.
TEST(AbilityGrant_OneActivationIsNotRestarted) {
    for (const AbilityInstancing instancing :
         {AbilityInstancing::PerActor, AbilityInstancing::PerExecution}) {
        AbilityListScene scene;
        const ObjectHandle definition = scene.Definition();
        scene.Edit(definition).instancing = instancing;
        scene.Edit(definition).retrigger = instancing == AbilityInstancing::PerActor;
        const AbilityHandle once = scene.Give(definition, 1.0f, {.removeAfterActivation = true});
        REQUIRE(scene.Started(once));
        CHECK(scene.Refused(once, AbilityFailure::AlreadyActive));
        scene.journal.Clear();
        REQUIRE(scene.Abilities().CancelAbility(once));
        CHECK(scene.journal.Took("end1! Ended1! removed1 Removed1"));
    }
}

// 받는 가운데 스스로를 시작시키면 Granted를 알린 뒤에 한 번 시작한다.
TEST(AbilityGrant_StartingItselfWhileGrantedWaits) {
    for (const bool passive : {false, true}) {
        for (const AbilityInstancing instancing :
             {AbilityInstancing::PerActor, AbilityInstancing::PerExecution}) {
            AbilityListScene scene;
            const ObjectHandle definition = scene.Definition();
            scene.Edit(definition).instancing = instancing;
            scene.Edit(definition).passive = passive;
            scene.OnCall([&](TestAbilityCall call, TestAbility& ability) noexcept {
                if (call == TestAbilityCall::Granted) {
                    CHECK(scene.Start(ability.GrantHandle()).outcome ==
                          AbilityActivationOutcome::Deferred);
                }
            });
            (void)scene.Give(definition);
            CHECK(scene.journal.Took("granted1 Granted1 can1 Activated1 activate1"));
        }
    }
}

// 객체는 부여가 있는 동안 GC에서 살아 있고, 놓으면 거두어진다.
TEST(AbilityGrant_KeepsItsObjectsAlive) {
    AbilityListScene scene;
    const AbilityHandle kept = scene.Give(scene.Definition());
    const ObjectHandle executions = scene.Definition();
    scene.Edit(executions).instancing = AbilityInstancing::PerExecution;
    ObjectHandle running;
    scene.OnCall([&](TestAbilityCall call, TestAbility& ability) noexcept {
        if (call == TestAbilityCall::Activate) {
            running = ability.Handle();
        }
    });
    const AbilityHandle many = scene.Give(executions);
    REQUIRE(scene.Started(many));
    World& world = *scene.world.world;
    const ObjectHandle object = scene.Abilities().AbilityObject(kept);
    const auto isAlive = [&](ObjectHandle handle) noexcept {
        return world.Resolve<TestAbility>(handle).IsOk();
    };
    REQUIRE(world.Objects().Collect(world.Access()));
    CHECK(isAlive(object) && isAlive(running));
    CHECK(isAlive(scene.Abilities().AbilityObject(many)));
    REQUIRE(scene.Abilities().RemoveAbility(kept));
    REQUIRE(scene.Abilities().CancelAbility(many));
    REQUIRE(world.Objects().Collect(world.Access()));
    CHECK(!isAlive(object) && !isAlive(running));
}

// Actor를 다시 만들면 능력을 준 물건의 handle도 새것이 된다.
TEST(AbilityGrant_SourceObjectFollowsRegeneration) {
    AbilityListScene scene;
    struct Change {
        ObjectHandle from;
        ObjectHandle to;
    };

    Change change{scene.world.Spawn(), scene.world.Spawn()};
    const AbilityHandle ability =
        scene.Give(scene.Definition(), 1.0f, {.sourceObject = change.from});
    REQUIRE(scene.world.world->RemapRegeneratedHandles(
        [](void* user, ObjectHandle handle) noexcept {
            const Change& data = *static_cast<const Change*>(user);
            return handle == data.from ? data.to : handle;
        },
        &change));
    CHECK(scene.Object(ability).SourceObject() == change.to);
}

// 능력의 함수 안에서 준 것과 뺀 것은 가장 바깥의 부르기가 끝난 뒤에 온 순서대로 한다.
TEST(AbilityGrant_ChangesInsideAnAbilityWait) {
    AbilityListScene scene;
    AbilitySystemComponent& abilities = scene.Abilities();
    const auto extra = scene.Built(scene.Definition());
    const AbilityHandle outer = scene.Give(scene.Definition());
    scene.journal.Clear();
    AbilityHandle kept;
    AbilityHandle dropped;
    scene.OnCall([&](TestAbilityCall call, TestAbility&) noexcept {
        if (call != TestAbilityCall::Activate) {
            return;
        }

        const auto first = abilities.GiveAbility(extra);
        const auto second = abilities.GiveAbility(extra);
        CHECK(first && second);
        kept = first.Value();
        dropped = second.Value();
        CHECK(!abilities.HasAbility(kept) && !abilities.HasAbility(dropped));
        // 아직 받지 않은 것도 뺄 수 있다.
        CHECK(abilities.RemoveAbility(dropped) && abilities.RemoveAbility(outer));
        CHECK(abilities.HasAbility(outer));
    });
    CHECK(scene.Started(outer));
    CHECK(scene.journal.Took("can1 Activated1 activate1 granted2 Granted2 granted3 Granted3 "
                             "removed3 Removed3 end1! Ended1! removed1 Removed1"));
    CHECK(abilities.HasAbility(kept) && !abilities.HasAbility(dropped));
    CHECK(!abilities.HasAbility(outer));
}

TEST(AbilityGrant_EndlessGivingStops) {
    AbilityListScene scene;
    AbilityLogs logs;
    AbilitySystemComponent& abilities = scene.Abilities();
    const auto built = scene.Built(scene.Definition());
    uint32 refused = 0;
    scene.probe.onCall.Reset();
    scene.recording.Reset();
    scene.OnCall([&](TestAbilityCall call, TestAbility&) noexcept {
        if (call == TestAbilityCall::Granted) {
            const auto given = abilities.GiveAbility(built);
            refused += given.Error() == ErrorCode::CapacityExceeded ? 1u : 0u;
        }
    });
    REQUIRE(abilities.GiveAbility(built));
    CHECK(refused == 1 && logs.Took(1, 0, "without end"));
    Array<AbilityHandle> all(scene.world.system);
    REQUIRE(abilities.GivenAbilities(all));
    CHECK(all.Size() == detail::AbilityList::MaxChanges);
    // 그 뒤에는 다시 받는다.
    scene.probe.hook.Reset();
    CHECK(abilities.GiveAbility(built) && logs.Took(0));
}

TEST(AbilityGrant_PassiveStartsByItself) {
    AbilityListScene scene;
    const ObjectHandle definition = scene.Definition();
    scene.Edit(definition).passive = true;
    const AbilityHandle ability = scene.Give(definition);
    CHECK(scene.journal.Took("granted1 Granted1 can1 Activated1 activate1"));
    // 끝나도 저절로 다시 시작하지 않는다.
    REQUIRE(scene.Object(ability).End());
    REQUIRE(scene.world.Frame());
    CHECK(scene.journal.Took("end1 Ended1"));
    // 몸이 바뀌면 다시 시도한다.
    REQUIRE(scene.Abilities().SetActors({}, scene.world.Spawn()));
    CHECK(scene.journal.Took("avatar1 can1 Activated1 activate1"));
    // 이미 돌면 그대로다.
    REQUIRE(scene.Abilities().SetActors({}, scene.world.Spawn()));
    CHECK(scene.journal.Took("avatar1"));

    // 조건이 맞지 않으면 다른 시작처럼 거절된다.
    scene.AddOwned("State.Rooted");
    const ObjectHandle picky = scene.Definition();
    scene.Edit(picky).passive = true;
    scene.assets.AddTag(scene.Edit(picky).activation.ignored, "State");
    (void)scene.Give(picky);
    CHECK(scene.journal.Took("granted2 Granted2 Failed2TagsBlocked"));
}

// 컴포넌트가 시작하기 전에 받은 것은 시작할 때 돈다.
TEST(AbilityGrant_PassiveWaitsForTheStart) {
    AbilityListScene scene;
    const ObjectHandle definition = scene.Definition();
    scene.Edit(definition).passive = true;
    scene.component = scene.world.MakeWith<TestVitalsSet>();
    scene.Record();
    const AbilityHandle early = scene.Give(definition);
    CHECK(scene.journal.Took("granted1 Granted1") && !scene.Abilities().IsAbilityActive(early));
    REQUIRE(scene.world.Frame());
    CHECK(scene.journal.Took("can1 Activated1 activate1"));
}

TEST(AbilityGrant_EveryAbilityHearsTheAvatar) {
    AbilityListScene scene;
    const ObjectHandle executions = scene.Definition();
    scene.Edit(executions).instancing = AbilityInstancing::PerExecution;
    (void)scene.Give(scene.Definition());
    const AbilityHandle many = scene.Give(executions);
    REQUIRE(scene.Started(many));
    scene.journal.Clear();
    const ObjectHandle body = scene.world.Spawn();
    REQUIRE(scene.Abilities().SetActors({}, body));
    // 묻는 객체와 도는 객체가 모두 듣는다.
    CHECK(scene.journal.Took("avatar1 avatar2 avatar2"));
    CHECK(scene.Object(many).AvatarActor() == body);
    // 같은 몸이면 부르지 않는다.
    REQUIRE(scene.Abilities().SetActors({}, body));
    CHECK(scene.journal.Took(""));
}

TEST(AbilityGrant_LeavingTheWorldEndsEverything) {
    AbilityListScene scene;
    AbilityLogs logs;
    AbilitySystemComponent& abilities = scene.Abilities();
    const auto extra = scene.Built(scene.Definition());
    const ObjectHandle definition = scene.Definition();
    scene.assets.AddTag(scene.Edit(definition).ownedTags, "State.Rooted");
    const AbilityHandle running = scene.Give(definition);
    (void)scene.Give(scene.Definition());
    REQUIRE(scene.Started(running));
    REQUIRE(scene.Object(running).SetCancelable(false));
    scene.journal.Clear();
    bool sawTag = false;
    ErrorCode late = ErrorCode::None;
    ErrorCode again = ErrorCode::None;
    scene.OnCall([&](TestAbilityCall call, TestAbility&) noexcept {
        if (call == TestAbilityCall::End) {
            // 끝나는 능력은 자기가 건 태그를 아직 본다. 새로 주거나 시작하지는 못한다.
            sawTag = abilities.TagCount(scene.world.Tag("State.Rooted")) == 1;
            late = abilities.GiveAbility(extra).Error();
            again = abilities.TryActivate(running).Error();
        }
    });
    scene.LeaveNow();
    CHECK(scene.journal.Took("end1! Ended1! removed1 Removed1 removed2 Removed2"));
    CHECK(sawTag && late == ErrorCode::NotReady && again == ErrorCode::NotReady);
    CHECK(logs.Took(0));
}

// 떠나는 동안 몸을 되돌려도 스스로 시작하는 능력이 새로 돌지 않는다.
TEST(AbilityGrant_LeavingStartsNothing) {
    AbilityListScene scene;
    AbilitySystemComponent& abilities = scene.Abilities();
    const AbilityHandle running = scene.Give(scene.Definition());
    REQUIRE(scene.Started(running));
    const ObjectHandle passive = scene.Definition();
    scene.Edit(passive).passive = true;
    REQUIRE(scene.Object(scene.Give(passive)).End());
    scene.journal.Clear();
    const ObjectHandle body = scene.world.Spawn();
    scene.OnCall([&](TestAbilityCall call, TestAbility&) noexcept {
        if (call == TestAbilityCall::End) {
            CHECK(abilities.SetActors({}, body));
        }
    });
    scene.LeaveNow();
    CHECK(scene.journal.Took("end1! Ended1! removed1 Removed1 removed2 Removed2"));
}

// 알림을 받는 쪽과 몸이 바뀐 것을 듣는 능력도 컴포넌트를 뺄 수 있다.
TEST(AbilityGrant_AnyListenerMayLeaveTheWorld) {
    const struct {
        AbilityEventKind kind;
        const char* journal;
    } cases[] = {
        {AbilityEventKind::Granted, "granted1 Granted1 removed1 Removed1"},
        {AbilityEventKind::Activated,
         "granted1 Granted1 can1 Activated1 Ended1! removed1 Removed1"},
        {AbilityEventKind::Ended,
         "granted1 Granted1 can1 Activated1 activate1 end1 Ended1 removed1 Removed1"},
        {AbilityEventKind::Removed,
         "granted1 Granted1 can1 Activated1 activate1 end1 Ended1 removed1 Removed1"},
    };
    for (const auto& item : cases) {
        AbilityListScene scene;
        AbilityLogs logs;
        AbilitySystemComponent& abilities = scene.Abilities();
        const auto built = scene.Built(scene.Definition());
        bool left = false;
        const AbilityWatchHandle watch = scene.Watch([&](const AbilityEvent& event) noexcept {
            if (event.kind == item.kind && !left) {
                left = true;
                scene.LeaveNow();
            }
        });
        const AbilityHandle ability = abilities.GiveAbility(built).Value();
        if (!left) {
            (void)abilities.TryActivate(ability);
        }

        if (!left) {
            CHECK(scene.Object(ability).End());
        }

        if (!left) {
            (void)abilities.RemoveAbility(ability);
        }

        CHECK(left && scene.journal.Took(item.journal) && logs.Took(0));
    }

    AbilityListScene scene;
    const AbilityHandle passive = [&]() noexcept {
        const ObjectHandle definition = scene.Definition();
        scene.Edit(definition).passive = true;
        return scene.Give(definition);
    }();
    REQUIRE(scene.Object(passive).End());
    scene.journal.Clear();
    scene.OnCall([&](TestAbilityCall call, TestAbility&) noexcept {
        if (call == TestAbilityCall::AvatarSet) {
            scene.LeaveNow();
        }
    });
    CHECK(scene.Abilities().SetActors({}, scene.world.Spawn()));
    CHECK(scene.journal.Took("avatar1 removed1 Removed1"));
}

// 능력의 함수 안에서 컴포넌트가 World를 떠난다.
TEST(AbilityGrant_AnyCallMayLeaveTheWorld) {
    const struct {
        TestAbilityCall call;
        const char* journal;
    } cases[] = {
        {TestAbilityCall::Granted, "granted1 removed1 Removed1"},
        {TestAbilityCall::Activate,
         "granted1 Granted1 can1 Activated1 activate1 end1! Ended1! removed1 Removed1"},
        {TestAbilityCall::End,
         "granted1 Granted1 can1 Activated1 activate1 end1 Ended1 removed1 Removed1"},
        {TestAbilityCall::Removed,
         "granted1 Granted1 can1 Activated1 activate1 end1 Ended1 removed1 Removed1"},
    };
    for (const auto& item : cases) {
        AbilityListScene scene;
        AbilityLogs logs;
        AbilitySystemComponent& abilities = scene.Abilities();
        const auto built = scene.Built(scene.Definition());
        bool left = false;
        scene.OnCall([&](TestAbilityCall call, TestAbility&) noexcept {
            if (call == item.call && !left) {
                left = true;
                scene.LeaveNow();
            }
        });
        const AbilityHandle ability = abilities.GiveAbility(built).Value();
        if (!left) {
            (void)abilities.TryActivate(ability);
        }

        if (!left) {
            CHECK(scene.Object(ability).End());
        }

        if (!left) {
            (void)abilities.RemoveAbility(ability);
        }

        CHECK(left && scene.journal.Took(item.journal) && logs.Took(0));
    }
}

// 뺀 뒤의 객체와 끝난 PerExecution 객체는 아무것도 하지 못한다.
TEST(AbilityGrant_RemovedObjectsAreDetached) {
    AbilityListScene scene;
    const AbilityHandle given = scene.Give(scene.Definition());
    // World가 다음에 정리할 때까지 객체는 남아 있다.
    TestAbility& ability = scene.Object(given);
    REQUIRE(scene.Abilities().RemoveAbility(given));
    CHECK(ability.AbilitySystem() == nullptr && ability.GrantHandle().IsNull());
    CHECK(ability.OwnerActor().IsNull() && ability.AvatarActor().IsNull());
    CHECK(ability.Level() == 0.0f && ability.SourceObject().IsNull());
    CHECK(ability.Definition() == nullptr && !ability.IsActive());
    CHECK(ability.End().Error() == ErrorCode::NotReady);
    CHECK(ability.Cancel().Error() == ErrorCode::NotReady);
    CHECK(ability.SetCancelable(true).Error() == ErrorCode::NotReady);
    CHECK(ability.SetBlocking(true).Error() == ErrorCode::NotReady);
}

// 어느 할당이 실패해도 받지 않았거나, Error를 남기고 뺐거나, 온전히 받았다.
TEST(AbilityGrant_SurvivesOutOfMemory) {
    AbilityListScene scene;
    AbilityLogs logs;
    const ObjectHandle definition = scene.Definition();
    scene.assets.AddTag(scene.Edit(definition).abilityTags, "Ability.Dash");
    (void)scene.assets.AddParameter(definition, "power", PropertyBagPropertyType::Int32);
    const auto built = scene.Built(definition);
    AbilitySystemComponent& abilities = scene.Abilities();
    scene.recording.Reset();
    bool finished = false;
    uint32 refused = 0;
    uint32 dropped = 0;
    for (uint32 attempt = 1; !finished; ++attempt) {
        scene.world.memory.FailOnAttempt(attempt);
        const auto given = abilities.GiveAbility(built);
        finished = scene.world.memory.Attempts() < attempt;
        scene.world.memory.DisableFailure();
        if (!given) {
            CHECK(given.Error() == ErrorCode::OutOfMemory && logs.Took(0));
            ++refused;
            continue;
        }

        if (abilities.HasAbility(given.Value())) {
            CHECK(!scene.Object(given.Value()).GrantHandle().IsNull());
            CHECK(abilities.RemoveAbility(given.Value()));
        } else {
            ++dropped;
            CHECK(logs.Took(1, 0, "OutOfMemory"));
        }
    }

    CHECK(refused > 1 && dropped > 1);
}

} // namespace ability_grant_tests_file
} // namespace rocks::test
