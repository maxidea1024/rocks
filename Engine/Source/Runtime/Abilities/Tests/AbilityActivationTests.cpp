#include "../Private/AbilityList.h"
#include "../Private/AbilityWorldState.h"
#include "AbilityListTestSupport.h"

#include <Abilities/AbilityFailure.h>
#include <Abilities/EffectGrantedTags.generated.h>
#include <Abilities/EffectGrantedTags.h>
#include <Abilities/EffectModifier.generated.h>
#include <Abilities/EffectModifier.h>
#include <Abilities/EffectTagConditions.generated.h>
#include <Abilities/EffectTagConditions.h>
#include <Abilities/TagCountChange.h>
#include <Abilities/TagWatchKind.h>
#include <Base/InitializerList.h>
#include <Core/Containers/Array.h>

// 능력을 시작하고 끝내는 시험이다(Docs/Design/Abilities 6.4절, 6.8절).
namespace rocks::test {

namespace ability_activation_tests_file {

namespace {

using ability_test::AbilityListScene;
using ability_test::AbilityLogs;
using ability_test::TestAbility;
using ability_test::TestAbilityCall;
using ability_test::TestVitalsSet;

} // namespace

TEST(AbilityActivation_StartsAndEndsInPairs) {
    AbilityListScene scene;
    AbilitySystemComponent& abilities = scene.Abilities();
    const AbilityHandle ability = scene.Give(scene.Definition());
    TestAbility& object = scene.Object(ability);
    // 돌지 않는 능력은 끝낼 것이 없다.
    CHECK(object.End().Error() == ErrorCode::NotReady);
    CHECK(object.SetCancelable(false).Error() == ErrorCode::NotReady);
    CHECK(object.SetBlocking(false).Error() == ErrorCode::NotReady);
    const auto idle = abilities.CancelAbility(ability);
    CHECK(idle && idle.Value() == 0);
    CHECK(scene.journal.Took("granted1 Granted1"));

    CHECK(scene.Started(ability) && abilities.IsAbilityActive(ability) && object.IsActive());
    CHECK(scene.journal.Took("can1 Activated1 activate1"));
    REQUIRE(object.End());
    CHECK(!abilities.IsAbilityActive(ability) && !object.IsActive());
    CHECK(scene.journal.Took("end1 Ended1") && object.End().Error() == ErrorCode::NotReady);

    CHECK(scene.Started(ability));
    REQUIRE(object.Cancel());
    CHECK(scene.journal.Took("can1 Activated1 activate1 end1! Ended1!"));
    CHECK(scene.Started(ability));
    const auto cancelled = abilities.CancelAbility(ability);
    CHECK(cancelled && cancelled.Value() == 1);
    CHECK(scene.journal.Took("can1 Activated1 activate1 end1! Ended1!"));
    // PerActor의 객체는 계속 쓴다.
    CHECK(object.activations == 3 && scene.Object(ability).Handle() == object.Handle());
}

// 시작하는 함수 안에서 끝나도 시작한 것이다. 두 번 끝내도 한 번이다.
TEST(AbilityActivation_MayEndInsideItsCalls) {
    AbilityListScene scene;
    const AbilityHandle ability = scene.Give(scene.Definition());
    scene.journal.Clear();
    ErrorCode second = ErrorCode::None;
    ErrorCode inside = ErrorCode::None;
    scene.OnCall([&](TestAbilityCall call, TestAbility& object) noexcept {
        if (call == TestAbilityCall::Activate) {
            CHECK(object.IsActive() && object.End());
            second = object.End().Error();
        } else if (call == TestAbilityCall::End) {
            CHECK(!object.IsActive());
            inside = object.Cancel().Error();
        }
    });
    CHECK(scene.Started(ability) && !scene.Abilities().IsAbilityActive(ability));
    CHECK(scene.journal.Took("can1 Activated1 activate1 end1 Ended1"));
    CHECK(second == ErrorCode::NotReady && inside == ErrorCode::NotReady);
}

// 앞의 조건이 막으면 뒤는 보지 않는다.
TEST(AbilityActivation_RefusesInOrder) {
    AbilityListScene scene;
    AbilitySystemComponent& abilities = scene.Abilities();
    const ObjectHandle definition = scene.Definition();
    scene.assets.AddTag(scene.Edit(definition).abilityTags, "Ability.Dash");
    scene.assets.AddTag(scene.Edit(definition).activation.required, "Team");
    scene.assets.AddTag(scene.Edit(definition).activation.ignored, "State.Stunned");
    const AbilityHandle ability = scene.Give(definition);
    scene.journal.Clear();
    const ObjectHandle body = scene.world.Spawn();
    REQUIRE(abilities.SetActors({}, body));
    REQUIRE(abilities.SetActivationInhibited(true));
    scene.AddOwned("State.Stunned");
    REQUIRE(abilities.BlockAbilities(scene.Tags({"Ability"})));
    scene.probe.allows = false;
    REQUIRE(scene.world.world->DestroyActor(body));
    REQUIRE(scene.world.world->Settle());
    CHECK(scene.Refused(ability, AbilityFailure::NoAvatar));
    REQUIRE(abilities.SetActors({}, {}));
    CHECK(abilities.IsActivationInhibited());
    CHECK(scene.Refused(ability, AbilityFailure::Inhibited));
    REQUIRE(abilities.SetActivationInhibited(false));
    CHECK(scene.Refused(ability, AbilityFailure::TagsBlocked));
    REQUIRE(abilities.UnblockAbilities(scene.Tags({"Ability"})));
    CHECK(scene.Refused(ability, AbilityFailure::TagsBlocked));
    REQUIRE(abilities.RemoveLooseTag(scene.world.Tag("State.Stunned")));
    CHECK(scene.Refused(ability, AbilityFailure::TagsMissing));
    scene.AddOwned("Team");
    CHECK(scene.journal.Took("avatar1 Failed1NoAvatar avatar1 Failed1Inhibited Failed1TagsBlocked "
                             "Failed1TagsBlocked Failed1TagsMissing"));
    // 능력에게는 마지막에 묻는다.
    CHECK(scene.Refused(ability, AbilityFailure::Rejected));
    CHECK(scene.journal.Took("can1 Failed1Rejected"));
    scene.probe.allows = true;
    CHECK(scene.Started(ability));
    // 도는 것은 태그보다 먼저 알려 준다.
    scene.AddOwned("State.Stunned");
    CHECK(scene.Refused(ability, AbilityFailure::AlreadyActive));
    CHECK(scene.journal.Took("can1 Activated1 activate1 Failed1AlreadyActive"));
}

TEST(AbilityActivation_FailureTellsTheReasons) {
    AbilityListScene scene;
    const AbilityHandle ability = scene.Give(scene.Definition());
    Array<tags::TagId> reasons(scene.world.system);
    const AbilityWatchHandle watch = scene.Watch([&](const AbilityEvent& event) noexcept {
        reasons.Clear();
        CHECK(reasons.TryAppend(event.reasons));
    });
    scene.probe.allows = false;
    scene.probe.reason = scene.world.Tag("Team");
    CHECK(scene.Refused(ability, AbilityFailure::Rejected));
    REQUIRE(reasons.Size() == 2);
    CHECK(reasons[0] == scene.world.Tag("Ability.ActivateFail.Rejected"));
    CHECK(reasons[1] == scene.world.Tag("Team"));
    REQUIRE(scene.Abilities().SetActivationInhibited(true));
    CHECK(scene.Refused(ability, AbilityFailure::Inhibited));
    REQUIRE(reasons.Size() == 1);
    CHECK(reasons[0] == scene.world.Tag("Ability.ActivateFail.Inhibited"));
}

TEST(AbilityActivation_EveryFailureHasATag) {
    AbilityListScene scene;
    for (const AbilityFailure failure :
         {AbilityFailure::NotReady, AbilityFailure::NoAvatar, AbilityFailure::Inhibited,
          AbilityFailure::AlreadyActive, AbilityFailure::Cooldown, AbilityFailure::Cost,
          AbilityFailure::TagsBlocked, AbilityFailure::TagsMissing, AbilityFailure::InputBlocked,
          AbilityFailure::Rejected, AbilityFailure::Cancelled}) {
        const tags::TagId tag = AbilityFailureTag(scene.world.dictionary, failure);
        REQUIRE(tag.IsValid());
        CHECK(scene.world.dictionary.Name(tag).EndsWith(AbilityFailureName(failure),
                                                        StringComparison::CaseSensitive));
    }

    CHECK(!AbilityFailureTag(scene.world.dictionary, AbilityFailure::None).IsValid());
    // 사전에 없으면 빈 태그다.
    CHECK(!AbilityFailureTag(tags::TagDictionary(scene.world.system), AbilityFailure::Rejected)
               .IsValid());
}

// 조건을 묻는 동안에는 아무것도 바꾸지 못한다.
TEST(AbilityActivation_AskingChangesNothing) {
    AbilityListScene scene;
    AbilitySystemComponent& abilities = scene.Abilities();
    const auto extra = scene.Built(scene.Definition());
    const AbilityHandle ability = scene.Give(scene.Definition());
    const AbilityHandle running = scene.Give(scene.Definition());
    REQUIRE(scene.Started(running));
    const tags::TagIdSet tags = scene.Tags({"Team"});
    const ObjectHandle body = scene.world.Spawn();
    const ObjectHandle before = abilities.AvatarActor();
    uint32 asked = 0;
    auto whileAsked = decltype(scene.probe.whileAsked)::TryCreate(
        scene.world.system, [&](const TestAbility&) noexcept {
            ++asked;
            CHECK(abilities.GiveAbility(extra).Error() == ErrorCode::Busy);
            CHECK(abilities.RemoveAbility(running).Error() == ErrorCode::Busy);
            CHECK(abilities.TryActivate(running).Error() == ErrorCode::Busy);
            CHECK(abilities.CancelAbility(running).Error() == ErrorCode::Busy);
            CHECK(abilities.CancelAbilities(nullptr).Error() == ErrorCode::Busy);
            CHECK(scene.Object(running).End().Error() == ErrorCode::Busy);
            CHECK(scene.Object(running).SetCancelable(false).Error() == ErrorCode::Busy);
            CHECK(scene.Object(running).SetBlocking(false).Error() == ErrorCode::Busy);
            CHECK(abilities.BlockAbilities(tags).Error() == ErrorCode::Busy);
            CHECK(abilities.UnblockAbilities(tags).Error() == ErrorCode::Busy);
            CHECK(abilities.SetActivationInhibited(true).Error() == ErrorCode::Busy);
            CHECK(abilities.SetActors({}, body).Error() == ErrorCode::Busy);
        });
    REQUIRE(whileAsked);
    scene.probe.whileAsked = Move(whileAsked.Value());
    CHECK(scene.Started(ability) && asked == 1 && abilities.IsAbilityActive(running));
    CHECK(!abilities.AreAbilitiesBlocked(tags) && !abilities.IsActivationInhibited());
    CHECK(abilities.AvatarActor() == before);
}

TEST(AbilityActivation_OwnedTagsLastUntilTheEnd) {
    AbilityListScene scene;
    AbilitySystemComponent& abilities = scene.Abilities();
    const tags::TagId rooted = scene.world.Tag("State.Rooted");
    const ObjectHandle definition = scene.Definition();
    scene.assets.AddTag(scene.Edit(definition).ownedTags, "State.Rooted");
    const AbilityHandle ability = scene.Give(definition);
    uint32 atActivate = 0;
    uint32 atEnd = 0;
    uint32 atActivated = 0;
    uint32 atEnded = 1;
    scene.OnCall([&](TestAbilityCall call, TestAbility&) noexcept {
        (call == TestAbilityCall::Activate ? atActivate : atEnd) = abilities.TagCount(rooted);
    });
    const AbilityWatchHandle watch = scene.Watch([&](const AbilityEvent& event) noexcept {
        (event.kind == AbilityEventKind::Activated ? atActivated : atEnded) =
            abilities.TagCount(rooted);
    });
    CHECK(scene.Started(ability) && atActivated == 1 && atActivate == 1);
    REQUIRE(scene.Object(ability).End());
    CHECK(atEnd == 1 && atEnded == 0 && abilities.TagCount(rooted) == 0);
}

// 알림을 받는 쪽은 능력의 태그에 맞춰진 수치를 읽는다.
TEST(AbilityActivation_WatchersReadSettledAttributes) {
    AbilityListScene scene;
    const ability_test::VitalKeys keys;
    const ObjectHandle effect = scene.assets.Effect();
    scene.assets.Edit(effect).durationPolicy = EffectDurationPolicy::Infinite;
    const ObjectHandle magnitude = scene.assets.Leveled(effect, 50.0f);
    const ObjectHandle change =
        scene.assets.Modifier(effect, "maxHealth", AttributeOp::Add, magnitude);
    scene.assets.AddTag(scene.assets.Get<EffectModifier>(change).targetTags.required,
                        "State.Rooted");
    AbilitySystemComponent& abilities = scene.Abilities();
    const auto spec =
        abilities.MakeEffectSpec(scene.assets.Built(effect), AbilityTemplateSet::Root, 1.0f);
    REQUIRE(spec);
    REQUIRE(abilities.ApplyEffect(spec.Value()));
    const ObjectHandle definition = scene.Definition();
    scene.assets.AddTag(scene.Edit(definition).ownedTags, "State.Rooted");
    const AbilityHandle ability = scene.Give(definition);
    float seen = 0.0f;
    const AbilityWatchHandle watch = scene.Watch([&](const AbilityEvent&) noexcept {
        seen = scene.world.Current(scene.component, keys.maxHealth);
    });
    CHECK(scene.Started(ability) && seen == 150.0f);
    REQUIRE(scene.Object(ability).End());
    CHECK(seen == 100.0f);
}

// 태그를 듣는 쪽이 능력을 시작하고 끝낸다. 능력의 태그가 효과를 억제한다.
TEST(AbilityActivation_MixesWithTagsAndEffects) {
    AbilityListScene scene;
    AbilityLogs logs;
    AbilitySystemComponent& abilities = scene.Abilities();
    const ObjectHandle effect = scene.assets.Effect();
    scene.assets.Edit(effect).durationPolicy = EffectDurationPolicy::Infinite;
    scene.assets.AddTag(scene.assets.AddRule<EffectGrantedTags>(effect).tags, "Team");
    scene.assets.AddTag(scene.assets.AddRule<EffectTagConditions>(effect).ongoing.ignored,
                        "State.Rooted");
    const auto spec =
        abilities.MakeEffectSpec(scene.assets.Built(effect), AbilityTemplateSet::Root, 1.0f);
    REQUIRE(spec);
    REQUIRE(abilities.ApplyEffect(spec.Value()));
    const tags::TagId team = scene.world.Tag("Team");
    const ObjectHandle definition = scene.Definition();
    scene.assets.AddTag(scene.Edit(definition).ownedTags, "State.Rooted");
    const AbilityHandle ability = scene.Give(definition);
    scene.journal.Clear();
    auto follow = AbilitySystemComponent::TagWatcher::TryCreate(
        scene.world.system, [&](const TagCountChange& change) noexcept {
            if (change.now != 0) {
                CHECK(scene.Started(ability) && abilities.TagCount(team) == 1);
            } else {
                CHECK(abilities.CancelAbility(ability).Value() == 1);
            }
        });
    REQUIRE(follow);
    const auto watch = abilities.WatchTag(scene.world.Tag("State.Stunned"), TagWatchKind::Presence,
                                          Move(follow.Value()));
    REQUIRE(watch);
    scene.AddOwned("State.Stunned");
    CHECK(scene.journal.Took("can1 Activated1 activate1") && abilities.TagCount(team) == 0);
    REQUIRE(abilities.RemoveLooseTag(scene.world.Tag("State.Stunned")));
    CHECK(scene.journal.Took("end1! Ended1!") && abilities.TagCount(team) == 1 && logs.Took(0));
}

// 능력이 막은 태그는 막은 수만큼 풀려야 풀린다.
TEST(AbilityActivation_BlocksOtherAbilities) {
    AbilityListScene scene;
    AbilitySystemComponent& abilities = scene.Abilities();
    const ObjectHandle blocker = scene.Definition();
    scene.assets.AddTag(scene.Edit(blocker).blockAbilities, "Ability");
    const ObjectHandle dash = scene.Definition();
    scene.assets.AddTag(scene.Edit(dash).abilityTags, "Ability.Dash");
    const AbilityHandle one = scene.Give(blocker);
    const AbilityHandle two = scene.Give(blocker);
    const AbilityHandle target = scene.Give(dash);
    const AbilityHandle plain = scene.Give(scene.Definition());
    REQUIRE(scene.Started(target));
    CHECK(scene.Started(one) && scene.Started(two));
    // 도는 능력은 그대로다.
    CHECK(abilities.IsAbilityActive(target));
    REQUIRE(scene.Object(target).End());
    CHECK(abilities.AreAbilitiesBlocked(scene.Tags({"Ability.Dash"})));
    CHECK(!abilities.AreAbilitiesBlocked(scene.Tags({"Team"})));
    CHECK(scene.Refused(target, AbilityFailure::TagsBlocked));
    // 태그가 없는 능력은 막히지 않는다.
    CHECK(scene.Started(plain));

    REQUIRE(scene.Object(one).End());
    CHECK(scene.Refused(target, AbilityFailure::TagsBlocked));
    // 도는 동안 풀고 다시 막을 수 있다. 두 번 불러도 한 번이다.
    TestAbility& last = scene.Object(two);
    REQUIRE(last.SetBlocking(false));
    REQUIRE(last.SetBlocking(false));
    CHECK(scene.Started(target));
    REQUIRE(scene.Object(target).End());
    REQUIRE(last.SetBlocking(true));
    REQUIRE(last.SetBlocking(true));
    CHECK(scene.Refused(target, AbilityFailure::TagsBlocked));
    REQUIRE(last.End());
    CHECK(scene.Started(target));
}

TEST(AbilityActivation_GameBlocksAndUnblocks) {
    AbilityListScene scene;
    AbilityLogs logs;
    AbilitySystemComponent& abilities = scene.Abilities();
    const tags::TagIdSet attacks = scene.Tags({"Ability.Attack"});
    // 줄 때 더한 태그도 본다.
    const tags::TagId heavy = scene.world.Tag("Ability.Attack.Heavy");
    const AbilityHandle ability =
        scene.Give(scene.Definition(), 1.0f, {.dynamicTags = Span<const tags::TagId>(&heavy, 1)});
    REQUIRE(abilities.BlockAbilities(attacks));
    REQUIRE(abilities.BlockAbilities(attacks));
    REQUIRE(abilities.UnblockAbilities(attacks));
    CHECK(scene.Refused(ability, AbilityFailure::TagsBlocked) && logs.Took(0));
    REQUIRE(abilities.UnblockAbilities(attacks));
    CHECK(scene.Started(ability) && logs.Took(0));
    REQUIRE(abilities.UnblockAbilities(attacks));
    CHECK(logs.Took(0, 1, "asked to unblock 1 ability tags"));
}

TEST(AbilityActivation_CancelsOtherAbilities) {
    AbilityListScene scene;
    AbilitySystemComponent& abilities = scene.Abilities();
    const ObjectHandle dash = scene.Definition();
    scene.assets.AddTag(scene.Edit(dash).abilityTags, "Ability.Dash");
    const ObjectHandle breaker = scene.Definition();
    scene.assets.AddTag(scene.Edit(breaker).abilityTags, "Ability.Dash");
    scene.assets.AddTag(scene.Edit(breaker).cancelAbilities, "Ability");
    const AbilityHandle weak = scene.Give(dash);
    const AbilityHandle stubborn = scene.Give(dash);
    const AbilityHandle strong = scene.Give(breaker);
    REQUIRE(scene.Started(weak) && scene.Started(stubborn));
    REQUIRE(scene.Object(stubborn).SetCancelable(false));
    CHECK(scene.Object(stubborn).Cancel().Error() == ErrorCode::Unsupported);
    scene.journal.Clear();
    // 자기 자신은 취소하지 않는다.
    CHECK(scene.Started(strong));
    CHECK(scene.journal.Took("can3 end1! Ended1! Activated3 activate3"));
    CHECK(abilities.IsAbilityActive(stubborn) && abilities.IsAbilityActive(strong));
    // 다음 시작에서는 다시 취소된다.
    REQUIRE(scene.Object(stubborn).End());
    REQUIRE(scene.Started(stubborn));
    const auto cancelled = abilities.CancelAbility(stubborn);
    CHECK(cancelled && cancelled.Value() == 1);
}

TEST(AbilityActivation_CancelsByTags) {
    AbilityListScene scene;
    AbilitySystemComponent& abilities = scene.Abilities();
    AbilityHandle given[4];
    const char* const names[] = {"Ability.Attack.Heavy", "Ability.Attack.Light", "Ability.Dash",
                                 "Team"};
    for (usize index = 0; index < 4; ++index) {
        const tags::TagId tag = scene.world.Tag(names[index]);
        given[index] =
            scene.Give(scene.Definition(), 1.0f, {.dynamicTags = Span<const tags::TagId>(&tag, 1)});
    }

    const auto startAll = [&]() noexcept {
        for (const AbilityHandle& ability : given) {
            if (!abilities.IsAbilityActive(ability)) {
                CHECK(scene.Started(ability));
            }
        }
    };
    const auto active = [&](bool a, bool b, bool c, bool d) noexcept {
        return abilities.IsAbilityActive(given[0]) == a &&
               abilities.IsAbilityActive(given[1]) == b &&
               abilities.IsAbilityActive(given[2]) == c && abilities.IsAbilityActive(given[3]) == d;
    };
    const tags::TagIdSet every = scene.Tags({"Ability"});
    const tags::TagIdSet attacks = scene.Tags({"Ability.Attack"});
    startAll();
    CHECK(abilities.CancelAbilities(&attacks).Value() == 2 && active(false, false, true, true));
    startAll();
    CHECK(abilities.CancelAbilities(&every, &attacks).Value() == 1);
    CHECK(active(true, true, false, true));
    startAll();
    CHECK(abilities.CancelAbilities(&every, nullptr, given[1]).Value() == 2);
    CHECK(active(false, true, false, true));
    startAll();
    CHECK(abilities.CancelAbilities(nullptr).Value() == 4 && active(false, false, false, false));
    tags::TagDictionary other(scene.world.system);
    const tags::TagIdSet foreign(other, scene.world.system);
    CHECK(abilities.CancelAbilities(&foreign).Error() == ErrorCode::InvalidArgument);
    CHECK(abilities.CancelAbilities(nullptr, &foreign).Error() == ErrorCode::InvalidArgument);
}

// 하나의 끝이 새로 시작한 능력은 이번 취소에 들지 않는다.
TEST(AbilityActivation_CancelsOnlyWhatRanBefore) {
    AbilityListScene scene;
    const AbilityHandle first = scene.Give(scene.Definition());
    const AbilityHandle second = scene.Give(scene.Definition());
    REQUIRE(scene.Started(first) && scene.Started(second));
    bool restarted = false;
    const AbilityWatchHandle watch = scene.Watch([&](const AbilityEvent& event) noexcept {
        if (event.kind == AbilityEventKind::Ended && event.ability == first && !restarted) {
            restarted = true;
            // 아직 취소하지 않은 둘째를 스스로 끝내고 다시 시작한다.
            CHECK(scene.Object(second).End() && scene.Started(second));
        }
    });
    CHECK(scene.Abilities().CancelAbilities(nullptr).Value() == 1);
    CHECK(restarted && scene.Abilities().IsAbilityActive(second));
}

TEST(AbilityActivation_RetriggerEndsTheLastRun) {
    AbilityListScene scene;
    const ObjectHandle definition = scene.Definition();
    scene.Edit(definition).retrigger = true;
    const AbilityHandle ability = scene.Give(definition);
    REQUIRE(scene.Started(ability));
    scene.journal.Clear();
    CHECK(scene.Started(ability));
    CHECK(scene.journal.Took("can1 end1 Ended1 Activated1 activate1"));
    // 시작하지 못하면 앞의 것이 계속 돈다.
    scene.probe.allows = false;
    CHECK(scene.Refused(ability, AbilityFailure::Rejected));
    CHECK(scene.journal.Took("can1 Failed1Rejected"));
    CHECK(scene.Abilities().IsAbilityActive(ability));
}

// 자기 함수 안에서 스스로를 다시 시작시키면 그 함수가 끝난 뒤에 한 번 시작한다.
TEST(AbilityActivation_RestartingItselfWaits) {
    AbilityListScene scene;
    AbilitySystemComponent& abilities = scene.Abilities();
    const ObjectHandle definition = scene.Definition();
    scene.Edit(definition).retrigger = true;
    const AbilityHandle ability = scene.Give(definition);
    scene.journal.Clear();
    const auto isDeferred = [&]() noexcept {
        return scene.Start(ability).outcome == AbilityActivationOutcome::Deferred;
    };
    TestAbilityCall at = TestAbilityCall::Activate;
    bool done = false;
    scene.OnCall([&](TestAbilityCall call, TestAbility&) noexcept {
        if (call == at && !done) {
            done = true;
            CHECK(isDeferred() && isDeferred());
        }
    });
    CHECK(scene.Started(ability));
    CHECK(scene.journal.Took("can1 Activated1 activate1 can1 end1 Ended1 Activated1 activate1"));
    at = TestAbilityCall::End;
    done = false;
    REQUIRE(scene.Object(ability).End());
    CHECK(scene.journal.Took("end1 Ended1 can1 Activated1 activate1"));
    CHECK(abilities.IsAbilityActive(ability));
    // 그 사이에 뺀 능력은 시작하지 않는다.
    done = true;
    scene.OnCall([&](TestAbilityCall call, TestAbility&) noexcept {
        if (call == TestAbilityCall::End && abilities.HasAbility(ability)) {
            CHECK(abilities.RemoveAbility(ability) && isDeferred());
        }
    });
    REQUIRE(scene.Object(ability).End());
    CHECK(scene.journal.Took("end1 Ended1 removed1 Removed1"));
}

// 밖에서 다시 시작시켜 끝나는 가운데 스스로를 다시 시작시키면 밖에서 시킨 시작 하나로 된다.
TEST(AbilityActivation_RestartingWhileRetriggeredStartsOnce) {
    AbilityListScene scene;
    AbilityLogs logs;
    const ObjectHandle definition = scene.Definition();
    scene.Edit(definition).retrigger = true;
    const AbilityHandle ability = scene.Give(definition);
    REQUIRE(scene.Started(ability));
    scene.journal.Clear();
    scene.OnCall([&](TestAbilityCall call, TestAbility&) noexcept {
        if (call == TestAbilityCall::End && scene.Abilities().HasAbility(ability)) {
            CHECK(scene.Start(ability).outcome == AbilityActivationOutcome::Deferred);
        }
    });
    CHECK(scene.Started(ability));
    CHECK(scene.journal.Took("can1 end1 Ended1 Activated1 activate1") && logs.Took(0));
    // 다음에 끝날 때는 다시 미룬다.
    REQUIRE(scene.Object(ability).End());
    CHECK(scene.journal.Took("end1 Ended1 can1 Activated1 activate1") && logs.Took(0));
}

// 다른 능력은 미루지 않고 시작한다.
TEST(AbilityActivation_AbilitiesStartEachOther) {
    AbilityListScene scene;
    const AbilityHandle first = scene.Give(scene.Definition());
    const AbilityHandle second = scene.Give(scene.Definition());
    scene.journal.Clear();
    scene.OnCall([&](TestAbilityCall call, TestAbility& ability) noexcept {
        if (call == TestAbilityCall::Activate && ability.GrantHandle() == first) {
            CHECK(scene.Started(second));
        }
    });
    CHECK(scene.Started(first));
    CHECK(scene.journal.Took("can1 Activated1 activate1 can2 Activated2 activate2"));
}

TEST(AbilityActivation_StopsWhenTooDeep) {
    AbilityListScene scene;
    AbilityLogs logs;
    constexpr usize Count = detail::AbilityWorldState::MaxDepth + 1;
    Array<AbilityHandle> chain(scene.world.system);
    const ObjectHandle definition = scene.Definition();
    for (usize index = 0; index < Count; ++index) {
        REQUIRE(chain.TryPushBack(scene.Give(definition)));
    }

    AbilityActivation last;
    scene.OnCall([&](TestAbilityCall call, TestAbility& ability) noexcept {
        const usize next = static_cast<usize>(ability.GrantHandle().serial);
        if (call == TestAbilityCall::Activate && next < Count) {
            // 바깥의 시작은 성공으로 돌아온다.
            const AbilityActivation activated = scene.Start(chain[next]);
            last = activated.IsStarted() ? last : activated;
        }
    });
    CHECK(scene.Started(chain[0]));
    CHECK(last.outcome == AbilityActivationOutcome::Refused);
    CHECK(last.failure == AbilityFailure::Rejected);
    CHECK(logs.Took(1, 0, "start each other too deep"));
    CHECK(scene.Abilities().IsAbilityActive(chain[Count - 2]));
    CHECK(!scene.Abilities().IsAbilityActive(chain[Count - 1]));
}

// 실패를 듣고 또 시작시키는 감시자도 같은 한도에서 끊긴다. 끊는 거절은 알리지 않는다.
TEST(AbilityActivation_RetryingOnFailureStops) {
    AbilityListScene scene;
    AbilityLogs logs;
    const AbilityHandle ability = scene.Give(scene.Definition());
    AbilitySystemComponent& abilities = scene.Abilities();
    scene.recording.Reset();
    scene.probe.onCall.Reset();
    uint32 failures = 0;
    uint32 tooDeep = 0;
    const AbilityWatchHandle watch = scene.Watch([&](const AbilityEvent& event) noexcept {
        if (event.kind == AbilityEventKind::Failed) {
            ++failures;
            const auto again = abilities.TryActivate(ability);
            tooDeep += again && again.Value().failure == AbilityFailure::Rejected ? 1u : 0u;
        }
    });
    REQUIRE(abilities.SetActivationInhibited(true));
    CHECK(scene.Refused(ability, AbilityFailure::Inhibited) && tooDeep == 1);
    CHECK(failures == detail::AbilityWorldState::MaxDepth);
    CHECK(logs.Took(1, 0, "start each other too deep"));
    // 능력이 스스로 거절하면 다시 시작하기는 미뤄지고, 미룬 일의 한도에서 끊긴다.
    REQUIRE(abilities.SetActivationInhibited(false));
    scene.probe.allows = false;
    failures = 0;
    CHECK(scene.Refused(ability, AbilityFailure::Rejected) && tooDeep == 1);
    CHECK(failures == detail::AbilityList::MaxChanges + 1);
    CHECK(logs.Took(1, 0, "without end"));
}

// 취소당한 능력이 시작하던 능력을 끝내면 OnActivate를 부르지 않는다.
TEST(AbilityActivation_CanBeCancelledWhileStarting) {
    AbilityListScene scene;
    AbilitySystemComponent& abilities = scene.Abilities();
    const ObjectHandle dash = scene.Definition();
    scene.assets.AddTag(scene.Edit(dash).abilityTags, "Ability.Dash");
    const ObjectHandle breaker = scene.Definition();
    scene.assets.AddTag(scene.Edit(breaker).cancelAbilities, "Ability");
    scene.assets.AddTag(scene.Edit(breaker).ownedTags, "State.Rooted");
    scene.assets.AddTag(scene.Edit(breaker).blockAbilities, "Team");
    const AbilityHandle victim = scene.Give(dash);
    const AbilityHandle starting = scene.Give(breaker);
    REQUIRE(scene.Started(victim));
    scene.journal.Clear();
    scene.OnCall([&](TestAbilityCall call, TestAbility& ability) noexcept {
        if (call == TestAbilityCall::End && ability.GrantHandle() == victim) {
            CHECK(abilities.CancelAbility(starting).Value() == 1);
        }
    });
    CHECK(scene.Refused(starting, AbilityFailure::Cancelled));
    CHECK(scene.journal.Took("can2 end1! Ended1! Failed2Cancelled"));
    CHECK(abilities.TagCount(scene.world.Tag("State.Rooted")) == 0);
    CHECK(!abilities.AreAbilitiesBlocked(scene.Tags({"Team"})));
}

// Activated를 들은 쪽이 끝내면 Ended까지 짝을 맞춘다.
TEST(AbilityActivation_CanBeCancelledByAWatcher) {
    AbilityListScene scene;
    const AbilityHandle ability = scene.Give(scene.Definition());
    scene.journal.Clear();
    const AbilityWatchHandle watch = scene.Watch([&](const AbilityEvent& event) noexcept {
        if (event.kind == AbilityEventKind::Activated) {
            CHECK(scene.Abilities().CancelAbility(ability).Value() == 1);
        }
    });
    CHECK(scene.Refused(ability, AbilityFailure::Cancelled));
    CHECK(scene.journal.Took("can1 Activated1 Ended1!"));
}

TEST(AbilityActivation_PerExecutionMakesAnObjectEachTime) {
    AbilityListScene scene;
    AbilitySystemComponent& abilities = scene.Abilities();
    const ObjectHandle definition = scene.Definition();
    scene.Edit(definition).instancing = AbilityInstancing::PerExecution;
    REQUIRE(scene.assets.AddParameter(definition, "power", PropertyBagPropertyType::Int32)
                .SetInt64("power", 5));
    const AbilityHandle ability = scene.Give(definition);
    TestAbility* runs[2] = {};
    usize count = 0;
    scene.OnCall([&](TestAbilityCall call, TestAbility& object) noexcept {
        if (call == TestAbilityCall::Activate && count < 2) {
            runs[count++] = &object;
        }
    });
    CHECK(scene.Started(ability) && scene.Started(ability));
    CHECK(scene.journal.Took("granted1 Granted1 can1 Activated1 activate1 can1 Activated1 "
                             "activate1"));
    REQUIRE(count == 2 && runs[0] != runs[1]);
    TestAbility& asked = scene.Object(ability);
    CHECK(&asked != runs[0] && &asked != runs[1] && !asked.IsActive());
    CHECK(asked.activations == 0 && runs[0]->activations == 1 && runs[1]->power == 5);
    REQUIRE(runs[0]->End());
    CHECK(scene.journal.Took("end1 Ended1") && abilities.IsAbilityActive(ability));
    CHECK(runs[0]->AbilitySystem() == nullptr && runs[0]->End().Error() == ErrorCode::NotReady);
    CHECK(scene.Started(ability));
    const auto cancelled = abilities.CancelAbility(ability);
    CHECK(cancelled && cancelled.Value() == 2 && !abilities.IsAbilityActive(ability));
    CHECK(scene.journal.Took("can1 Activated1 activate1 end1! Ended1! end1! Ended1!"));
}

// PerExecution은 자기 함수 안에서도 바로 또 시작한다. 모두 끝나야 뺀다.
TEST(AbilityActivation_PerExecutionStartsInsideItself) {
    AbilityListScene scene;
    AbilitySystemComponent& abilities = scene.Abilities();
    const ObjectHandle definition = scene.Definition();
    scene.Edit(definition).instancing = AbilityInstancing::PerExecution;
    const AbilityHandle ability = scene.Give(definition);
    scene.journal.Clear();
    TestAbility* outer = nullptr;
    TestAbility* inner = nullptr;
    scene.OnCall([&](TestAbilityCall call, TestAbility& object) noexcept {
        if (call != TestAbilityCall::Activate) {
            return;
        }

        if (outer == nullptr) {
            outer = &object;
            CHECK(scene.Started(ability));
        } else {
            inner = &object;
        }
    });
    CHECK(scene.Started(ability));
    CHECK(scene.journal.Took("can1 Activated1 activate1 can1 Activated1 activate1"));
    REQUIRE(outer != nullptr && inner != nullptr);
    REQUIRE(abilities.RemoveAbility(ability, AbilityRemoval::WhenEnded));
    REQUIRE(outer->End());
    CHECK(abilities.HasAbility(ability));
    REQUIRE(inner->End());
    CHECK(scene.journal.Took("end1 Ended1 end1 Ended1 removed1 Removed1"));
}

TEST(AbilityActivation_ByTagsAndByDefinition) {
    AbilityListScene scene;
    AbilitySystemComponent& abilities = scene.Abilities();
    const ObjectHandle heavy = scene.Definition();
    scene.assets.AddTag(scene.Edit(heavy).abilityTags, "Ability.Dash");
    scene.assets.AddTag(scene.Edit(heavy).abilityTags, "Team");
    const ObjectHandle light = scene.Definition();
    scene.assets.AddTag(scene.Edit(light).abilityTags, "Ability.Dash");
    const AbilityHandle first = scene.Give(light);
    const AbilityHandle second = scene.Give(heavy);
    const AbilityHandle third = scene.Give(light);
    scene.journal.Clear();
    // 태그를 모두 가진 능력만이다.
    CHECK(abilities.TryActivateByTags(scene.Tags({"Ability", "Team"})).Value() == 1);
    CHECK(abilities.IsAbilityActive(second));
    // 이미 도는 것은 세지 않는다.
    CHECK(abilities.TryActivateByTags(scene.Tags({"Ability.Dash"})).Value() == 2);
    CHECK(scene.journal.Took("can2 Activated2 activate2 can1 Activated1 activate1 "
                             "Failed2AlreadyActive can3 Activated3 activate3"));
    CHECK(abilities.TryActivateByTags(scene.Tags({"State.Rooted"})).Value() == 0);

    REQUIRE(abilities.CancelAbilities(nullptr));
    scene.journal.Clear();
    SoftObjectRef<AbilityDefinition> ref(scene.world.system);
    REQUIRE(ref.TryAssign(abilities.AbilityData(first)->asset, StringView()));
    // 먼저 받은 하나다.
    const auto activated = abilities.TryActivateDefinition(ref);
    CHECK(activated && activated.Value().IsStarted() && abilities.IsAbilityActive(first));
    CHECK(!abilities.IsAbilityActive(third));
    REQUIRE(ref.TryAssign(asset_test::FixedId(1), StringView()));
    CHECK(abilities.TryActivateDefinition(ref).Error() == ErrorCode::NotFound);
}

// 태그로 시작하는 동안 뺀 능력은 건너뛴다.
TEST(AbilityActivation_ByTagsSkipsWhatIsGone) {
    AbilityListScene scene;
    AbilityLogs logs;
    AbilitySystemComponent& abilities = scene.Abilities();
    const ObjectHandle dash = scene.Definition();
    scene.assets.AddTag(scene.Edit(dash).abilityTags, "Ability.Dash");
    (void)scene.Give(dash);
    (void)scene.Give(dash);
    scene.journal.Clear();
    // 빈 태그 집합은 아무것도 고르지 않는다.
    const auto none = abilities.TryActivateByTags(scene.Tags({}));
    CHECK(none && none.Value() == 0 && scene.journal.Took(""));
    scene.OnCall([&](TestAbilityCall call, TestAbility&) noexcept {
        if (call == TestAbilityCall::Activate) {
            scene.LeaveNow();
        }
    });
    const auto started = abilities.TryActivateByTags(scene.Tags({"Ability.Dash"}));
    CHECK(started && started.Value() == 1 && logs.Took(0));
    CHECK(scene.journal.Took("can1 Activated1 activate1 end1! Ended1! removed1 Removed1 removed2 "
                             "Removed2"));
}

// 어느 할당이 실패해도 태그와 막기, 도는 상태가 어긋나지 않는다.
TEST(AbilityActivation_SurvivesOutOfMemory) {
    for (const AbilityInstancing instancing :
         {AbilityInstancing::PerActor, AbilityInstancing::PerExecution}) {
        AbilityListScene scene;
        AbilitySystemComponent& abilities = scene.Abilities();
        const ObjectHandle definition = scene.Definition();
        scene.Edit(definition).instancing = instancing;
        scene.assets.AddTag(scene.Edit(definition).ownedTags, "State.Rooted");
        scene.assets.AddTag(scene.Edit(definition).ownedTags, "State.Stunned.Long");
        scene.assets.AddTag(scene.Edit(definition).blockAbilities, "Team");
        scene.assets.AddTag(scene.Edit(definition).cancelAbilities, "Ability.Dash");
        const ObjectHandle dash = scene.Definition();
        scene.assets.AddTag(scene.Edit(dash).abilityTags, "Ability.Dash");
        const AbilityHandle victim = scene.Give(dash);
        scene.recording.Reset();
        bool finished = false;
        uint32 failures = 0;
        for (uint32 attempt = 1; !finished; ++attempt) {
            const AbilityHandle ability = scene.Give(definition);
            if (!abilities.IsAbilityActive(victim)) {
                REQUIRE(scene.Started(victim));
            }

            scene.world.memory.FailOnAttempt(attempt);
            const auto activated = abilities.TryActivate(ability);
            finished = scene.world.memory.Attempts() < attempt;
            scene.world.memory.DisableFailure();
            const bool isActive = activated.IsOk();
            CHECK(isActive ? activated.Value().IsStarted()
                           : activated.Error() == ErrorCode::OutOfMemory);
            CHECK(abilities.IsAbilityActive(ability) == isActive);
            CHECK(abilities.TagCount(scene.world.Tag("State.Rooted")) == (isActive ? 1u : 0u));
            CHECK(abilities.TagCount(scene.world.Tag("State.Stunned.Long")) ==
                  (isActive ? 1u : 0u));
            CHECK(abilities.AreAbilitiesBlocked(scene.Tags({"Team"})) == isActive);
            failures += isActive ? 0u : 1u;
            REQUIRE(abilities.RemoveAbility(ability));
            CHECK(!abilities.AreAbilitiesBlocked(scene.Tags({"Team"})));
            CHECK(abilities.TagCount(scene.world.Tag("State.Rooted")) == 0);
        }

        CHECK(failures > 2);
    }
}

} // namespace ability_activation_tests_file
} // namespace rocks::test
