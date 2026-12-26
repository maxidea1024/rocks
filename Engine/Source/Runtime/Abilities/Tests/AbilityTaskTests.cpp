#include "AbilityTaskTestSupport.h"

#include <Abilities/AbilityActivationContext.h>
#include <Abilities/AbilityTask.h>
#include <Abilities/EffectGrantedTags.generated.h>
#include <Abilities/EffectGrantedTags.h>
#include <Abilities/Tasks/RepeatTask.h>
#include <Abilities/Tasks/WaitDelayTask.h>
#include <Abilities/Tasks/WaitTagQueryTask.h>
#include <Abilities/Tasks/WaitTagTask.h>
#include <Base/InitializerList.h>
#include <Core/Function.h>
#include <GameplayTasks/GameplayTask.h>
#include <GameplayTasks/GameplayTaskAllocator.h>
#include <Platform/PlatformMath.h>

// 능력 task의 수명과 시각이다(Docs/Design/Abilities 7.1절, 7.2절).
namespace rocks::test {

namespace ability_task_tests_file {

namespace {

using ability_test::AbilityLogs;
using ability_test::AbilityTaskScene;
using ability_test::TestAbility;
using ability_test::TestAbilityCall;

constexpr StringView RootedTag = "State.Rooted";

// 게임이 만든 task다. 받은 호출을 적는다.
class NotingTask final : public AbilityTask {
public:
    using Callback = Function<void()>;

    template <class Call>
    static Result<SharedPtr<NotingTask>> Start(AbilityTaskScene& scene, StringView name,
                                               Call&& function,
                                               ErrorCode refusal = ErrorCode::None) noexcept {
        return StartNew<NotingTask>(scene.Running(), Forward<Call>(function), scene, name, refusal);
    }

    NotingTask(Allocator& allocator, Callback&& function, AbilityTaskScene& scene, StringView name,
               ErrorCode refusal) noexcept
        : AbilityTask(allocator), callback_(Move(function)), scene_(scene), name_(name),
          refusal_(refusal) {
    }

    bool Tell() noexcept {
        return Notify([this]() noexcept { callback_(); });
    }

    Result<void> Alarm(double seconds) noexcept {
        return SetTimer(seconds);
    }

    Result<void> AlarmAt(double time) noexcept {
        return SetTimerAt(time);
    }

    // 때가 되면 한 번, seconds만큼 지난 때로 다시 정한다.
    void RepeatLate(double seconds) noexcept {
        late_ = seconds;
    }

    void Silence() noexcept {
        ClearTimer();
    }

    double Time() const noexcept {
        return Now();
    }

    bool HasSystem() const noexcept {
        return AbilitySystem() != nullptr;
    }

    ErrorCode Resolves(ObjectHandle target) const noexcept {
        return ResolveTarget(target).Error();
    }

    // 끝나면서 컴포넌트를 World에서 뺀다.
    bool leaves = false;

private:
    Result<void> Prepare() noexcept override {
        // 기다리지 못하게 되어도 timer는 남지 않는다.
        if (auto set = SetTimer(0.25); !set) {
            return set;
        }

        ClearTimer();
        return refusal_ == ErrorCode::None ? Result<void>::Success()
                                           : Result<void>::Failure(refusal_);
    }

    void OnTimer() noexcept override {
        scene_.Note("timer");
        if (late_ > 0.0) {
            const double time = Now() - late_;
            late_ = 0.0;
            CHECK(SetTimerAt(time));
        }
    }

    void OnDestroy(bool ownerFinished) noexcept override {
        AbilityTask::OnDestroy(ownerFinished);
        scene_.Note(name_);
        scene_.Note(ownerFinished ? StringView("owner") : StringView("alone"));
        if (leaves) {
            leaves = false;
            scene_.LeaveNow();
        }
    }

    Callback callback_;
    AbilityTaskScene& scene_;
    StringView name_;
    ErrorCode refusal_;
    double late_ = 0.0;
};

// 능력을 모르는 task다.
class PlainTask final : public GameplayTask {
public:
    explicit PlainTask(Allocator& allocator) noexcept : GameplayTask(allocator) {
    }
};

} // namespace

// --- 시간 ---

TEST(WaitDelayTask_CallsOnce) {
    AbilityTaskScene scene;
    auto task = WaitDelayTask::Start(scene.Running(), 0.5f, scene.Noting("done"));
    REQUIRE(task);
    CHECK(task.Value()->IsActive() && task.Value()->TasksComponent() == scene.component);
    CHECK(task.Value()->OwnerActor() == scene.Abilities().OwnerActor());
    CHECK(task.Value()->AvatarActor() == scene.Abilities().AvatarActor());
    scene.Frame(0.4);
    CHECK(scene.Noted(""));
    scene.Frame(0.2);
    CHECK(scene.Noted("done") && task.Value()->IsFinished());
    // 능력은 끝난 task를 놓는다.
    CHECK(scene.Running().GameplayTasksComponentFor(*task.Value()).IsNull());
    scene.Frame(1.0);
    CHECK(scene.Noted("") && scene.Running().IsActive());
}

// 0초는 다음 프레임이다. 이어서 걸면 프레임마다 하나씩이다.
TEST(WaitDelayTask_ZeroIsTheNextFrame) {
    AbilityTaskScene scene;
    REQUIRE(WaitDelayTask::Start(scene.Running(), 0.0f, [&]() noexcept {
        scene.Note("first");
        CHECK(WaitDelayTask::Start(scene.Running(), 0.0f, scene.Noting("second")));
    }));
    CHECK(scene.Noted(""));
    scene.Frame(1.0);
    CHECK(scene.Noted("first"));
    scene.Frame();
    CHECK(scene.Noted("second"));
    scene.Frame();
    CHECK(scene.Noted(""));
}

// 프레임이 1ms보다 짧아도 0초는 바로 다음 프레임이다.
TEST(WaitDelayTask_ZeroKeepsUpWithShortFrames) {
    AbilityTaskScene scene;
    constexpr double ShortFrame = 0.0002;
    constexpr uint32 FrameCount = 5;

    struct Chain {
        void Next() noexcept {
            CHECK(WaitDelayTask::Start(scene.Running(), 0.0f, [this]() noexcept {
                ++calls;
                Next();
            }));
        }

        AbilityTaskScene& scene;
        uint32 calls = 0;
    };

    Chain chain{scene};
    chain.Next();
    for (uint32 frame = 1; frame <= FrameCount; ++frame) {
        scene.Frame(ShortFrame);
        CHECK(chain.calls == frame);
    }
}

// 한 프레임에 겹친 것은 시각 순서이고, 그 안에서 건 것은 그 시각부터 센다.
TEST(WaitDelayTask_KeepsTheOrderInASlowFrame) {
    AbilityTaskScene scene;
    REQUIRE(WaitDelayTask::Start(scene.Running(), 0.5f, scene.Noting("late")));
    REQUIRE(WaitDelayTask::Start(scene.Running(), 0.2f, [&]() noexcept {
        scene.Note("early");
        CHECK(WaitDelayTask::Start(scene.Running(), 0.2f, scene.Noting("chained")));
        // 짧은 시간은 하한으로 올려 끝없이 돌지 않는다.
        CHECK(WaitDelayTask::Start(scene.Running(), 0.0001f, scene.Noting("short")));
    }));
    scene.Frame(1.0);
    CHECK(scene.Noted("early short chained late"));
}

// 같은 때면 효과의 일이 먼저다. 5초짜리 효과와 5초를 기다린 능력이면 능력은 효과가 끝난 것을 본다.
TEST(WaitDelayTask_SeesTheEffectThatEndsWithIt) {
    AbilityTaskScene scene;
    const auto look = [&]() noexcept {
        scene.Note(scene.Abilities().TagCount(scene.world.Tag(RootedTag)) == 0 ? "ended"
                                                                               : "running");
    };
    REQUIRE(WaitDelayTask::Start(scene.Running(), 2.0f, look));
    REQUIRE(WaitDelayTask::Start(scene.Running(), 1.5f, look));
    const ObjectHandle effect = scene.assets.Effect();
    scene.assets.SetDuration(effect, 2.0f);
    scene.assets.AddTag(scene.assets.AddRule<EffectGrantedTags>(effect).tags, RootedTag);
    const auto spec = scene.Abilities().MakeEffectSpec(scene.assets.Built(effect),
                                                       AbilityTemplateSet::Root, 1.0f);
    REQUIRE(spec);
    REQUIRE(scene.Abilities().ApplyEffect(spec.Value()));
    scene.Frame(3.0);
    CHECK(scene.Noted("running ended"));
}

TEST(WaitDelayTask_StopsWithTheWorld) {
    AbilityTaskScene scene;
    REQUIRE(WaitDelayTask::Start(scene.Running(), 0.1f, scene.Noting("done")));
    scene.world.world->Clock().SetPaused(true);
    scene.Frame(1.0);
    CHECK(scene.Noted(""));
    scene.world.world->Clock().SetPaused(false);
    scene.Frame(0.2);
    CHECK(scene.Noted("done"));
}

// 게임 시간의 배율을 따른다.
TEST(WaitDelayTask_FollowsTheTimeScale) {
    AbilityTaskScene scene;
    World& world = *scene.world.world;
    REQUIRE(WaitDelayTask::Start(scene.Running(), 0.5f, scene.Noting("done")));
    REQUIRE(world.SetTimeDilation(0.5));
    scene.Frame(0.8);
    CHECK(scene.Noted(""));
    scene.Frame(0.4);
    CHECK(scene.Noted("done"));
}

TEST(WaitDelayTask_RefusesBadTimes) {
    AbilityTaskScene scene;
    const float bad[] = {-0.1f, platform::PlatformMath::QuietNaN<float>(),
                         platform::PlatformMath::Infinity<float>()};
    for (const float seconds : bad) {
        CHECK(WaitDelayTask::Start(scene.Running(), seconds, scene.Noting("bad")).Error() ==
              ErrorCode::InvalidArgument);
    }

    scene.Frame(1.0);
    CHECK(scene.Noted(""));
}

// 첫 번은 바로 한다. 프레임이 느려도 수가 같고, 때는 시작에서 센다.
TEST(RepeatTask_KeepsItsCount) {
    AbilityTaskScene scene;
    uint32 calls = 0;
    auto task = RepeatTask::Start(scene.Running(), {.interval = 0.1f, .count = 4},
                                  [&](const RepeatStep& step) noexcept {
                                      CHECK(step.index == calls);
                                      ++calls;
                                      CHECK(step.isLast == (calls == 4));
                                  });
    REQUIRE(task);
    CHECK(calls == 1);
    scene.Frame(0.25);
    CHECK(calls == 3 && task.Value()->IsActive());
    scene.Frame(0.04);
    CHECK(calls == 3);
    scene.Frame(0.02);
    CHECK(calls == 4 && task.Value()->IsFinished());
    scene.Frame(1.0);
    CHECK(calls == 4);
}

TEST(RepeatTask_StopsWhenToldTo) {
    AbilityTaskScene scene;
    uint32 calls = 0;
    SharedPtr<RepeatTask> running;
    auto task = RepeatTask::Start(scene.Running(), {.interval = 0.1f, .count = 10},
                                  [&](const RepeatStep&) noexcept {
                                      ++calls;
                                      if (calls == 3) {
                                          running->EndTask();
                                      }
                                  });
    REQUIRE(task);
    running = task.Value();
    scene.Frame(5.0);
    CHECK(calls == 3 && running->IsFinished());
    // 한 번이면 시작하면서 끝난다.
    auto once =
        RepeatTask::Start(scene.Running(), {.interval = 0.1f, .count = 1},
                          [&](const RepeatStep& step) noexcept { calls += step.isLast ? 10 : 0; });
    CHECK(once && once.Value()->IsFinished() && calls == 13);
    for (const RepeatTask::Options& options :
         {RepeatTask::Options{.interval = 0.1f, .count = 0},
          RepeatTask::Options{.interval = 0.0f, .count = 2},
          RepeatTask::Options{.interval = 0.0009f, .count = 2},
          RepeatTask::Options{.interval = platform::PlatformMath::QuietNaN<float>(), .count = 2}}) {
        CHECK(RepeatTask::Start(scene.Running(), options, [&](const RepeatStep&) noexcept {
                  ++calls;
              }).Error() == ErrorCode::InvalidArgument);
    }

    CHECK(calls == 13);
}

// --- 수명 ---

// 능력이 끝나면 나중 것부터 끝나고, OnEnd는 모두 끝난 뒤다.
TEST(AbilityTask_EndsWithTheAbility) {
    AbilityTaskScene scene;
    auto first = NotingTask::Start(scene, "first", scene.Noting("called"));
    auto second = NotingTask::Start(scene, "second", scene.Noting("called"));
    auto alone = NotingTask::Start(scene, "third", scene.Noting("called"));
    REQUIRE(first && second && alone);
    CHECK(first.Value()->Tell() && scene.Noted("called"));
    alone.Value()->EndTask();
    CHECK(scene.Noted("third alone") && !alone.Value()->Tell());
    scene.OnCall([&](TestAbilityCall call, TestAbility& ability) noexcept {
        if (call == TestAbilityCall::End) {
            scene.Note("end");
            CHECK(first.Value()->IsFinished() && !first.Value()->Tell());
            CHECK(WaitDelayTask::Start(ability, 0.0f, scene.Noting("bad")).Error() ==
                  ErrorCode::NotReady);
        }
    });
    REQUIRE(second.Value()->Alarm(0.1));
    REQUIRE(scene.Running().End());
    CHECK(scene.Noted("second owner first owner end"));
    CHECK(!second.Value()->HasSystem() && second.Value()->Resolves({}) == ErrorCode::NotReady);
    CHECK(second.Value()->Alarm(0.1).Error() == ErrorCode::NotReady);
    scene.Frame(1.0);
    CHECK(scene.Noted(""));
    scene.probe.hook.Reset();
}

// 앞의 시작에 건 것은 다음 시작에 불리지 않는다.
TEST(AbilityTask_BelongsToOneRun) {
    AbilityTaskScene scene;
    auto task = NotingTask::Start(scene, "old", scene.Noting("called"));
    REQUIRE(task);
    REQUIRE(WaitDelayTask::Start(scene.Running(), 0.1f, scene.Noting("late")));
    CHECK(scene.Started(scene.ability));
    CHECK(scene.Noted("old owner") && !task.Value()->Tell());
    scene.Frame(1.0);
    CHECK(scene.Noted("") && scene.Running().IsActive());
}

TEST(AbilityTask_StartsOnlyWhileRunning) {
    AbilityTaskScene scene;
    const AbilityHandle idle = scene.Give(scene.Definition());
    TestAbility& ability = scene.Object(idle);
    const auto start = [&]() noexcept {
        return WaitDelayTask::Start(ability, 0.0f, scene.Noting("bad")).Error();
    };
    CHECK(start() == ErrorCode::NotReady);
    // CanActivate와 시작한다는 알림 안에서는 아직 돌지 않는다.
    ErrorCode asked = ErrorCode::None;
    auto whileAsked = decltype(scene.probe.whileAsked)::TryCreate(
        scene.world.system, [&](const TestAbility&) noexcept { asked = start(); });
    REQUIRE(whileAsked);
    scene.probe.whileAsked = Move(whileAsked.Value());
    ErrorCode announced = ErrorCode::None;
    const AbilityWatchHandle watch = scene.Watch([&](const AbilityEvent& event) noexcept {
        if (event.kind == AbilityEventKind::Activated) {
            announced = start();
        }
    });
    CHECK(scene.Started(idle));
    CHECK(asked == ErrorCode::Busy && announced == ErrorCode::NotReady);
    scene.probe.whileAsked.Reset();
    REQUIRE(scene.Abilities().RemoveAbility(idle));
    CHECK(start() == ErrorCode::NotReady);
    scene.Frame(1.0);
    CHECK(scene.Noted(""));
}

// 준비에 실패하면 돌지 않고 아무것도 남지 않는다.
TEST(AbilityTask_FailedPreparationLeavesNothing) {
    AbilityTaskScene scene;
    const detail::AbilitySystemState& state = scene.world.State(scene.component);
    const usize slots = state.WorldState()->schedule.SlotCount();
    CHECK(NotingTask::Start(scene, "bad", scene.Noting("called"), ErrorCode::Unsupported).Error() ==
          ErrorCode::Unsupported);
    CHECK(state.WorldState()->schedule.SlotCount() == slots && scene.Noted(""));
}

TEST(AbilityTask_HasOneTimer) {
    AbilityTaskScene scene;
    const detail::AbilitySystemState& state = scene.world.State(scene.component);
    const usize slots = state.WorldState()->schedule.SlotCount();
    auto made = NotingTask::Start(scene, "task", scene.Noting("called"));
    REQUIRE(made);
    NotingTask& task = *made.Value();
    REQUIRE(task.Alarm(0.1) && task.Alarm(0.5));
    CHECK(state.WorldState()->schedule.SlotCount() == slots + 1);
    scene.Frame(0.3);
    CHECK(scene.Noted(""));
    scene.Frame(0.3);
    CHECK(scene.Noted("timer"));
    REQUIRE(task.Alarm(0.1));
    task.Silence();
    scene.Frame(0.3);
    CHECK(scene.Noted(""));
    // 지난 때면 다음 차례다.
    REQUIRE(task.AlarmAt(task.Time() - 1.0));
    scene.Frame();
    CHECK(scene.Noted("timer"));
    CHECK(task.AlarmAt(platform::PlatformMath::QuietNaN<double>()).Error() ==
          ErrorCode::InvalidArgument);
    task.EndTask();
    CHECK(state.WorldState()->schedule.SlotCount() == slots);
}

// 함수 안에서 지난 때를 정해도 한 프레임이 끝난다.
TEST(AbilityTask_LateTimerMovesOn) {
    AbilityTaskScene scene;
    auto made = NotingTask::Start(scene, "task", scene.Noting("called"));
    REQUIRE(made);
    made.Value()->RepeatLate(5.0);
    REQUIRE(made.Value()->Alarm(0.1));
    scene.Frame(1.0);
    CHECK(scene.Noted("timer timer") && made.Value()->IsActive());
}

// 어느 할당이 실패해도 시작하지 않은 것이면 아무것도 남지 않고 함수도 부르지 않는다.
TEST(AbilityTask_StartsWholeOrNotAtAll) {
    bool finished = false;
    uint32 failures = 0;
    for (uint32 attempt = 1; !finished; ++attempt) {
        AbilityTaskScene scene;
        scene.AddOwned(RootedTag);
        const detail::AbilitySystemState& state = scene.world.State(scene.component);
        const usize slots = state.WorldState()->schedule.SlotCount();
        scene.world.memory.FailOnAttempt(attempt);
        auto ready = WaitTagTask::Start(scene.Running(), {.tag = scene.world.Tag(RootedTag)},
                                        scene.Noting("ready"));
        auto waiting = WaitDelayTask::Start(scene.Running(), 0.1f, scene.Noting("done"));
        finished = scene.world.memory.Attempts() < attempt;
        scene.world.memory.DisableFailure();
        CHECK(ready || ready.Error() == ErrorCode::OutOfMemory);
        CHECK(waiting || waiting.Error() == ErrorCode::OutOfMemory);
        CHECK(scene.Noted(ready ? "ready" : ""));
        CHECK(!ready || ready.Value()->IsFinished());
        CHECK(!waiting || waiting.Value()->IsActive());
        CHECK(state.WorldState()->schedule.SlotCount() == slots + (waiting ? 1u : 0u));
        scene.Frame(0.5);
        CHECK(scene.Noted(waiting ? "done" : "") && scene.Running().IsActive());
        failures += ready && waiting ? 0u : 1u;
    }

    CHECK(failures > 0);
}

// --- 함수 안에서 하는 일 ---

// 능력이 자기 함수에서 하는 것처럼, 다시 시작하기는 함수가 끝난 뒤다.
TEST(AbilityTask_CallbackMayRestartTheAbility) {
    AbilityTaskScene scene;
    REQUIRE(WaitDelayTask::Start(scene.Running(), 0.1f, [&]() noexcept {
        CHECK(scene.Running().End());
        CHECK(scene.Start(scene.ability).outcome == AbilityActivationOutcome::Deferred);
        CHECK(!scene.Running().IsActive());
        scene.Note("back");
    }));
    REQUIRE(WaitDelayTask::Start(scene.Running(), 0.2f, scene.Noting("bad")));
    scene.journal.Clear();
    scene.Frame(1.0);
    CHECK(scene.Noted("back") && scene.Running().IsActive());
    CHECK(scene.journal.Took("end1 Ended1 can1 Activated1 activate1"));
}

TEST(AbilityTask_CallbackMayRemoveTheComponent) {
    AbilityTaskScene scene;
    auto other = NotingTask::Start(scene, "other", scene.Noting("called"));
    REQUIRE(other);
    auto waiting =
        WaitTagTask::Start(scene.Running(), {.tag = scene.world.Tag(RootedTag)}, [&]() noexcept {
            scene.LeaveNow();
            scene.Note("left");
        });
    REQUIRE(waiting);
    scene.AddOwned(RootedTag);
    CHECK(scene.Noted("other owner left"));
    CHECK(waiting.Value()->IsFinished() && other.Value()->IsFinished());
    CHECK(!other.Value()->HasSystem() && !other.Value()->Tell());
}

// task가 끝나면서 컴포넌트를 빼도 능력의 OnEnd는 한 번 부른다.
TEST(AbilityTask_EndMayRemoveTheComponent) {
    for (const bool cancels : {false, true}) {
        AbilityTaskScene scene;
        auto first = NotingTask::Start(scene, "first", scene.Noting("called"));
        auto second = NotingTask::Start(scene, "second", scene.Noting("called"));
        REQUIRE(first && second);
        scene.OnCall([&](TestAbilityCall call, TestAbility&) noexcept {
            if (call == TestAbilityCall::End) {
                scene.Note("end");
            }
        });
        second.Value()->leaves = true;
        REQUIRE(cancels ? scene.Running().Cancel() : scene.Running().End());
        CHECK(scene.Noted("second owner first owner end"));
        CHECK(first.Value()->IsFinished());
        scene.probe.hook.Reset();
    }
}

// 이미 이루어진 것을 기다리며 서로를 시작시키면 한도에서 끊긴다.
TEST(AbilityTask_StopsWhenTooDeep) {
    AbilityTaskScene scene;
    AbilityLogs logs;
    scene.AddOwned(RootedTag);

    struct Chain {
        void Next() noexcept {
            ++calls;
            last = WaitTagTask::Start(scene.Running(), {.tag = scene.world.Tag(RootedTag)},
                                      [this]() noexcept { Next(); })
                       .Error();
            deepest = last == ErrorCode::None ? deepest : last;
        }

        AbilityTaskScene& scene;
        uint32 calls = 0;
        ErrorCode last = ErrorCode::None;
        ErrorCode deepest = ErrorCode::None;
    };

    Chain chain{scene};
    chain.Next();
    CHECK(chain.calls == detail::AbilityWorldState::MaxDepth + 1);
    CHECK(chain.deepest == ErrorCode::CapacityExceeded && chain.last == ErrorCode::None);
    CHECK(logs.Took(1, 0, "start each other too deep") && scene.Running().IsActive());
}

// --- 다른 task ---

// 능력을 모르는 task도 능력과 함께 끝난다.
TEST(AbilityTask_OwnsPlainTasks) {
    AbilityTaskScene scene;
    AbilityLogs logs;
    const auto start = [&]() noexcept {
        auto made = GameplayTask::Create<PlainTask>();
        if (!made || !made.Value()->InitTask(*scene.world.world, scene.Running().Handle(),
                                             GameplayTaskPriority::Default)) {
            platform::Fatal("Test task could not be made");
        }

        made.Value()->ReadyForActivation();
        return SharedPtr<PlainTask>(made.Value());
    };
    const SharedPtr<PlainTask> task = start();
    CHECK(task->IsActive() && task->TasksComponent() == scene.component);
    REQUIRE(scene.Running().End());
    CHECK(task->IsFinished() && task->HasOwnerFinished() && logs.Took(0));
    CHECK(start()->IsFinished() && logs.Took(1, 0, "is not running"));
}

// 부모가 끝나면 자식도 끝난다. 자식은 능력의 것이기도 하다.
TEST(AbilityTask_EndsItsChildren) {
    AbilityTaskScene scene;
    auto parent = NotingTask::Start(scene, "parent", scene.Noting("called"));
    auto child = NotingTask::Start(scene, "child", scene.Noting("called"));
    REQUIRE(parent && child && parent.Value()->AddChildTask(child.Value()));
    parent.Value()->EndTask();
    CHECK(scene.Noted("child alone parent alone") && scene.Running().IsActive());
    CHECK(scene.Running().GameplayTasksComponentFor(*child.Value()).IsNull());
}

// 다른 능력의 task를 자식으로 맡겨도, 부모와 함께 끝난 것을 그 능력이 안다.
TEST(AbilityTask_MayOwnTasksOfOthers) {
    AbilityTaskScene scene;
    const AbilityHandle other = scene.Give(scene.Definition());
    CHECK(scene.Started(other));
    auto parent = NotingTask::Start(scene, "parent", scene.Noting("called"));
    auto child = WaitDelayTask::Start(scene.Object(other), 0.5f, scene.Noting("bad"));
    REQUIRE(parent && child && parent.Value()->AddChildTask(child.Value()));
    CHECK(!scene.Object(other).GameplayTasksComponentFor(*child.Value()).IsNull());
    REQUIRE(scene.Running().End());
    CHECK(child.Value()->IsFinished() && scene.Object(other).IsActive());
    CHECK(scene.Object(other).GameplayTasksComponentFor(*child.Value()).IsNull());
    scene.Frame(1.0);
    CHECK(scene.Noted("parent owner"));
}

// 엔진의 task도 능력이 먼저 끝나면 더 부르지 않는다.
TEST(AbilityTask_EngineTasksStopWithTheAbility) {
    AbilityTaskScene scene;
    uint32 calls = 0;
    auto repeat = RepeatTask::Start(scene.Running(), {.interval = 0.1f, .count = 10},
                                    [&](const RepeatStep&) noexcept { ++calls; });
    auto tag = WaitTagTask::Start(scene.Running(), {.tag = scene.world.Tag(RootedTag)},
                                  scene.Noting("bad"));
    auto query = WaitTagQueryTask::Start(
        scene.Running(), scene.Query(tags::TagQueryExpressionType::AnyTagsMatch, {RootedTag}), {},
        scene.Noting("bad"));
    REQUIRE(repeat && tag && query && calls == 1);
    REQUIRE(scene.Running().End());
    CHECK(repeat.Value()->IsFinished() && tag.Value()->IsFinished() && query.Value()->IsFinished());
    scene.AddOwned(RootedTag);
    scene.Frame(1.0);
    CHECK(calls == 1 && scene.Noted(""));
}

TEST(AbilityTask_SurvivesOutOfMemory) {
    AbilityTaskScene scene;
    const detail::AbilitySystemState& state = scene.world.State(scene.component);
    scene.AddOwned("Team");
    // World의 메모리와 task의 메모리에서 저마다 한 번씩 실패시킨다. World의 배열은 한 번 자라면
    // 다시 할당하지 않으므로 먼저 한다.
    NFailAllocator tasks(scene.world.system);
    {
        const ScopedGameplayTaskAllocatorOverride scope(tasks);
        for (NFailAllocator* const failing : {&scene.world.memory, &tasks}) {
            uint32 failures = 0;
            bool finished = false;
            for (uint32 attempt = 1; !finished; ++attempt) {
                const usize slots = state.WorldState()->schedule.SlotCount();
                failing->FailOnAttempt(attempt);
                auto delayed = WaitDelayTask::Start(scene.Running(), 0.1f, scene.Noting("delayed"));
                auto tagged = WaitTagTask::Start(
                    scene.Running(), {.tag = scene.world.Tag(RootedTag)}, scene.Noting("tagged"));
                finished = failing->Attempts() < attempt;
                failing->DisableFailure();
                CHECK(delayed.IsOk() || delayed.Error() == ErrorCode::OutOfMemory);
                CHECK(tagged.IsOk() || tagged.Error() == ErrorCode::OutOfMemory);
                failures += delayed.IsOk() && tagged.IsOk() ? 0u : 1u;
                CHECK(!finished || (delayed.IsOk() && tagged.IsOk()));
                CHECK(state.WorldState()->schedule.SlotCount() ==
                      slots + (delayed.IsOk() ? 1u : 0u));
                scene.AddOwned(RootedTag);
                scene.Frame(0.2);
                CHECK(scene.Noted(delayed.IsOk() && tagged.IsOk() ? "tagged delayed"
                                  : delayed.IsOk()                ? "delayed"
                                                                  : "tagged"));
                scene.RemoveOwned(RootedTag);
            }

            CHECK(failures > 0);
        }

        REQUIRE(scene.Running().End());
    }
}

} // namespace ability_task_tests_file
} // namespace rocks::test
