#include "AbilityTargetingTestSupport.h"

#include <AbilitiesTestFixtures/TestTargetActor.generated.h>
#include <AbilitiesTestFixtures/TestTargetActor.h>
#include <Base/InitializerList.h>
#include <Platform/PlatformMath.h>
#include <World/WorldTypes.h>

// 조준이 언제 시작하고 어떻게 답하는지다(Docs/Design/Abilities 7.4절).
namespace rocks::test {

namespace ability_targeting_task_tests_file {

namespace {

using abilities_fixture::TestTargetActor;
using abilities_fixture::TestTargetCall;
using ability_test::AbilityTargetingScene;
using ability_test::TestAbility;
using ability_test::TestAbilityCall;

constexpr Vec3d Place(100.0, 200.0, 300.0);
constexpr double Limit = 1.0; // 초

// 몸이 Place에 있고, target이 고를 Actor다.
struct TargetingScene : AbilityTargetingScene {
    TargetingScene() noexcept {
        const ObjectHandle body = Box(Place);
        avatar = OwnerOf(body);
        Embody(avatar);
        target = OwnerOf(Box(-Place));
    }

    ErrorCode Aim(const WaitTargetsTask::Options& options) noexcept {
        return Target<TestTargetActor>(
            options, [&](TestTargetActor& actor) noexcept { actor.target = target; });
    }

    // 게임이 가진 조준 Actor다.
    ObjectHandle Own() noexcept {
        const auto actor = TheWorld().SpawnActor<TestTargetActor>();
        if (!actor) {
            platform::Fatal("Test target actor could not be spawned");
        }

        world.Get<TestTargetActor>(actor.Value()).target = target;
        return actor.Value();
    }

    ErrorCode AimWith(ObjectHandle actor) noexcept {
        return WaitTargetsTask::Start(Running(), {.actor = actor}, Hearing()).Error();
    }

    TestTargetActor& Aimer() noexcept {
        return world.Get<TestTargetActor>(aim);
    }

    template <class Call>
    void Hook(TestTargetActor& actor, Call&& call) noexcept {
        auto made = Function<void(TestTargetCall)>::TryCreate(world.system, Forward<Call>(call));
        if (!made) {
            platform::Fatal("Test hook could not be made");
        }

        actor.hook = Move(made.Value());
    }

    uint32 Calls(TestTargetCall call) noexcept {
        return Aimer().Calls(call);
    }

    uint32 Confirm() noexcept {
        const auto heard = Abilities().Confirm();
        return heard ? heard.Value() : 0;
    }

    uint32 CancelTargeting() noexcept {
        const auto heard = Abilities().CancelTargeting();
        return heard ? heard.Value() : 0;
    }

    ObjectHandle avatar{};
    ObjectHandle target{};
};

} // namespace

TEST(WaitTargetsTask_AsksThePlayer) {
    TargetingScene scene;
    World& world = scene.TheWorld();
    REQUIRE(scene.Aim({}) == ErrorCode::None);
    TestTargetActor& aimer = scene.Aimer();
    CHECK(aimer.Owner() == scene.Abilities().OwnerActor() && aimer.Instigator() == scene.avatar);
    CHECK(aimer.IsTargeting() && aimer.Avatar() == scene.avatar &&
          aimer.TargetingSystem() == scene.component &&
          aimer.TargetingAbility() == scene.Running().Handle());
    CHECK(scene.Calls(TestTargetCall::Start) == 1 && scene.Calls(TestTargetCall::Aim) == 1);
    // 프레임마다 다시 겨눈다.
    scene.Frame();
    scene.Frame();
    CHECK(scene.Calls(TestTargetCall::Aim) == 3 && scene.Noted(""));
    // 고르기 직전에도 겨누고, 조준을 끝낸 다음에 답한다.
    scene.Hook(aimer, [&](TestTargetCall call) noexcept {
        if (call == TestTargetCall::Stop) {
            CHECK(aimer.Avatar() == scene.avatar);
            scene.Note("stop");
        }
    });
    CHECK(scene.Confirm() == 1);
    CHECK(scene.Noted("stop chosen") && scene.ChoseActors({scene.target}));
    CHECK(scene.Calls(TestTargetCall::Aim) == 4 && scene.Calls(TestTargetCall::Collect) == 1);
    CHECK(!aimer.IsTargeting() && aimer.Avatar().IsNull() && world.IsDestroyRequested(scene.aim));
    aimer.hook.Reset();
    scene.Frame();
    CHECK(scene.Confirm() == 0 && scene.Noted("") && scene.IsGone(scene.aim));
}

TEST(WaitTargetsTask_WaitsUntilItMayChoose) {
    TargetingScene scene;
    REQUIRE(scene.Aim({}) == ErrorCode::None);
    scene.Aimer().confirms = false;
    // 확인을 들었지만 이어 간다.
    CHECK(scene.Confirm() == 1 && scene.Noted("") && scene.Aimer().IsTargeting());
    scene.Aimer().confirms = true;
    scene.Aimer().target = {};
    // 아무도 고르지 않은 것도 고른 것이다.
    CHECK(scene.Confirm() == 1 && scene.Noted("chosen") && scene.ChosenSize() == 0);
}

TEST(WaitTargetsTask_KeepsOnlyWhatPasses) {
    TargetingScene scene;
    REQUIRE(scene.Aim({.once = false}) == ErrorCode::None);
    TestTargetActor& aimer = scene.Aimer();
    CHECK(scene.Confirm() == 1 && scene.ChoseActors({scene.target}));
    aimer.filter.self = AbilityTargetSelf::OnlySelf;
    CHECK(scene.Confirm() == 1 && scene.ChosenSize() == 0);
    aimer.target = scene.avatar;
    CHECK(scene.Confirm() == 1 && scene.ChoseActors({scene.avatar}));
    aimer.refused = scene.avatar;
    CHECK(scene.Confirm() == 1 && scene.ChosenSize() == 0);
    // 여러 번 고르는 동안 계속 조준한다.
    CHECK(aimer.IsTargeting() && scene.Noted("chosen chosen chosen chosen"));
    aimer.filter = {};
    aimer.target = scene.target;
    REQUIRE(scene.TheWorld().DestroyActor(scene.target));
    CHECK(scene.Confirm() == 1 && scene.ChosenSize() == 0);
    CHECK(scene.CancelTargeting() == 1 && scene.Noted("chosen cancelled"));
}

TEST(WaitTargetsTask_ChoosesAtOnce) {
    TargetingScene scene;
    REQUIRE(scene.Aim({.confirm = TargetConfirm::Instant}) == ErrorCode::None);
    CHECK(scene.Noted("chosen") && scene.ChoseActors({scene.target}) && scene.IsGone(scene.aim));
    // 고를 수 없으면 기다릴 것이 없다.
    REQUIRE(scene.Target<TestTargetActor>({.confirm = TargetConfirm::Instant},
                                          [](TestTargetActor& actor) noexcept {
                                              actor.confirms = false;
                                          }) == ErrorCode::None);
    CHECK(scene.Noted("cancelled") && scene.IsGone(scene.aim));
}

TEST(WaitTargetsTask_LetsTheActorChoose) {
    TargetingScene scene;
    REQUIRE(scene.Aim({.confirm = TargetConfirm::Never}) == ErrorCode::None);
    CHECK(scene.Confirm() == 0 && scene.Noted(""));
    scene.Aimer().SubmitTargets();
    CHECK(scene.Noted("chosen") && scene.ChoseActors({scene.target}));
    // 끝난 뒤에는 아무 일도 없다.
    scene.Aimer().SubmitTargets();
    scene.Aimer().CancelTargets();
    CHECK(scene.Noted(""));
    REQUIRE(scene.Aim({.confirm = TargetConfirm::Never}) == ErrorCode::None);
    scene.Aimer().CancelTargets();
    CHECK(scene.Noted("cancelled") && scene.ChosenSize() == 0);
    // 플레이어의 취소는 언제나 듣는다.
    REQUIRE(scene.Aim({.confirm = TargetConfirm::Never}) == ErrorCode::None);
    CHECK(scene.CancelTargeting() == 1 && scene.Noted("cancelled"));
}

TEST(WaitTargetsTask_StopsAtTheTimeLimit) {
    TargetingScene scene;
    REQUIRE(scene.Aim({.confirm = TargetConfirm::Never, .seconds = Limit}) == ErrorCode::None);
    scene.Frame(Limit * 0.5);
    CHECK(scene.Noted("") && scene.Aimer().IsTargeting());
    scene.Frame(Limit * 0.6);
    CHECK(scene.Noted("late") && scene.ChosenSize() == 0 && scene.IsGone(scene.aim));
    // 먼저 고르면 시간은 상관없다.
    REQUIRE(scene.Aim({.seconds = Limit}) == ErrorCode::None);
    CHECK(scene.Confirm() == 1);
    scene.Frame(2.0 * Limit);
    CHECK(scene.Noted("chosen"));
}

TEST(WaitTargetsTask_BorrowsAnActor) {
    TargetingScene scene;
    const ObjectHandle own = scene.Own();
    REQUIRE(scene.AimWith(own) == ErrorCode::None);
    CHECK(scene.AimWith(own) == ErrorCode::Busy);
    CHECK(scene.Confirm() == 1 && scene.Noted("chosen"));
    scene.Frame();
    CHECK(!scene.IsGone(own));
    // 답하는 함수 안에서 같은 Actor로 또 조준한다.
    REQUIRE(WaitTargetsTask::Start(scene.Running(), {.actor = own},
                                   [&](TargetAnswer, const AbilityTargetData&) noexcept {
                                       CHECK(scene.AimWith(own) == ErrorCode::None);
                                   }));
    CHECK(scene.Confirm() == 1 && scene.Noted(""));
    CHECK(scene.Confirm() == 1 && scene.Noted("chosen") && !scene.IsGone(own));
}

TEST(WaitTargetsTask_CancelsWhenItCannotGoOn) {
    TargetingScene scene;
    // 조준 Actor가 사라졌다. 정리하는 가운데가 아니라 다음 프레임에 답한다.
    REQUIRE(scene.Aim({}) == ErrorCode::None);
    REQUIRE(scene.TheWorld().DestroyActor(scene.aim));
    scene.Frame();
    scene.Frame();
    CHECK(scene.Noted("cancelled"));
    // 몸이 바뀌었다.
    REQUIRE(scene.Aim({}) == ErrorCode::None);
    scene.Frame();
    scene.Embody(scene.target);
    scene.Frame();
    CHECK(scene.Noted("cancelled") && scene.IsGone(scene.aim));
    REQUIRE(scene.Aim({}) == ErrorCode::None);
    scene.Embody(scene.avatar);
    CHECK(scene.Confirm() == 1 && scene.Noted("cancelled"));
    // 고르다 실패했다.
    ability_test::AbilityLogs logs;
    REQUIRE(scene.Aim({}) == ErrorCode::None);
    scene.Aimer().failure = ErrorCode::OutOfMemory;
    CHECK(scene.Confirm() == 1 && scene.Noted("cancelled"));
    CHECK(logs.Took(1, 0, "could not be chosen"));
}

TEST(WaitTargetsTask_StopsWithTheAbility) {
    TargetingScene scene;
    REQUIRE(scene.Aim({.seconds = Limit}) == ErrorCode::None);
    REQUIRE(scene.Running().End());
    CHECK(scene.Noted("") && scene.IsGone(scene.aim));
    CHECK(scene.Calls(TestTargetCall::Stop) == 1);
    scene.Frame(2.0 * Limit);
    CHECK(scene.Noted(""));
    CHECK(scene.Aim({}) == ErrorCode::NotReady);
    // 답하는 함수가 능력을 끝낸다.
    REQUIRE(scene.Started(scene.ability));
    const auto task = WaitTargetsTask::Start(
        scene.Running(), {.actor = scene.Own(), .once = false},
        [&](TargetAnswer, const AbilityTargetData&) noexcept { CHECK(scene.Running().End()); });
    REQUIRE(task);
    CHECK(scene.Confirm() == 1 && task.Value()->IsFinished());
}

// 조준 Actor의 재정의가 어디서 능력을 끝내도 답하지 않고, 만든 Actor를 남기지 않는다.
TEST(WaitTargetsTask_SurvivesAnAbilityEndedByItsActor) {
    constexpr TestTargetCall Moments[] = {TestTargetCall::Start, TestTargetCall::Aim,
                                          TestTargetCall::Collect, TestTargetCall::Stop};
    for (const TestTargetCall moment : Moments) {
        TargetingScene scene;
        const ErrorCode started =
            scene.Target<TestTargetActor>({}, [&](TestTargetActor& actor) noexcept {
                scene.Hook(actor, [&scene, moment](TestTargetCall call) noexcept {
                    if (call == moment) {
                        (void)scene.Running().End();
                    }
                });
            });
        CHECK(started == ErrorCode::None);
        (void)scene.Confirm();
        CHECK(!scene.Running().IsActive() && scene.Noted("") && scene.IsGone(scene.aim));
        scene.Frame();
    }
}

// 능력이 끝나며 조준도 끝낸다. 그때도 조준하던 컴포넌트를 볼 수 있다.
TEST(WaitTargetsTask_KnowsTheSystemWhileItStops) {
    TargetingScene scene;
    REQUIRE(scene.Aim({}) == ErrorCode::None);
    TestTargetActor& aimer = scene.Aimer();
    scene.Hook(aimer, [&](TestTargetCall call) noexcept {
        if (call == TestTargetCall::Stop) {
            CHECK(aimer.TargetingSystem() == scene.component && aimer.Avatar() == scene.avatar);
            scene.Note("stop");
        }
    });
    REQUIRE(scene.Running().End());
    CHECK(scene.Noted("stop"));
    aimer.hook.Reset();
}

// 조준 Actor를 만드는 동안 능력이 끝났다.
TEST(WaitTargetsTask_SurvivesAnAbilityEndedWhileSpawning) {
    TargetingScene scene;
    CHECK(scene.Target<TestTargetActor>({}, [&](TestTargetActor& actor) noexcept {
        scene.Hook(actor, [&scene](TestTargetCall call) noexcept {
            if (call == TestTargetCall::Awake) {
                (void)scene.Running().End();
            }
        });
    }) == ErrorCode::NotReady);
    CHECK(scene.IsGone(scene.aim) && scene.Noted(""));
}

// 조준을 시작하는 가운데 그것을 끝내고 다른 조준을 시작했다. 앞의 시작이 뒤의 것을 건드리지 않는다.
TEST(WaitTargetsTask_LeavesAnAimStartedInsideAnother) {
    TargetingScene scene;
    const ObjectHandle own = scene.Own();
    TestTargetActor& aimer = scene.world.Get<TestTargetActor>(own);
    scene.Hook(aimer, [&](TestTargetCall call) noexcept {
        if (call == TestTargetCall::Start && aimer.Calls(call) == 1) {
            aimer.CancelTargets();
            CHECK(scene.AimWith(own) == ErrorCode::None);
        }
    });
    CHECK(scene.AimWith(own) == ErrorCode::None);
    CHECK(aimer.Calls(TestTargetCall::Start) == 2 && aimer.Calls(TestTargetCall::Stop) == 1);
    CHECK(aimer.Calls(TestTargetCall::Aim) == 1 && aimer.IsTargeting());
    CHECK(scene.Noted("cancelled") && scene.Confirm() == 1 && scene.Noted("chosen"));
    aimer.hook.Reset();
}

// 만드는 동안 스스로 다른 조준에 쓰이면 뒤의 것을 취소한다.
TEST(WaitTargetsTask_CancelsWhenItsActorIsTaken) {
    TargetingScene scene;
    ability_test::AbilityLogs logs;
    REQUIRE(scene.Target<TestTargetActor>({}, [&](TestTargetActor& actor) noexcept {
        scene.Hook(actor, [&scene](TestTargetCall call) noexcept {
            // OnAwake에서는 아직 다 만들지 않았다.
            if (call == TestTargetCall::Awake) {
                CHECK(scene.AimWith(scene.aim) == ErrorCode::NotReady);
            } else if (call == TestTargetCall::Enable) {
                CHECK(scene.AimWith(scene.aim) == ErrorCode::None);
            }
        });
    }) == ErrorCode::None);
    CHECK(logs.Took(1, 0, "already targets") && scene.Noted("cancelled"));
    // 만든 task가 Actor를 없애므로 빌린 쪽도 다음 프레임에 취소된다.
    scene.Frame();
    scene.Frame();
    CHECK(scene.Noted("cancelled") && scene.Confirm() == 0);
}

TEST(WaitTargetsTask_CancelsWhenItsWorldChanges) {
    TargetingScene scene;
    // 빌린 Actor가 사라졌다.
    const ObjectHandle own = scene.Own();
    REQUIRE(scene.AimWith(own) == ErrorCode::None);
    REQUIRE(scene.TheWorld().DestroyActor(own));
    scene.Frame();
    scene.Frame();
    CHECK(scene.Noted("cancelled") && scene.Confirm() == 0);
    // 몸이 사라졌다.
    REQUIRE(scene.Aim({}) == ErrorCode::None);
    REQUIRE(scene.TheWorld().DestroyActor(scene.avatar));
    scene.Frame();
    scene.Frame();
    CHECK(scene.Noted("cancelled") && scene.IsGone(scene.aim));
}

// 여러 번 고르는 조준의 시간은 고를 때마다 다시 세지 않는다. 멈춘 동안에는 가지 않는다.
TEST(WaitTargetsTask_KeepsItsTimeLimit) {
    TargetingScene scene;
    REQUIRE(scene.Aim({.seconds = Limit, .once = false}) == ErrorCode::None);
    scene.Frame(Limit * 0.6);
    CHECK(scene.Confirm() == 1 && scene.Noted("chosen"));
    const uint32 aims = scene.Calls(TestTargetCall::Aim);
    scene.TheWorld().SetPaused(true);
    scene.Frame(Limit);
    CHECK(scene.Noted("") && scene.Calls(TestTargetCall::Aim) == aims);
    scene.TheWorld().SetPaused(false);
    scene.Frame(Limit * 0.6);
    CHECK(scene.Noted("late") && scene.IsGone(scene.aim));
}

// 수치를 계산하는 가운데에는 고르지도 그만두지도 않는다.
TEST(WaitTargetsTask_IgnoresAnswersInsideACalculation) {
    TargetingScene scene;
    const ObjectHandle other = scene.world.MakeWith<ability_test::TestVitalsSet>();
    ability_test::TestVitalsSet& vitals = scene.world.Attached<ability_test::TestVitalsSet>(other);
    REQUIRE(scene.Aim({}) == ErrorCode::None);
    vitals.hookData = &scene;
    vitals.clampHook = [](const ability_test::TestVitalsSet& set, const AttributeKey&) noexcept {
        TargetingScene& asked = *static_cast<TargetingScene*>(set.hookData);
        asked.Aimer().SubmitTargets();
        asked.Aimer().CancelTargets();
    };
    const ability_test::VitalKeys keys;
    REQUIRE(scene.world.Abilities(other).SetAttributeBase(keys.health, 40.0f));
    vitals.clampHook = nullptr;
    CHECK(scene.Noted("") && scene.Aimer().IsTargeting());
    CHECK(scene.Confirm() == 1 && scene.Noted("chosen"));
}

// 고르는 가운데 또 고르기를 되풀이하지 않는다.
TEST(WaitTargetsTask_DoesNotChooseInsideAChoice) {
    TargetingScene scene;
    REQUIRE(scene.Aim({.once = false}) == ErrorCode::None);
    TestTargetActor& aimer = scene.Aimer();
    scene.Hook(aimer, [&](TestTargetCall call) noexcept {
        if (call == TestTargetCall::Collect || call == TestTargetCall::Aim) {
            aimer.SubmitTargets();
        }
    });
    CHECK(scene.Confirm() == 1 && scene.Noted("chosen"));
    CHECK(scene.Calls(TestTargetCall::Collect) == 1);
    aimer.hook.Reset();
}

TEST(WaitTargetsTask_RefusesBadOptions) {
    TargetingScene scene;
    const ObjectHandle own = scene.Own();
    const double nothing = platform::PlatformMath::QuietNaN<double>();
    const auto start = [&](const WaitTargetsTask::Options& options) noexcept {
        return WaitTargetsTask::Start(scene.Running(), options, scene.Hearing()).Error();
    };
    const auto type = ClassRef<AbilityTargetActor>::Of<TestTargetActor>();
    CHECK(start({}) == ErrorCode::InvalidArgument);
    CHECK(start({.type = type, .actor = own}) == ErrorCode::InvalidArgument);
    CHECK(start({.type = type, .seconds = -1.0}) == ErrorCode::InvalidArgument);
    CHECK(start({.type = type, .seconds = nothing}) == ErrorCode::InvalidArgument);
    CHECK(start({.type = type, .confirm = TargetConfirm::Instant, .once = false}) ==
          ErrorCode::InvalidArgument);
    CHECK(start({.type = ClassRef<AbilityTargetActor>(TypeId{Guid{5, 6}})}) == ErrorCode::NotFound);
    CHECK(start({.type = ClassRef<AbilityTargetActor>(TypeIdOf<Character>())}) ==
          ErrorCode::InvalidArgument);
    CHECK(start({.actor = scene.target}) == ErrorCode::TypeMismatch);
    REQUIRE(scene.TheWorld().DestroyActor(own));
    CHECK(start({.actor = own}) == ErrorCode::Destroyed);
    const auto unfinished = scene.TheWorld().SpawnActorDeferred<TestTargetActor>();
    REQUIRE(unfinished);
    CHECK(start({.actor = unfinished.Value()}) == ErrorCode::NotReady);
    REQUIRE(scene.TheWorld().DestroyActor(unfinished.Value()));
    scene.Frame();
    CHECK(start({.actor = own}) == ErrorCode::StaleHandle);
    CHECK(scene.Noted(""));
}

// 시작하지 못하면 만든 Actor도 없앤다.
TEST(WaitTargetsTask_LeavesNothingWhenItCannotStart) {
    TargetingScene scene;
    const auto type = ClassRef<AbilityTargetActor>::Of<TestTargetActor>();
    const auto start = [&](auto&& prepare) noexcept {
        return WaitTargetsTask::Start(scene.Running(), {.type = type}, prepare, scene.Hearing())
            .Error();
    };
    CHECK(start([&](ObjectHandle actor) noexcept {
              scene.aim = actor;
              CHECK(scene.TheWorld().GetActorState(actor).Value() == ActorState::Constructed);
              return Result<void>::Failure(ErrorCode::Unsupported);
          }) == ErrorCode::Unsupported);
    CHECK(scene.IsGone(scene.aim));
    // 거르기는 준비한 뒤에 확인한다.
    CHECK(scene.Target<TestTargetActor>({}, [](TestTargetActor& actor) noexcept {
        actor.filter.requiredClass = ClassRef<Actor>(TypeId{Guid{5, 6}});
    }) == ErrorCode::NotFound);
    CHECK(scene.IsGone(scene.aim));
    // 준비하는 동안 능력이 끝났거나, 끝나고 새로 시작했다.
    for (const bool again : {false, true}) {
        REQUIRE(scene.Running().IsActive() || scene.Started(scene.ability));
        CHECK(start([&](ObjectHandle actor) noexcept {
                  scene.aim = actor;
                  CHECK(scene.Running().End());
                  if (again) {
                      CHECK(scene.Started(scene.ability));
                  }

                  return Result<void>::Success();
              }) == ErrorCode::NotReady);
        CHECK(scene.IsGone(scene.aim) && scene.Confirm() == 0);
    }

    // 준비하는 동안 다른 task를 시작해도 된다.
    CHECK(start([&](ObjectHandle) noexcept {
              CHECK(scene.AimWith(scene.Own()) == ErrorCode::None);
              return Result<void>::Success();
          }) == ErrorCode::None);
    CHECK(scene.Confirm() == 2 && scene.Noted("chosen chosen"));
    // 몸이 없다.
    REQUIRE(scene.TheWorld().DestroyActor(scene.avatar));
    CHECK(scene.Aim({}) == ErrorCode::NotFound);
}

} // namespace ability_targeting_task_tests_file

} // namespace rocks::test
