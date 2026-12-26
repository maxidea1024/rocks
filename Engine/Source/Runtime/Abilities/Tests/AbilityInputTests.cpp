#include "AbilityListTestSupport.h"

#include <Abilities/AbilityInputStart.h>
#include <Abilities/AbilityStartCause.h>
#include <Abilities/AbilityTrigger.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/UniquePtr.h>

// 능력이 입력을 듣는 일이다(Docs/Design/Abilities 6.7절).
namespace rocks::test {

namespace ability_input_tests_file {

namespace {

using ability_test::AbilityListScene;
using ability_test::AbilityLogs;
using ability_test::TestAbility;
using ability_test::TestAbilityCall;

constexpr StringView PrimaryTag = "Input.Primary";
constexpr StringView AimedTag = "Input.Primary.Aimed";
constexpr StringView DashInputTag = "Input.Dash";
constexpr StringView StunnedTag = "State.Stunned";

struct InputScene : AbilityListScene {
    // 끝내 줄 때까지 도는 능력이고 input을 듣는다.
    AbilityHandle Listen(StringView input, AbilityInputStart start = AbilityInputStart::OnPressed,
                         bool endsAtOnce = false) noexcept {
        const ObjectHandle definition = Definition();
        Edit(definition).inputStart = start;
        if (endsAtOnce) {
            CHECK(assets.AddParameter(definition, "endsAtOnce", PropertyBagPropertyType::Bool)
                      .SetBool("endsAtOnce", true));
        }

        return GiveListening(definition, input);
    }

    AbilityHandle GiveListening(ObjectHandle definition, StringView input) noexcept {
        const AbilityHandle given = Give(definition, 1.0f, {.inputTag = world.Tag(input)});
        journal.Clear();
        return given;
    }

    bool Press(StringView input) noexcept {
        return Abilities().PressInput(world.Tag(input)).IsOk();
    }

    bool Release(StringView input) noexcept {
        return Abilities().ReleaseInput(world.Tag(input)).IsOk();
    }

    bool IsActive(const AbilityHandle& ability) noexcept {
        return Abilities().IsAbilityActive(ability);
    }
};

} // namespace

TEST(AbilityInput_PressStartsAndReleaseTells) {
    InputScene scene;
    const AbilityHandle first = scene.Listen(PrimaryTag);
    const AbilityHandle other = scene.Listen(DashInputTag);
    const AbilityHandle child = scene.Listen(AimedTag);
    CHECK(scene.Abilities().AbilityInputTag(first) == scene.world.Tag(PrimaryTag));
    REQUIRE(scene.Press(PrimaryTag));
    CHECK(scene.journal.Took("can1 Activated1 activate1"));
    CHECK(scene.Object(first).IsInputHeld() && !scene.Object(other).IsInputHeld());
    CHECK(!scene.IsActive(other) && !scene.IsActive(child));

    REQUIRE(scene.Release(PrimaryTag));
    CHECK(scene.journal.Took("release1") && !scene.Object(first).IsInputHeld());
    // 이미 돌고 있으면 신호만 간다.
    REQUIRE(scene.Press(PrimaryTag) && scene.Release(PrimaryTag));
    CHECK(scene.journal.Took("press1 release1"));
    // 누르지 않은 것을 뗀다.
    REQUIRE(scene.Release(PrimaryTag) && scene.Release(DashInputTag));
    CHECK(scene.journal.Took(""));
}

// 버튼 둘이 한 태그를 누르면 하나라도 눌린 동안 눌린 것이다.
TEST(AbilityInput_CountsPresses) {
    InputScene scene;
    const AbilityHandle ability = scene.Listen(PrimaryTag);
    REQUIRE(scene.Press(PrimaryTag) && scene.Press(PrimaryTag));
    CHECK(scene.journal.Took("can1 Activated1 activate1"));
    REQUIRE(scene.Release(PrimaryTag));
    CHECK(scene.journal.Took("") && scene.Object(ability).IsInputHeld());
    REQUIRE(scene.Release(PrimaryTag));
    CHECK(scene.journal.Took("release1"));
}

TEST(AbilityInput_NeverOnlyListens) {
    InputScene scene;
    const AbilityHandle ability = scene.Listen(PrimaryTag, AbilityInputStart::Never);
    REQUIRE(scene.Press(PrimaryTag) && scene.world.Frame() && scene.Release(PrimaryTag));
    CHECK(scene.journal.Took(""));
    REQUIRE(scene.Started(ability));
    scene.journal.Clear();
    REQUIRE(scene.Press(PrimaryTag) && scene.Release(PrimaryTag));
    CHECK(scene.journal.Took("press1 release1"));
}

// 연사 무기다. 한 프레임에 한 번씩 되풀이한다.
TEST(AbilityInput_WhileHeldRepeats) {
    InputScene scene;
    const AbilityHandle ability = scene.Listen(PrimaryTag, AbilityInputStart::WhileHeld, true);
    REQUIRE(scene.Press(PrimaryTag));
    CHECK(scene.journal.Took("can1 Activated1 activate1 end1 Ended1"));
    for (uint32 frame = 0; frame < 2; ++frame) {
        REQUIRE(scene.world.Frame());
        // 조용히 물은 뒤 시작한다.
        CHECK(scene.journal.Took("can1 can1 Activated1 activate1 end1 Ended1"));
    }

    REQUIRE(scene.Release(PrimaryTag) && scene.world.Frame());
    CHECK(scene.journal.Took("") && !scene.IsActive(ability));
    // 한 번만 시작하는 능력은 누르고 있어도 되풀이하지 않는다.
    (void)scene.Listen(DashInputTag, AbilityInputStart::OnPressed, true);
    REQUIRE(scene.Press(DashInputTag));
    CHECK(scene.journal.Took("can2 Activated2 activate2 end2 Ended2"));
    REQUIRE(scene.world.Frame());
    CHECK(scene.journal.Took(""));
}

// 막힌 까닭은 누를 때 한 번만 알린다.
TEST(AbilityInput_WhileHeldWaitsQuietly) {
    InputScene scene;
    const AbilityHandle ability = scene.Listen(PrimaryTag, AbilityInputStart::WhileHeld);
    scene.probe.allows = false;
    REQUIRE(scene.Press(PrimaryTag));
    CHECK(scene.journal.Took("can1 Failed1Rejected"));
    REQUIRE(scene.world.Frame());
    CHECK(scene.journal.Took("can1"));
    REQUIRE(scene.Abilities().SetActivationInhibited(true) && scene.world.Frame());
    CHECK(scene.journal.Took(""));
    REQUIRE(scene.Abilities().SetActivationInhibited(false));
    scene.probe.allows = true;
    REQUIRE(scene.world.Frame());
    CHECK(scene.journal.Took("can1 can1 Activated1 activate1"));
    // 도는 동안에는 묻지 않는다.
    REQUIRE(scene.world.Frame());
    CHECK(scene.journal.Took("") && scene.IsActive(ability));
}

// 무기를 바꾸자마자 새 무기가 나가지 않는다.
TEST(AbilityInput_AbilityGivenWhileHeldNeedsANewPress) {
    InputScene scene;
    REQUIRE(scene.Press(PrimaryTag));
    const AbilityHandle ability = scene.Listen(PrimaryTag, AbilityInputStart::WhileHeld);
    REQUIRE(scene.world.Frame());
    CHECK(scene.journal.Took("") && !scene.Object(ability).IsInputHeld());
    REQUIRE(scene.Started(ability));
    scene.journal.Clear();
    REQUIRE(scene.Release(PrimaryTag));
    CHECK(scene.journal.Took(""));
    REQUIRE(scene.Press(PrimaryTag));
    CHECK(scene.journal.Took("press1"));
}

TEST(AbilityInput_ChangingTheTagReleases) {
    InputScene scene;
    const AbilityHandle ability = scene.Listen(PrimaryTag);
    REQUIRE(scene.Press(PrimaryTag) && scene.Press(DashInputTag));
    scene.journal.Clear();
    AbilitySystemComponent& abilities = scene.Abilities();
    REQUIRE(abilities.SetAbilityInputTag(ability, scene.world.Tag(PrimaryTag)));
    CHECK(scene.journal.Took(""));
    REQUIRE(abilities.SetAbilityInputTag(ability, scene.world.Tag(DashInputTag)));
    CHECK(scene.journal.Took("release1") && !scene.Object(ability).IsInputHeld());
    REQUIRE(scene.Release(PrimaryTag) && scene.Release(DashInputTag));
    CHECK(scene.journal.Took(""));
    REQUIRE(scene.Press(DashInputTag) && scene.Release(DashInputTag));
    CHECK(scene.journal.Took("press1 release1"));
    REQUIRE(abilities.SetAbilityInputTag(ability, {}));
    CHECK(!abilities.AbilityInputTag(ability).IsValid());
    REQUIRE(scene.Press(DashInputTag));
    CHECK(scene.journal.Took(""));
}

TEST(AbilityInput_BlockingRefusesEveryStart) {
    InputScene scene;
    AbilityLogs logs;
    const AbilityHandle aimed = scene.Listen(AimedTag);
    const AbilityHandle dash = scene.Listen(DashInputTag);
    AbilitySystemComponent& abilities = scene.Abilities();
    const tags::TagId primary = scene.world.Tag(PrimaryTag);
    REQUIRE(abilities.BlockInput(primary) && abilities.BlockInput(primary));
    // 상위 태그를 막으면 하위도 막힌다.
    CHECK(abilities.IsInputBlocked(primary) && abilities.IsInputBlocked(scene.world.Tag(AimedTag)));
    CHECK(!abilities.IsInputBlocked(scene.world.Tag(DashInputTag)));
    REQUIRE(scene.Press(AimedTag));
    CHECK(scene.journal.Took("Failed1InputBlocked"));
    CHECK(scene.Refused(aimed, AbilityFailure::InputBlocked) && scene.Started(dash));
    REQUIRE(abilities.UnblockInput(primary));
    CHECK(scene.Refused(aimed, AbilityFailure::InputBlocked));
    REQUIRE(abilities.UnblockInput(primary));
    CHECK(scene.Started(aimed));
    scene.journal.Clear();

    // 도는 능력의 신호는 막지 않는다. 하위 태그를 막아도 상위는 그대로다.
    REQUIRE(abilities.BlockInput(scene.world.Tag(AimedTag)) && scene.Release(AimedTag));
    CHECK(scene.journal.Took("release1") && !abilities.IsInputBlocked(primary) && logs.Took(0));
    CHECK(abilities.UnblockInput(primary) && logs.Took(0, 1, "Input.Primary"));
}

TEST(AbilityInput_RefusesWrongCalls) {
    InputScene scene;
    const AbilityHandle ability = scene.Listen(PrimaryTag);
    AbilitySystemComponent& abilities = scene.Abilities();
    const tags::TagId tag = scene.world.Tag(PrimaryTag);
    for (const ErrorCode error :
         {abilities.PressInput({}).Error(), abilities.ReleaseInput({}).Error(),
          abilities.BlockInput({}).Error(), abilities.UnblockInput({}).Error()}) {
        CHECK(error == ErrorCode::InvalidArgument);
    }

    CHECK(abilities.SetAbilityInputTag({}, tag).Error() == ErrorCode::NotFound);
    CHECK(!abilities.AbilityInputTag({}).IsValid() && !abilities.IsInputBlocked({}));

    // 조건을 묻는 동안에는 바꾸지 못한다.
    uint32 asked = 0;
    auto whileAsked = decltype(scene.probe.whileAsked)::TryCreate(
        scene.world.system, [&](const TestAbility&) noexcept {
            ++asked;
            CHECK(abilities.PressInput(tag).Error() == ErrorCode::Busy);
            CHECK(abilities.ReleaseInput(tag).Error() == ErrorCode::Busy);
            CHECK(abilities.BlockInput(tag).Error() == ErrorCode::Busy);
            CHECK(abilities.SetAbilityInputTag(ability, {}).Error() == ErrorCode::Busy);
            CHECK(abilities.UnbindInput().Error() == ErrorCode::Busy);
        });
    REQUIRE(whileAsked);
    scene.probe.whileAsked = Move(whileAsked.Value());
    CHECK(scene.Started(ability) && asked == 1);
    scene.probe.whileAsked.Reset();
}

// 콤보다. 누른 신호 안에서 스스로를 다시 시작시키면 그 함수가 끝난 뒤에 시작한다.
TEST(AbilityInput_PressCanRestartItself) {
    InputScene scene;
    const ObjectHandle definition = scene.Definition();
    scene.Edit(definition).retrigger = true;
    (void)scene.GiveListening(definition, PrimaryTag);
    scene.OnCall([](TestAbilityCall call, TestAbility& ability) noexcept {
        if (call == TestAbilityCall::InputPressed) {
            const auto again = ability.AbilitySystem()->TryActivate(ability.GrantHandle());
            CHECK(again && again.Value().outcome == AbilityActivationOutcome::Deferred);
        }
    });
    REQUIRE(scene.Press(PrimaryTag) && scene.Release(PrimaryTag));
    CHECK(scene.journal.Took("can1 Activated1 activate1 release1"));
    // 도는 능력을 누름이 저절로 다시 시작시키지는 않는다. 위의 hook이 시작시켰다.
    REQUIRE(scene.Press(PrimaryTag));
    CHECK(scene.journal.Took("press1 can1 end1 Ended1 Activated1 activate1"));
}

// 하나가 시작하며 입력을 떼면 남은 능력은 시작하지 않는다.
TEST(AbilityInput_ReleaseInsideAPress) {
    InputScene scene;
    (void)scene.Listen(PrimaryTag);
    const AbilityHandle second = scene.Listen(PrimaryTag);
    scene.OnCall([&](TestAbilityCall call, TestAbility&) noexcept {
        if (call == TestAbilityCall::Activate) {
            CHECK(scene.Release(PrimaryTag));
        }
    });
    REQUIRE(scene.Press(PrimaryTag));
    CHECK(scene.journal.Took("can1 Activated1 activate1 release1") && !scene.IsActive(second));
    // 신호 안에서 떼고 다시 누르면 남은 능력은 마지막 누름만 듣는다.
    bool again = true;
    scene.OnCall([&](TestAbilityCall call, TestAbility&) noexcept {
        if (call == TestAbilityCall::InputPressed && again) {
            again = false;
            CHECK(scene.Release(PrimaryTag) && scene.Press(PrimaryTag));
        }
    });
    REQUIRE(scene.Press(PrimaryTag));
    CHECK(scene.journal.Took("press1 release1 press1 can2 Activated2 activate2"));
    scene.probe.hook.Reset();
}

// 앞의 능력이 신호를 받고 입력을 되돌리면 뒤의 능력은 아무것도 듣지 않는다. 누름을 듣지 못한
// 능력이 뗌만 듣지 않는다.
TEST(AbilityInput_SignalsStayPaired) {
    InputScene scene;
    const AbilityHandle first = scene.Listen(PrimaryTag);
    const AbilityHandle second = scene.Listen(PrimaryTag);
    REQUIRE(scene.Started(first) && scene.Started(second));
    scene.journal.Clear();
    TestAbilityCall undone = TestAbilityCall::InputPressed;
    scene.OnCall([&](TestAbilityCall call, TestAbility& ability) noexcept {
        if (call == undone && ability.GrantHandle() == first) {
            CHECK(call == TestAbilityCall::InputPressed ? scene.Release(PrimaryTag)
                                                        : scene.Press(PrimaryTag));
        }
    });
    REQUIRE(scene.Press(PrimaryTag));
    CHECK(scene.journal.Took("press1 release1"));
    undone = TestAbilityCall::End;
    REQUIRE(scene.Press(PrimaryTag));
    CHECK(scene.journal.Took("press1 press2"));
    undone = TestAbilityCall::InputReleased;
    REQUIRE(scene.Release(PrimaryTag));
    CHECK(scene.journal.Took("release1 press1") && scene.Object(second).IsInputHeld());
    scene.probe.hook.Reset();
}

// 함께 도는 것 하나가 신호 안에서 뗐다 다시 눌러도 나머지는 한 번만 듣는다.
TEST(AbilityInput_ExecutionsStayPaired) {
    InputScene scene;
    const ObjectHandle definition = scene.Definition();
    scene.Edit(definition).instancing = AbilityInstancing::PerExecution;
    const AbilityHandle ability = scene.GiveListening(definition, PrimaryTag);
    REQUIRE(scene.Started(ability) && scene.Started(ability));
    scene.journal.Clear();
    bool again = true;
    scene.OnCall([&](TestAbilityCall call, TestAbility&) noexcept {
        if (call == TestAbilityCall::InputPressed && again) {
            again = false;
            CHECK(scene.Release(PrimaryTag) && scene.Press(PrimaryTag));
        }
    });
    REQUIRE(scene.Press(PrimaryTag));
    CHECK(scene.journal.Took("press1 release1 press1 press1"));
    REQUIRE(scene.Release(PrimaryTag));
    CHECK(scene.journal.Took("release1 release1"));
    scene.probe.hook.Reset();
}

// 누른 채 시작한 능력은 누름을 들은 것이다.
TEST(AbilityInput_StartedWhileHeldHearsOnlyTheRelease) {
    InputScene scene;
    const AbilityHandle ability = scene.Listen(PrimaryTag, AbilityInputStart::Never);
    REQUIRE(scene.Press(PrimaryTag) && scene.Started(ability));
    CHECK(scene.Object(ability).IsInputHeld());
    scene.journal.Clear();
    REQUIRE(scene.Release(PrimaryTag) && scene.Press(PrimaryTag));
    CHECK(scene.journal.Took("release1 press1"));
}

// 한 번만 해 보는 능력은 미룬 시작을 할 때 이미 뗐어도 시작한다.
TEST(AbilityInput_WaitingPressStartsAfterTheRelease) {
    InputScene scene;
    const AbilityHandle ability = scene.Listen(PrimaryTag);
    bool taps = true;
    scene.OnCall([&](TestAbilityCall call, TestAbility&) noexcept {
        if (call == TestAbilityCall::End && taps) {
            taps = false;
            CHECK(scene.Press(PrimaryTag) && scene.Release(PrimaryTag));
        }
    });
    REQUIRE(scene.Started(ability));
    scene.journal.Clear();
    REQUIRE(scene.Object(ability).End());
    CHECK(scene.journal.Took("end1 Ended1 can1 Activated1 activate1"));
    CHECK(!scene.Object(ability).IsInputHeld());
    REQUIRE(scene.Press(PrimaryTag));
    CHECK(scene.journal.Took("press1"));
    scene.probe.hook.Reset();
}

// 비용을 셈할 메모리가 없다. 프레임마다 Error를 쏟지 않고, 되면 시작한다.
TEST(AbilityInput_FailedRetryIsReportedOnce) {
    InputScene scene;
    AbilityLogs logs;
    const ObjectHandle definition = scene.Definition();
    scene.Edit(definition).inputStart = AbilityInputStart::WhileHeld;
    const ObjectHandle cost = scene.assets.Effect();
    (void)scene.assets.Modifier(cost, "mana", AttributeOp::Add, scene.assets.Leveled(cost, -1.0f));
    scene.assets.SetCost(definition, cost);
    const AbilityHandle ability = scene.GiveListening(definition, PrimaryTag);
    scene.probe.allows = false;
    REQUIRE(scene.Press(PrimaryTag));
    scene.probe.allows = true;
    scene.journal.Clear();
    scene.world.memory.FailFromAttempt(1);
    for (uint32 frame = 0; frame < 3; ++frame) {
        CHECK(scene.world.Frame());
        CHECK(!scene.IsActive(ability) && logs.Took(frame == 0 ? 1 : 0));
    }

    scene.world.memory.DisableFailure();
    REQUIRE(scene.world.Frame());
    CHECK(scene.IsActive(ability) && logs.Took(0));
}

// 여럿이 함께 누르고 있어도 저마다 되풀이하고, 하나가 떠나도 나머지는 이어진다.
TEST(AbilityInput_ComponentsRepeatIndependently) {
    InputScene scene;
    const ObjectHandle definition = scene.Definition();
    scene.Edit(definition).inputStart = AbilityInputStart::WhileHeld;
    REQUIRE(scene.assets.AddParameter(definition, "endsAtOnce", PropertyBagPropertyType::Bool)
                .SetBool("endsAtOnce", true));
    (void)scene.GiveListening(definition, PrimaryTag);
    const ObjectHandle other = scene.world.Give(scene.world.Spawn());
    REQUIRE(scene.world.Frame());
    const tags::TagId tag = scene.world.Tag(PrimaryTag);
    REQUIRE(
        scene.world.Abilities(other).GiveAbility(scene.Built(definition), 1.0f, {.inputTag = tag}));
    REQUIRE(scene.world.Abilities(other).PressInput(tag) && scene.Press(PrimaryTag));
    scene.journal.Clear();
    REQUIRE(scene.world.Frame());
    CHECK(scene.journal.Took("can1 can1 activate1 end1 can1 can1 Activated1 activate1 end1 "
                             "Ended1"));
    REQUIRE(scene.world.world->DestroyComponent(other) && scene.world.world->Settle());
    scene.journal.Clear();
    REQUIRE(scene.world.Frame());
    CHECK(scene.journal.Took("can1 can1 Activated1 activate1 end1 Ended1"));
}

// 미룬 시작을 할 때 이미 뗐으면 WhileHeld는 시작하지 않는다.
TEST(AbilityInput_WaitingStartNeedsTheInput) {
    InputScene scene;
    const AbilityHandle ability = scene.Listen(PrimaryTag, AbilityInputStart::WhileHeld);
    bool releases = true;
    scene.OnCall([&](TestAbilityCall call, TestAbility&) noexcept {
        if (call == TestAbilityCall::End) {
            CHECK(scene.Press(PrimaryTag));
            CHECK(!releases || scene.Release(PrimaryTag));
        }
    });
    REQUIRE(scene.Started(ability));
    scene.journal.Clear();
    REQUIRE(scene.Object(ability).End());
    CHECK(scene.journal.Took("end1 Ended1"));

    REQUIRE(scene.Started(ability));
    scene.journal.Clear();
    releases = false;
    REQUIRE(scene.Object(ability).End());
    CHECK(scene.journal.Took("end1 Ended1 can1 Activated1 activate1"));
    scene.probe.hook.Reset();
}

// 기다리는 시작을 더 확실한 까닭이 이어받는다. 입력을 떼도 태그가 시작시킨다.
TEST(AbilityInput_TagTakesOverTheWaitingStart) {
    InputScene scene;
    const ObjectHandle definition = scene.Definition();
    scene.Edit(definition).inputStart = AbilityInputStart::WhileHeld;
    AbilityTrigger trigger;
    trigger.kind = AbilityTriggerKind::TagPresent;
    trigger.tag = scene.assets.Tag(StunnedTag);
    REQUIRE(scene.Edit(definition).triggers.TryPushBack(trigger));
    const AbilityHandle ability = scene.GiveListening(definition, PrimaryTag);
    AbilityStartCause cause = AbilityStartCause::Code;
    const AbilityWatchHandle watch = scene.Watch([&](const AbilityEvent& event) noexcept {
        if (event.kind == AbilityEventKind::Activated) {
            cause = event.cause;
        }
    });
    REQUIRE(scene.Press(PrimaryTag) && cause == AbilityStartCause::Input);
    REQUIRE(scene.Release(PrimaryTag));
    scene.journal.Clear();
    bool first = true;
    scene.OnCall([&](TestAbilityCall call, TestAbility&) noexcept {
        if (call == TestAbilityCall::End && first) {
            first = false;
            CHECK(scene.Press(PrimaryTag));
            scene.AddOwned(StunnedTag);
            CHECK(scene.Release(PrimaryTag));
        }
    });
    REQUIRE(scene.Object(ability).End());
    CHECK(scene.journal.Took("end1 Ended1 can1 Activated1 activate1"));
    CHECK(cause == AbilityStartCause::TagPresent);
    scene.probe.hook.Reset();
}

// 함께 도는 것이 모두 신호를 받는다.
TEST(AbilityInput_EveryExecutionHears) {
    InputScene scene;
    const ObjectHandle definition = scene.Definition();
    scene.Edit(definition).instancing = AbilityInstancing::PerExecution;
    const AbilityHandle ability = scene.GiveListening(definition, PrimaryTag);
    REQUIRE(scene.Started(ability) && scene.Started(ability));
    scene.journal.Clear();
    REQUIRE(scene.Press(PrimaryTag) && scene.Release(PrimaryTag));
    CHECK(scene.journal.Took("press1 press1 release1 release1"));
}

// 빼기로 한 능력은 새로 시작하지 않지만 도는 동안에는 듣는다.
TEST(AbilityInput_LeavingAbilityOnlyListens) {
    InputScene scene;
    const AbilityHandle ability = scene.Listen(PrimaryTag);
    REQUIRE(scene.Started(ability));
    REQUIRE(scene.Abilities().RemoveAbility(ability, AbilityRemoval::WhenEnded));
    scene.journal.Clear();
    REQUIRE(scene.Press(PrimaryTag));
    CHECK(scene.journal.Took("press1"));
    REQUIRE(scene.Object(ability).End());
    CHECK(scene.journal.Took("end1 Ended1 removed1 Removed1"));
    REQUIRE(scene.Release(PrimaryTag));
    CHECK(scene.journal.Took(""));
}

// 신호 안에서 컴포넌트가 World를 떠나도 된다.
TEST(AbilityInput_ComponentMayLeaveWhilePressing) {
    InputScene scene;
    (void)scene.Listen(PrimaryTag);
    (void)scene.Listen(PrimaryTag);
    REQUIRE(scene.Press(PrimaryTag) && scene.Release(PrimaryTag));
    scene.journal.Clear();
    scene.OnCall([&](TestAbilityCall call, TestAbility&) noexcept {
        if (call == TestAbilityCall::InputPressed) {
            scene.LeaveNow();
        }
    });
    REQUIRE(scene.Press(PrimaryTag));
    CHECK(scene.journal.Took("press1 end1! Ended1! removed1 Removed1 end2! Ended2! removed2 "
                             "Removed2"));
    REQUIRE(scene.world.Frame());
}

// 누르지 못했으면 아무 일도 없던 것이다.
TEST(AbilityInput_FailedPressChangesNothing) {
    InputScene scene;
    const AbilityHandle ability = scene.Listen(PrimaryTag);
    for (uint64 attempt = 1; attempt <= 2; ++attempt) {
        scene.world.memory.FailOnAttempt(attempt);
        const auto pressed = scene.Abilities().PressInput(scene.world.Tag(PrimaryTag));
        scene.world.memory.DisableFailure();
        CHECK(pressed.Error() == ErrorCode::OutOfMemory);
        CHECK(scene.journal.Took("") && !scene.Object(ability).IsInputHeld());
        // 처리할 것이 없는 컴포넌트를 치운다.
        REQUIRE(scene.world.Frame());
    }

    REQUIRE(scene.Press(PrimaryTag));
    CHECK(scene.journal.Took("can1 Activated1 activate1"));
}

} // namespace ability_input_tests_file
} // namespace rocks::test
