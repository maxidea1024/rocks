#include "AbilityTaskTestSupport.h"

#include <Abilities/AbilityEvent.h>
#include <Abilities/AbilityInputStart.h>
#include <Abilities/AbilityStateEnd.h>
#include <Abilities/AbilityTrigger.h>
#include <Abilities/ConfirmAnswer.h>
#include <Abilities/Tasks/AbilityStateTask.h>
#include <Abilities/Tasks/WaitAbilityTask.h>
#include <Abilities/Tasks/WaitConfirmTask.h>
#include <Abilities/Tasks/WaitDelayTask.h>
#include <Abilities/Tasks/WaitInputTask.h>
#include <Base/InitializerList.h>

// 능력과 입력, 확인을 기다리는 능력 task와 이름 붙은 상태다(Docs/Design/Abilities 7.2절).
namespace rocks::test {

namespace ability_wait_signal_task_tests_file {

namespace {

using ability_test::AbilityLogs;
using ability_test::AbilityTaskScene;
using ability_test::TestAbility;
using ability_test::TestAbilityCall;
using tags::TagQueryExpressionType;
using Until = WaitInputTask::Until;
using When = WaitAbilityTask::When;

constexpr StringView DashTag = "Ability.Dash";
constexpr StringView TeamTag = "Team";
constexpr StringView HitTag = "Event.Hit";
constexpr StringView InputTag = "Input.Dash";
constexpr tags::TagId UnknownTag{1000000};

struct SignalScene : AbilityTaskScene {
    // 끝내 줄 때까지 도는, tag를 가진 능력이다.
    AbilityHandle GiveTagged(StringView tag) noexcept {
        const ObjectHandle definition = Definition();
        assets.AddTag(Edit(definition).abilityTags, tag);
        return Give(definition);
    }

    // word를 적는, 능력의 알림을 받는 함수다.
    auto Hearing(StringView word) noexcept {
        return [this, word](const AbilityEvent&) noexcept { Note(word); };
    }

    bool WaitAbility(const WaitAbilityTask::Options& options, StringView word) noexcept {
        return WaitAbilityTask::Start(Running(), options, Hearing(word)).IsOk();
    }

    void ListenToInput() noexcept {
        if (!Abilities().SetAbilityInputTag(ability, world.Tag(InputTag))) {
            platform::Fatal("Test input could not be set");
        }
    }

    void Press() noexcept {
        if (!Abilities().PressInput(world.Tag(InputTag))) {
            platform::Fatal("Test input could not be pressed");
        }
    }

    void Release() noexcept {
        if (!Abilities().ReleaseInput(world.Tag(InputTag))) {
            platform::Fatal("Test input could not be released");
        }
    }

    bool WaitInput(Until until, StringView word) noexcept {
        return WaitInputTask::Start(Running(), until, [this, word](double) noexcept { Note(word); })
            .IsOk();
    }

    // word 뒤에 끝난 까닭을 적는다.
    auto Ending(StringView word) noexcept {
        return [this, word](AbilityStateEnd end) noexcept {
            Note(word);
            Note(end == AbilityStateEnd::Ended ? StringView("ended") : StringView("interrupted"));
        };
    }

    bool StartState(StringView name, bool endCurrent = true) noexcept {
        return AbilityStateTask::Start(
                   Running(), {.name = assets.Text(name), .endCurrent = endCurrent}, Ending(name))
            .IsOk();
    }
};

} // namespace

// --- 능력 ---

TEST(WaitAbilityTask_HearsStartsAndEnds) {
    SignalScene scene;
    const AbilityHandle dash = scene.GiveTagged(DashTag);
    scene.OnCall([&](TestAbilityCall call, TestAbility& ability) noexcept {
        if (call == TestAbilityCall::Activate && ability.GrantHandle() == dash) {
            scene.Note("activate");
        }
    });
    REQUIRE(scene.WaitAbility({}, "once") && scene.WaitAbility({.once = false}, "started") &&
            scene.WaitAbility({.when = When::Ended, .once = false}, "ended"));
    CHECK(scene.Noted("") && scene.Started(dash));
    CHECK(scene.Noted("once started activate"));
    REQUIRE(scene.Object(dash).End());
    CHECK(scene.Noted("ended"));
    CHECK(scene.Started(dash) && scene.Noted("started activate"));
    REQUIRE(scene.Object(dash).Cancel());
    CHECK(scene.Noted("ended"));
    // 자신이 끝나는 것은 듣지 않는다. 그때는 함께 끝난다.
    REQUIRE(scene.Running().End());
    CHECK(scene.Noted("") && scene.Started(dash));
    CHECK(scene.Noted("activate"));
    scene.probe.hook.Reset();
}

TEST(WaitAbilityTask_PicksByTags) {
    SignalScene scene;
    const AbilityHandle dash = scene.GiveTagged(DashTag);
    const AbilityHandle team = scene.GiveTagged(TeamTag);
    // 부여할 때 더한 태그도 본다.
    const tags::TagId added = scene.world.Tag(TeamTag);
    const ObjectHandle both = scene.Definition();
    scene.assets.AddTag(scene.Edit(both).abilityTags, DashTag);
    const AbilityHandle teamDash =
        scene.Give(both, 1.0f, {.dynamicTags = Span<const tags::TagId>(&added, 1)});
    {
        // 질의는 베낀다.
        const tags::TagQuery query = scene.Query(TagQueryExpressionType::AllTagsMatch, {TeamTag});
        REQUIRE(scene.WaitAbility({.query = &query, .once = false}, "query"));
    }

    REQUIRE(
        scene.WaitAbility({.with = scene.world.Tag("Ability"), .once = false}, "with") &&
        scene.WaitAbility({.without = scene.world.Tag(DashTag), .once = false}, "without") &&
        scene.WaitAbility(
            {.with = scene.world.Tag(DashTag), .without = scene.world.Tag(TeamTag), .once = false},
            "both"));
    CHECK(scene.Started(dash) && scene.Noted("with both"));
    CHECK(scene.Started(team) && scene.Noted("query without"));
    CHECK(scene.Started(teamDash) && scene.Noted("query with"));
}

TEST(WaitAbilityTask_MayHearTriggered) {
    SignalScene scene;
    const ObjectHandle definition = scene.Definition();
    AbilityTrigger trigger;
    trigger.kind = AbilityTriggerKind::Event;
    trigger.tag = scene.assets.Tag(HitTag);
    REQUIRE(scene.Edit(definition).triggers.TryPushBack(trigger));
    scene.Edit(definition).retrigger = true;
    const AbilityHandle reaction = scene.Give(definition);
    REQUIRE(scene.WaitAbility({.once = false}, "plain") &&
            scene.WaitAbility({.includeTriggered = true, .once = false}, "triggered"));
    scene.Send(HitTag);
    CHECK(scene.Noted("triggered"));
    CHECK(scene.Started(reaction) && scene.Noted("plain triggered"));
}

// 뺀 능력의 알림에도 태그가 있다.
TEST(AbilityEvent_ShowsTheTagsOfRemovedAbilities) {
    SignalScene scene;
    const AbilityHandle dash = scene.GiveTagged(DashTag);
    uint32 removed = 0;
    const AbilityWatchHandle watch = scene.Watch([&](const AbilityEvent& event) noexcept {
        if (event.kind == AbilityEventKind::Removed) {
            ++removed;
            CHECK(event.tags != nullptr && event.tags->Has(scene.world.Tag(DashTag)));
        }
    });
    REQUIRE(scene.Abilities().RemoveAbility(dash));
    CHECK(removed == 1);
}

TEST(WaitAbilityTask_FunctionMayRemoveTheComponent) {
    SignalScene scene;
    const AbilityHandle dash = scene.GiveTagged(DashTag);
    REQUIRE(WaitAbilityTask::Start(scene.Running(), {.when = When::Ended},
                                   [&](const AbilityEvent&) noexcept {
                                       scene.Note("left");
                                       scene.LeaveNow();
                                   }));
    REQUIRE(scene.Started(dash) && scene.Object(dash).End());
    CHECK(scene.Noted("left"));
}

// 비용을 내는 것은 자기 것도 듣는다. 컴포넌트가 다르면 듣지 않는다.
TEST(WaitAbilityTask_HearsCommits) {
    SignalScene scene;
    const ObjectHandle other = scene.Other();
    REQUIRE(scene.WaitAbility({.when = When::Committed}, "own") &&
            scene.WaitAbility({.when = When::Committed, .target = other}, "other"));
    CHECK(scene.Running().Commit() && scene.Noted("own"));
    const auto given = scene.world.Abilities(scene.otherSystem)
                           .GiveAbility(scene.Built(scene.Definition()), 1.0f, {});
    REQUIRE(given);
    REQUIRE(scene.world.Abilities(scene.otherSystem).TryActivate(given.Value()));
    CHECK(scene.Noted(""));
    CHECK(
        scene.world
            .Get<TestAbility>(scene.world.Abilities(scene.otherSystem).AbilityObject(given.Value()))
            .Commit());
    CHECK(scene.Noted("other"));
}

TEST(WaitAbilityTask_RefusesBadFilters) {
    SignalScene scene;
    const auto start = [&](const WaitAbilityTask::Options& options) noexcept {
        return WaitAbilityTask::Start(scene.Running(), options, scene.Hearing("bad")).Error();
    };
    CHECK(start({.with = UnknownTag}) == ErrorCode::InvalidArgument);
    CHECK(start({.without = UnknownTag}) == ErrorCode::InvalidArgument);
    const tags::TagQuery empty(scene.world.system);
    CHECK(start({.query = &empty}) == ErrorCode::InvalidArgument);
    CHECK(start({.when = When::Ended, .includeTriggered = true}) == ErrorCode::InvalidArgument);
    CHECK(start({.target = scene.world.Spawn()}) == ErrorCode::NotFound);
}

// --- 입력 ---

TEST(WaitInputTask_HearsItsOwnInput) {
    SignalScene scene;
    // 입력을 듣지 않는 능력은 누르고 있지 않은 것이다.
    REQUIRE(scene.WaitInput(Until::Released, "released"));
    CHECK(scene.Noted("released"));
    scene.ListenToInput();
    REQUIRE(scene.WaitInput(Until::Released, "released") &&
            scene.WaitInput(Until::Pressed, "pressed") && scene.WaitInput(Until::Held, "held"));
    CHECK(scene.Noted("released"));
    scene.Press();
    CHECK(scene.Noted("pressed held"));
    // 누르고 있다. 새로 누르기는 뗐다가 다시 누를 때다.
    REQUIRE(scene.WaitInput(Until::Held, "held") && scene.WaitInput(Until::Pressed, "pressed"));
    CHECK(scene.Noted("held"));
    scene.Release();
    CHECK(scene.Noted(""));
    scene.Press();
    CHECK(scene.Noted("pressed"));
}

TEST(WaitInputTask_TellsHowLongItWaited) {
    SignalScene scene;
    scene.ListenToInput();
    scene.Press();
    double seconds = -1.0;
    auto task = WaitInputTask::Start(scene.Running(), Until::Released,
                                     [&](double waited) noexcept { seconds = waited; });
    REQUIRE(task);
    scene.Frame(0.25);
    scene.Frame(0.5);
    CHECK(seconds == -1.0);
    scene.Release();
    CHECK(seconds > 0.74 && seconds < 0.76 && task.Value()->IsFinished());
    REQUIRE(WaitInputTask::Start(scene.Running(), Until::Released,
                                 [&](double waited) noexcept { seconds = waited; }));
    CHECK(seconds == 0.0);
}

// 능력의 함수가 먼저이고, 그 안에서 기다리기 시작한 것은 이번 누름을 듣지 않는다.
TEST(WaitInputTask_ComesAfterTheAbility) {
    SignalScene scene;
    scene.ListenToInput();
    REQUIRE(scene.WaitInput(Until::Pressed, "before"));
    scene.OnCall([&](TestAbilityCall call, TestAbility&) noexcept {
        if (call == TestAbilityCall::InputPressed) {
            scene.Note("ability");
            CHECK(scene.WaitInput(Until::Pressed, "inside"));
        }
    });
    scene.Press();
    CHECK(scene.Noted("ability before"));
    scene.probe.hook.Reset();
    scene.Release();
    scene.Press();
    CHECK(scene.Noted("inside"));
    // 능력이 그 안에서 끝나면 부르지 않는다.
    scene.Release();
    REQUIRE(scene.WaitInput(Until::Pressed, "bad"));
    scene.OnCall([&](TestAbilityCall call, TestAbility& ability) noexcept {
        if (call == TestAbilityCall::InputPressed) {
            CHECK(ability.End());
        }
    });
    scene.Press();
    CHECK(scene.Noted("") && !scene.Running().IsActive());
    scene.probe.hook.Reset();
}

// 누른 것을 들은 함수가 떼고 또 누르면 한도에서 끊긴다.
TEST(WaitInputTask_StopsWhenTooDeep) {
    SignalScene scene;
    AbilityLogs logs;
    scene.ListenToInput();
    uint32 calls = 0;
    ErrorCode deepest = ErrorCode::None;
    scene.OnCall([&](TestAbilityCall call, TestAbility&) noexcept {
        if (call != TestAbilityCall::InputPressed) {
            return;
        }

        ++calls;
        const auto released = scene.Abilities().ReleaseInput(scene.world.Tag(InputTag));
        if (released) {
            CHECK(scene.Abilities().PressInput(scene.world.Tag(InputTag)));
        } else {
            deepest = released.Error();
        }
    });
    scene.Press();
    CHECK(calls == detail::AbilityWorldState::MaxDepth);
    CHECK(deepest == ErrorCode::CapacityExceeded && logs.Took(1, 0, "inputs of actor"));
    scene.probe.hook.Reset();
    // 거절한 것은 세지 않아 여전히 한 번 누른 것이다.
    REQUIRE(scene.WaitInput(Until::Held, "held") && scene.Noted("held"));
    scene.Release();
    REQUIRE(scene.WaitInput(Until::Released, "released"));
    CHECK(scene.Noted("released"));
}

// 함수가 기다리던 능력을 끝내거나 컴포넌트를 World에서 빼도 된다.
TEST(WaitInputTask_FunctionMayRemoveTheComponent) {
    SignalScene scene;
    scene.ListenToInput();
    REQUIRE(WaitInputTask::Start(scene.Running(), Until::Held, [&](double) noexcept {
        scene.Note("left");
        scene.LeaveNow();
    }));
    REQUIRE(scene.WaitInput(Until::Pressed, "bad"));
    scene.Press();
    CHECK(scene.Noted("left"));
}

// --- 확인 ---

TEST(WaitConfirmTask_HearsOneAnswer) {
    SignalScene scene;
    AbilitySystemComponent& abilities = scene.Abilities();
    const auto wait = [&](bool cancelOnly) noexcept {
        return WaitConfirmTask::Start(scene.Running(), {.cancelOnly = cancelOnly},
                                      [&](ConfirmAnswer answer) noexcept {
                                          scene.Note(answer == ConfirmAnswer::Confirmed ? "yes"
                                                                                        : "no");
                                          // 답하는 동안 시작한 것은 이번 답을 듣지 않는다.
                                          CHECK(WaitConfirmTask::Start(scene.Running(), {},
                                                                       [&](ConfirmAnswer) noexcept {
                                                                           scene.Note("again");
                                                                       }));
                                      })
            .IsOk();
    };
    const auto none = abilities.Confirm();
    CHECK(none && none.Value() == 0);
    REQUIRE(wait(false) && wait(true));
    const auto confirmed = abilities.Confirm();
    CHECK(confirmed && confirmed.Value() == 1 && scene.Noted("yes"));
    const auto cancelled = abilities.CancelTargeting();
    CHECK(cancelled && cancelled.Value() == 2 && scene.Noted("no again"));
    const auto rest = abilities.CancelTargeting();
    CHECK(rest && rest.Value() == 1 && scene.Noted("again"));
    REQUIRE(wait(false) && scene.Running().End());
    const auto after = abilities.Confirm();
    CHECK(after && after.Value() == 0 && scene.Noted(""));
}

TEST(WaitConfirmTask_StopsWhenTooDeep) {
    SignalScene scene;
    AbilityLogs logs;

    struct Loop {
        ErrorCode Wait() noexcept {
            return WaitConfirmTask::Start(scene.Running(), {},
                                          [this](ConfirmAnswer) noexcept {
                                              ++calls;
                                              const ErrorCode waited = Wait();
                                              unheard =
                                                  waited == ErrorCode::None ? unheard : waited;
                                              const auto told = scene.Abilities().Confirm();
                                              deepest = told ? deepest : told.Error();
                                          })
                .Error();
        }

        SignalScene& scene;
        uint32 calls = 0;
        ErrorCode unheard = ErrorCode::None;
        ErrorCode deepest = ErrorCode::None;
    };

    // 가장 깊은 곳에서는 기다리기를 시작하지도, 답하지도 못한다.
    Loop loop{scene};
    REQUIRE(loop.Wait() == ErrorCode::None);
    REQUIRE(scene.Abilities().Confirm());
    CHECK(loop.calls == detail::AbilityWorldState::MaxDepth);
    CHECK(loop.unheard == ErrorCode::CapacityExceeded);
    CHECK(loop.deepest == ErrorCode::CapacityExceeded);
    CHECK(logs.Took(2, 0, "confirmations of actor"));
}

TEST(WaitConfirmTask_FunctionMayRemoveTheComponent) {
    SignalScene scene;
    REQUIRE(WaitConfirmTask::Start(scene.Running(), {}, [&](ConfirmAnswer) noexcept {
        scene.Note("left");
        scene.LeaveNow();
    }));
    REQUIRE(WaitConfirmTask::Start(scene.Running(), {},
                                   [&](ConfirmAnswer) noexcept { scene.Note("bad"); }));
    const auto told = scene.Abilities().Confirm();
    CHECK(told && told.Value() == 1 && scene.Noted("left"));
}

// --- 이름 붙은 상태 ---

TEST(AbilityStateTask_EndsByName) {
    SignalScene scene;
    REQUIRE(scene.StartState("Aim"));
    // 다음 상태가 앞의 것을 끝낸다.
    REQUIRE(scene.StartState("Fire"));
    CHECK(scene.Noted("Aim ended"));
    REQUIRE(scene.StartState("Glow", false));
    CHECK(scene.Noted(""));
    const auto missing = scene.Running().EndState(scene.assets.Text("Aim"));
    CHECK(missing && missing.Value() == 0 && scene.Noted(""));
    const auto named = scene.Running().EndState(scene.assets.Text("Fire"));
    CHECK(named && named.Value() == 1 && scene.Noted("Fire ended"));
    REQUIRE(scene.StartState("Fire", false));
    const auto all = scene.Running().EndAllStates();
    CHECK(all && all.Value() == 2 && scene.Noted("Glow ended Fire ended"));
    CHECK(AbilityStateTask::Start(scene.Running(), {}, scene.Ending("bad")).Error() ==
          ErrorCode::InvalidArgument);
    // 직접 그만두면 부르지 않는다.
    auto quiet = AbilityStateTask::Start(scene.Running(), {.name = scene.assets.Text("Quiet")},
                                         scene.Ending("bad"));
    REQUIRE(quiet);
    quiet.Value()->EndTask();
    REQUIRE(scene.Running().End());
    CHECK(scene.Noted(""));
    CHECK(scene.Running().EndAllStates().Error() == ErrorCode::NotReady);
}

// 능력이 끝나면 OnEnd보다 먼저 까닭과 함께 부른다.
TEST(AbilityStateTask_EndsWithTheAbility) {
    SignalScene scene;
    scene.OnCall([&](TestAbilityCall call, TestAbility&) noexcept {
        if (call == TestAbilityCall::End) {
            scene.Note("end");
        }
    });
    REQUIRE(scene.StartState("Aim") && scene.StartState("Glow", false));
    REQUIRE(scene.Running().End());
    CHECK(scene.Noted("Glow ended Aim ended end"));
    CHECK(scene.Started(scene.ability));
    ErrorCode inside = ErrorCode::None;
    REQUIRE(AbilityStateTask::Start(
        scene.Running(), {.name = scene.assets.Text("Aim")}, [&](AbilityStateEnd end) noexcept {
            CHECK(end == AbilityStateEnd::Interrupted);
            inside = WaitDelayTask::Start(scene.Running(), 0.0f, scene.Noting("bad")).Error();
            scene.Note("stop");
        }));
    REQUIRE(scene.Running().Cancel());
    CHECK(scene.Noted("stop end") && inside == ErrorCode::NotReady);
    scene.Frame();
    CHECK(scene.Noted(""));
    scene.probe.hook.Reset();
}

// 앞의 상태의 함수가 또 상태를 시작하면 나중 것이 남는다.
TEST(AbilityStateTask_LastStartedStays) {
    SignalScene scene;
    REQUIRE(AbilityStateTask::Start(scene.Running(), {.name = scene.assets.Text("First")},
                                    [&](AbilityStateEnd) noexcept {
                                        scene.Note("first");
                                        CHECK(scene.StartState("Last"));
                                    }));
    auto middle = AbilityStateTask::Start(scene.Running(), {.name = scene.assets.Text("Middle")},
                                          scene.Ending("middle"));
    REQUIRE(middle);
    CHECK(middle.Value()->IsFinished() && scene.Noted("first middle ended"));
    const auto left = scene.Running().EndAllStates();
    CHECK(left && left.Value() == 1 && scene.Noted("Last ended"));
}

// 상태의 함수가 다음 상태를 끝내기를 잇달아 하면 한도에서 끊긴다.
TEST(AbilityStateTask_StopsWhenTooDeep) {
    SignalScene scene;
    AbilityLogs logs;
    constexpr StringView Names = "ABCDEFGHIJKLMNOPQRSTUVWXYZ";
    static_assert(detail::AbilityWorldState::MaxDepth + 1 < 26);
    uint32 calls = 0;
    ErrorCode deepest = ErrorCode::None;
    const auto end = [&](usize index) noexcept {
        return scene.Running().EndState(scene.assets.Text(Names.SliceBytes(index, 1)));
    };
    for (usize index = 0; index < Names.ByteCount() - 1; ++index) {
        REQUIRE(AbilityStateTask::Start(
            scene.Running(),
            {.name = scene.assets.Text(Names.SliceBytes(index, 1)), .endCurrent = false},
            [&, index](AbilityStateEnd) noexcept {
                ++calls;
                const auto next = end(index + 1);
                deepest = next ? deepest : next.Error();
            }));
    }

    const auto first = end(0);
    CHECK(first && first.Value() == 1);
    CHECK(calls == detail::AbilityWorldState::MaxDepth);
    CHECK(deepest == ErrorCode::CapacityExceeded && logs.Took(1, 0, "ability states of actor"));
}

// 상태도 다른 task의 자식이 된다. 부모가 끝나면 다른 자식처럼 조용히 끝난다.
TEST(AbilityStateTask_MayBeAChild) {
    SignalScene scene;
    auto parent = WaitDelayTask::Start(scene.Running(), 0.1f, scene.Noting("parent"));
    auto state = AbilityStateTask::Start(scene.Running(), {.name = scene.assets.Text("Aim")},
                                         scene.Ending("Aim"));
    REQUIRE(parent && state && parent.Value()->AddChildTask(state.Value()));
    scene.Frame(0.5);
    CHECK(scene.Noted("parent") && state.Value()->IsFinished());
    const auto left = scene.Running().EndAllStates();
    CHECK(left && left.Value() == 0 && scene.Noted(""));
}

// 상태의 함수에서 컴포넌트가 떠나도 OnEnd는 한 번이다.
TEST(AbilityStateTask_FunctionMayRemoveTheComponent) {
    for (const bool cancels : {false, true}) {
        SignalScene scene;
        uint32 ends = 0;
        scene.OnCall([&](TestAbilityCall call, TestAbility&) noexcept {
            ends += call == TestAbilityCall::End ? 1u : 0u;
        });
        REQUIRE(AbilityStateTask::Start(scene.Running(), {.name = scene.assets.Text("Aim")},
                                        [&](AbilityStateEnd) noexcept {
                                            scene.Note("left");
                                            scene.LeaveNow();
                                        }));
        REQUIRE(cancels ? scene.Running().Cancel() : scene.Running().End());
        CHECK(scene.Noted("left") && ends == 1);
        scene.probe.hook.Reset();
    }
}

} // namespace ability_wait_signal_task_tests_file
} // namespace rocks::test
