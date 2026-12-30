#include "AnimationGraphMachineTestScene.h"

#include <AnimationGraph/AnimationTransitionRequestOptions.h>
#include <AnimationGraph/AnimationValueContext.h>
#include <AnimationGraph/Nodes/AnimationTransitionRequestedProperties.generated.h>
#include <AnimationGraph/Nodes/AnimationTransitionRequestedProperties.h>
#include <Platform/PlatformMath.h>

#include <Base/InitializerList.h>

// 전이 요청의 대기열과 그것을 읽는 조건이다(Docs/Design/AnimationGraph 6.6·17.2절).
namespace animation_graph_machine_request_tests {

using namespace animation_graph_play_test;
using Queue = AnimationTransitionQueue;
using Overwrite = AnimationTransitionOverwrite;

constexpr double Frame = 0.25;
// 시험하는 동안 끝나지 않는 유지 시간이다.
constexpr float LongLifetime = 1000.0f;

// 전이는 모두 섞지 않는다. 처음에는 첫 상태에 있다.
struct RequestScene : MachineScene {
    // name의 요청이 왔는지 읽는 명령이다.
    uint32 Requested(StringView name) noexcept {
        const uint32 command = t.Command(AnimationTransitionRequestedNodeKey, {});
        CommandProperties<AnimationTransitionRequestedProperties>(
            [&](NodePropertyWriter& writer) noexcept {
                return writer.WriteText("name", name).IsOk();
            });
        return command;
    }

    AnimationProgramCondition When(StringView name) noexcept {
        const uint32 command = Requested(name);
        return MakeCondition(t, TableBuilder::Result(command), {command});
    }

    AnimationProgramCondition WhenNot(StringView name) noexcept {
        const uint32 command = Requested(name);
        const uint32 result = t.Command("Animation.Not", {TableBuilder::Result(command)});
        return MakeCondition(t, TableBuilder::Result(result), {command, result});
    }

    AnimationProgramCondition WhenAlso(StringView name, AnimationValueRef other) noexcept {
        const uint32 command = Requested(name);
        const uint32 result = t.Command("Animation.And", {TableBuilder::Result(command), other});
        return MakeCondition(t, TableBuilder::Result(result), {command, result});
    }

    AnimationProgramCondition WhenEither(StringView first, StringView second) noexcept {
        const uint32 a = Requested(first);
        const uint32 b = Requested(second);
        const uint32 result =
            t.Command("Animation.Or", {TableBuilder::Result(a), TableBuilder::Result(b)});
        return MakeCondition(t, TableBuilder::Result(result), {a, b, result});
    }

    template <typename Condition>
    uint32 Then(uint32 from, uint32 to, const Condition& condition) noexcept {
        TransitionOptions options;
        options.seconds = 0.0f;
        return machine.Go(from, to, condition, options);
    }

    // A와 B를 요청 "Go"로 오간다.
    void AddPair() noexcept {
        const uint32 a = Hold("A", 0.0f);
        const uint32 b = Hold("B", 8.0f);
        (void)Then(a, b, When("Go"));
        (void)Then(b, a, When("Go"));
    }

    bool Begin(uint32 maxRequests = 32) noexcept {
        MachineOptions options;
        options.maxRequests = maxRequests;
        return StartMachine(0, options) && Advance(Frame);
    }

    Result<void> Try(StringView name, float lifetime) noexcept {
        AnimationTransitionRequestOptions options;
        options.lifetime = lifetime;
        const Name request = name.IsEmpty() ? Name() : N(name);
        return graph->RequestTransition(request, options, worldSeconds);
    }

    void Request(StringView name, Queue queue = Queue::Shared,
                 Overwrite overwrite = Overwrite::Append, float lifetime = LongLifetime) noexcept {
        AnimationTransitionRequestOptions options;
        options.lifetime = lifetime;
        options.queue = queue;
        options.overwrite = overwrite;
        CHECK(graph->RequestTransition(N(name), options, worldSeconds));
    }

    // 갱신 한 번에 바뀐 상태의 수다.
    usize Changes(double seconds = Frame) noexcept {
        CHECK(Advance(seconds));
        return ChangeCount();
    }
};

TEST(AnimationGraphMachineRequests_SharedIsUsedOnce) {
    RequestScene scene;
    scene.AddPair();
    REQUIRE(scene.Begin());
    CHECK(scene.Changes() == 0);
    scene.Request("Go");
    // B에서 돌아오는 전이는 같은 요청을 쓰지 못한다.
    CHECK(scene.Changes() == 1 && scene.IsIn("B"));
    CHECK(scene.Changes() == 0);
    scene.Request("Else");
    CHECK(scene.Changes() == 0);
    // 이름은 대소문자를 가리지 않는다.
    scene.Request("go");
    scene.Request("GO");
    CHECK(scene.Changes() == 2 && scene.IsIn("B"));
    CHECK(scene.Changes() == 0);
}

TEST(AnimationGraphMachineRequests_UniqueIsUsedOncePerTransition) {
    RequestScene scene;
    scene.AddPair();
    REQUIRE(scene.Begin());
    scene.Request("Go", Queue::Unique);
    CHECK(scene.Changes() == 2 && scene.IsIn("A"));
    CHECK(scene.Changes() == 0);
    // 남아 있는 것과 따로 센다.
    scene.Request("Go", Queue::Unique);
    CHECK(scene.Changes() == 2 && scene.IsIn("A"));
}

// 요청 둘을 이어서 보냈을 때 몇 번 바뀌는지다. 한 갱신에 셋까지 바뀐다.
TEST(AnimationGraphMachineRequests_EveryQueueAndOverwrite) {
    struct Case {
        Queue queue;
        Overwrite overwrite;
        usize changes;
    };
    const Case cases[] = {
        {Queue::Shared, Overwrite::Append, 2},    {Queue::Shared, Overwrite::Ignore, 1},
        {Queue::Shared, Overwrite::Overwrite, 1}, {Queue::Unique, Overwrite::Append, 4},
        {Queue::Unique, Overwrite::Ignore, 2},    {Queue::Unique, Overwrite::Overwrite, 2},
    };
    for (const Case& entry : cases) {
        RequestScene scene;
        scene.AddPair();
        REQUIRE(scene.Begin());
        scene.Request("Go", entry.queue, entry.overwrite);
        scene.Request("Go", entry.queue, entry.overwrite);
        CHECK(scene.Changes() + scene.Changes() == entry.changes);
        CHECK(scene.Changes() == 0);
    }
}

// Overwrite는 이미 쓴 기록도 지우고, Ignore는 다 쓴 Unique가 남아 있어도 새것을 버린다.
TEST(AnimationGraphMachineRequests_OverwriteAfterUse) {
    RequestScene scene;
    scene.AddPair();
    REQUIRE(scene.Begin());
    scene.Request("Go", Queue::Unique);
    CHECK(scene.Changes() == 2);
    scene.Request("Go", Queue::Unique, Overwrite::Ignore);
    CHECK(scene.Changes() == 0);
    scene.Request("Go", Queue::Unique, Overwrite::Overwrite);
    CHECK(scene.Changes() == 2);
    // 방식도 새 요청의 것이다.
    scene.Request("Go", Queue::Shared, Overwrite::Overwrite);
    CHECK(scene.Changes() == 1 && scene.IsIn("B"));
}

// 갱신이 다루는 시간에 한순간이라도 남아 있던 요청은 본다.
TEST(AnimationGraphMachineRequests_Lifetime) {
    const auto waits = [](uint32 updates, double seconds) noexcept {
        RequestScene scene;
        const AnimationValueRef open = scene.Switch("Open");
        const uint32 a = scene.Hold("A", 0.0f);
        const uint32 b = scene.Hold("B", 8.0f);
        (void)scene.Then(a, b, scene.WhenAlso("Go", open));
        CHECK(scene.Begin());
        scene.Request("Go", Queue::Shared, Overwrite::Append, 0.5f);
        for (uint32 update = 0; update + 1 < updates; ++update) {
            CHECK(scene.Changes(seconds) == 0);
        }

        scene.On(open);
        return scene.Changes(seconds) == 1;
    };
    // 유지 시간은 0.5초다. 끝나는 순간에 시작하는 갱신은 보지 않는다.
    CHECK(waits(1, 0.25) && waits(2, 0.25) && !waits(3, 0.25));
    CHECK(waits(4, 0.125) && !waits(5, 0.125));
    // 유지 시간보다 긴 프레임이다.
    CHECK(waits(1, 10.0) && !waits(2, 10.0));
    // 월드가 멈춰 있으면 요청도 늙지 않는다.
    CHECK(waits(20, 0.0));
}

TEST(AnimationGraphMachineRequests_InvalidRequests) {
    RequestScene scene;
    scene.AddPair();
    REQUIRE(scene.Begin());
    const auto rejects = [&](StringView name, float lifetime) noexcept {
        const auto requested = scene.Try(name, lifetime);
        return !requested && requested.Error() == ErrorCode::InvalidArgument;
    };
    CHECK(rejects("", 1.0f) && rejects("Go", 0.0f) && rejects("Go", -1.0f));
    CHECK(rejects("Go", platform::PlatformMath::Infinity<float>()));
    CHECK(rejects("Go", platform::PlatformMath::QuietNaN<float>()));
    CHECK(scene.Changes() == 0);
    CHECK(scene.Try("Go", 1.0f) && scene.Changes() == 1);
}

TEST(AnimationGraphMachineRequests_Capacity) {
    RequestScene scene;
    const uint32 a = scene.Hold("A", 0.0f);
    const uint32 b = scene.Hold("B", 8.0f);
    const uint32 c = scene.Hold("C", 16.0f);
    (void)scene.Then(a, b, scene.When("First"));
    (void)scene.Then(a, c, scene.When("Second"));
    (void)scene.Then(c, a, scene.When("Third"));
    REQUIRE(scene.Begin(2));
    scene.Request("First");
    scene.Request("Second");
    scene.Request("Third");
    // 가장 오래된 First가 밀려났다.
    CHECK(scene.Changes() == 2 && scene.Changed(0, "A", "C") && scene.Changed(1, "C", "A"));
    const Span<const AnimationStateWarning> warnings = scene.graph->StateWarnings();
    REQUIRE(warnings.Size() == 1);
    CHECK(warnings[0].kind == AnimationStateWarningKind::TooManyRequests &&
          warnings[0].machine == scene.N(MainMachine));
    for (uint32 request = 0; request < 4; ++request) {
        scene.Request("Else");
    }

    // 한 번만 알린다.
    CHECK(scene.Changes() == 0 && scene.graph->StateWarnings().IsEmpty());
}

// 0이면 요청을 받지 않고, 알리지도 않는다.
TEST(AnimationGraphMachineRequests_NoCapacity) {
    RequestScene scene;
    scene.AddPair();
    REQUIRE(scene.Begin(0));
    scene.Request("Go");
    CHECK(scene.Changes() == 0 && scene.graph->StateWarnings().IsEmpty());
}

// 갱신하지 않는 동안 유지 시간이 끝난 요청은 자리를 차지하지 않고, Ignore도 그것을 보지 않는다.
TEST(AnimationGraphMachineRequests_ExpiredMakesRoom) {
    for (const Overwrite overwrite : {Overwrite::Append, Overwrite::Ignore, Overwrite::Overwrite}) {
        RequestScene scene;
        scene.AddPair();
        REQUIRE(scene.Begin(1));
        scene.Request("Go", Queue::Shared, Overwrite::Append, 0.25f);
        scene.worldSeconds += 0.25;
        scene.Request("Go", Queue::Shared, overwrite, 0.5f);
        CHECK(scene.Changes() == 1 && scene.graph->StateWarnings().IsEmpty());
    }
}

// 가장 새것이 먼저 끝나도 그 앞에 남은 것을 본다.
TEST(AnimationGraphMachineRequests_ExpiredNewestHidesNothing) {
    struct Case {
        Overwrite overwrite;
        usize changes;
    };
    const Case cases[] = {
        {Overwrite::Append, 2}, {Overwrite::Ignore, 1}, {Overwrite::Overwrite, 1}};
    for (const Case& entry : cases) {
        RequestScene scene;
        scene.AddPair();
        REQUIRE(scene.Begin());
        scene.Request("Go");
        scene.Request("Go", Queue::Shared, Overwrite::Append, 0.25f);
        scene.worldSeconds += 0.25;
        scene.Request("Go", Queue::Shared, entry.overwrite);
        CHECK(scene.Changes() == entry.changes);
        CHECK(scene.Changes() == 0);
    }
}

// 유지 시간은 월드의 시간으로 잰다. 재생이 빠르거나 느려도 같다.
TEST(AnimationGraphMachineRequests_LifetimeIgnoresThePlaybackSpeed) {
    for (const double speed : {0.0, 0.25, 1.0, 4.0}) {
        for (const bool expires : {false, true}) {
            RequestScene scene;
            scene.AddPair();
            REQUIRE(scene.Begin());
            scene.Request("Go", Queue::Shared, Overwrite::Append, 0.5f);
            // 갱신이 다루지 않는 시간이 0.25초나 0.5초 흘렀다.
            scene.worldSeconds += expires ? 0.5 : 0.25;
            AnimationGraphStep step = scene.NextStep(Frame);
            step.deltaSeconds = Frame * speed;
            REQUIRE(scene.Update(step));
            CHECK(scene.IsIn(expires ? "A" : "B"));
        }
    }
}

TEST(AnimationGraphMachineRequests_ClearAndReset) {
    RequestScene scene;
    const uint32 a = scene.Hold("A", 0.0f);
    const uint32 b = scene.Hold("B", 8.0f);
    const uint32 c = scene.Hold("C", 16.0f);
    (void)scene.Then(a, b, scene.When("Go"));
    (void)scene.Then(a, c, scene.When("Leave"));
    REQUIRE(scene.Begin());
    scene.Request("Go");
    scene.Request("Leave");
    scene.Request("Go");
    scene.graph->ClearTransitionRequests(scene.N("Go"));
    CHECK(scene.Changes() == 1 && scene.IsIn("C"));

    scene.graph->Reset();
    CHECK(scene.Changes() == 1 && scene.IsIn("A"));
    scene.Request("Go");
    scene.Request("Leave");
    scene.graph->ClearTransitionRequests();
    CHECK(scene.Changes() == 0);
    scene.Request("Go");
    scene.graph->Reset();
    CHECK(scene.Changes() == 1 && scene.IsIn("A"));
}

// 처음 갱신하기 전에 온 요청도 그 갱신에서 쓴다.
TEST(AnimationGraphMachineRequests_BeforeTheFirstUpdate) {
    RequestScene scene;
    scene.AddPair();
    REQUIRE(scene.StartMachine());
    scene.Request("Go");
    CHECK(scene.Changes(0.0) == 2 && scene.IsIn("B"));
}

// 읽었어도 전이가 일어나지 않으면 쓰지 않는다.
TEST(AnimationGraphMachineRequests_OnlyTheTakenTransitionUses) {
    RequestScene scene;
    const AnimationValueRef never = scene.Switch("Never");
    const AnimationValueRef other = scene.Switch("Other");
    const uint32 a = scene.Hold("A", 0.0f);
    const uint32 b = scene.Hold("B", 8.0f);
    const uint32 c = scene.Hold("C", 16.0f);
    (void)scene.Then(a, b, scene.WhenAlso("Go", never));
    (void)scene.Then(a, c, other);
    (void)scene.Then(c, b, scene.When("Go"));
    (void)scene.Then(b, c, scene.When("Go"));
    REQUIRE(scene.Begin());
    scene.Request("Go");
    CHECK(scene.Changes() == 0);
    scene.On(other);
    CHECK(scene.Changes() == 2 && scene.Changed(0, "A", "C") && scene.Changed(1, "C", "B"));
    CHECK(scene.Changes() == 0);
}

// 조건은 입력을 모두 계산하므로 "또는"은 와 있는 것을 모두 쓴다.
TEST(AnimationGraphMachineRequests_EitherUsesBoth) {
    RequestScene scene;
    const uint32 a = scene.Hold("A", 0.0f);
    const uint32 b = scene.Hold("B", 8.0f);
    const uint32 c = scene.Hold("C", 16.0f);
    (void)scene.Then(a, b, scene.WhenEither("First", "Second"));
    (void)scene.Then(b, c, scene.When("Second"));
    REQUIRE(scene.Begin());
    scene.Request("First");
    scene.Request("Second");
    CHECK(scene.Changes() == 1 && scene.IsIn("B"));
    CHECK(scene.Changes() == 0);
}

// "아님"이 거짓으로 만든 요청은 남는다.
TEST(AnimationGraphMachineRequests_NotDoesNotUse) {
    RequestScene scene;
    const AnimationValueRef other = scene.Switch("Other");
    const uint32 a = scene.Hold("A", 0.0f);
    const uint32 b = scene.Hold("B", 8.0f);
    const uint32 c = scene.Hold("C", 16.0f);
    (void)scene.Then(a, b, scene.WhenNot("Stay"));
    (void)scene.Then(a, c, other);
    (void)scene.Then(c, a, scene.When("Stay"));
    MachineOptions options;
    REQUIRE(scene.StartMachine(a, options));
    scene.Request("Stay");
    CHECK(scene.Changes() == 1 && scene.IsIn("A"));
    CHECK(scene.Changes() == 0);
    scene.On(other);
    // C를 지나며 Stay를 쓰고, 돌아온 A에서 B로 간다.
    CHECK(scene.Changes() == 3 && scene.IsIn("B"));
}

// 분기점을 거친 전이는 지나온 조건이 읽은 것을 모두 쓴다.
TEST(AnimationGraphMachineRequests_JunctionUsesTheWholePath) {
    RequestScene scene;
    const uint32 a = scene.Hold("A", 0.0f);
    const uint32 b = scene.Hold("B", 8.0f);
    const uint32 c = scene.Hold("C", 16.0f);
    const uint32 split = scene.machine.Junction("Split", scene.When("Middle"));
    (void)scene.Then(a, split, scene.When("First"));
    (void)scene.Then(split, b, scene.When("Last"));
    for (const StringView name : {"First", "Middle", "Last"}) {
        (void)scene.Then(b, c, scene.When(name));
    }

    REQUIRE(scene.Begin());
    scene.Request("First");
    scene.Request("Middle");
    CHECK(scene.Changes() == 0);
    scene.Request("Last");
    CHECK(scene.Changes() == 1 && scene.IsIn("B"));
    CHECK(scene.Changes() == 0);
}

// 막혀서 돌아온 길에서 읽은 것은 쓰지 않는다.
TEST(AnimationGraphMachineRequests_BlockedPathDoesNotUse) {
    RequestScene scene;
    const AnimationValueRef open = scene.Switch("Open");
    const AnimationValueRef back = scene.Switch("Back");
    const uint32 a = scene.Hold("A", 0.0f);
    const uint32 b = scene.Hold("B", 8.0f);
    const uint32 c = scene.Hold("C", 16.0f);
    const uint32 split = scene.machine.Junction("Split", scene.always);
    (void)scene.Then(a, split, scene.When("Go"));
    (void)scene.Then(split, b, open);
    (void)scene.Then(a, c, scene.When("Go"));
    (void)scene.Then(c, a, back);
    REQUIRE(scene.Begin());
    scene.Request("Go", Queue::Unique);
    CHECK(scene.Changes() == 1 && scene.IsIn("C"));
    // A에서 C로 가는 전이만 썼다.
    scene.On(back);
    CHECK(scene.Changes() == 1 && scene.IsIn("A"));
    scene.On(open);
    CHECK(scene.Changes() == 1 && scene.IsIn("B"));
}

// 여러 상태가 함께 쓰는 별칭의 전이는 하나로 센다.
TEST(AnimationGraphMachineRequests_SharedTransitionCountsOnce) {
    RequestScene scene;
    const AnimationValueRef back = scene.Switch("Back");
    const uint32 a = scene.Hold("A", 0.0f);
    const uint32 b = scene.Hold("B", 8.0f);
    const uint32 c = scene.Hold("C", 16.0f);
    scene.machine.Share(b, scene.Then(a, c, scene.When("Go")));
    (void)scene.Then(c, b, back);
    REQUIRE(scene.Begin());
    scene.Request("Go", Queue::Unique);
    CHECK(scene.Changes() == 1 && scene.IsIn("C"));
    scene.On(back);
    CHECK(scene.Changes() == 1 && scene.IsIn("B"));
}

// 상태 기계마다 대기열이 따로 있다.
TEST(AnimationGraphMachineRequests_EveryMachineHasItsOwnQueue) {
    RequestScene scene;
    scene.AddPair();
    MachineBuilder second(scene.t);
    const uint32 waiting = second.State("Waiting");
    const uint32 gone = second.State("Gone");
    TransitionOptions cut;
    cut.seconds = 0.0f;
    (void)second.Go(waiting, gone, scene.When("Go"), cut);
    (void)scene.t.Pose(AnimationOutputNodeKey, {1});
    (void)scene.Blend(2, 5, scene.t.Constant(0.5f));
    (void)scene.AddMachine();
    MachineOptions options;
    options.name = "Other";
    const uint32 inputs[] = {6, 7};
    (void)second.Add(waiting, inputs, options);
    (void)scene.PlayClip(0);
    (void)scene.PlayClip(1);
    REQUIRE(scene.Start() && scene.Advance(Frame));
    scene.Request("Go");
    CHECK(scene.Changes() == 2 && scene.IsIn("B") && scene.IsIn("Gone", "Other"));
}

// 쓰지 않는 동안 온 요청은 처음 상태로 되돌리는 상태 기계에서 사라진다.
TEST(AnimationGraphMachineRequests_WhileNotRelevant) {
    for (const bool resets : {true, false}) {
        RequestScene scene;
        const AnimationValueRef weight = scene.Float("Weight", 1.0f);
        scene.AddPair();
        (void)scene.t.Pose(AnimationOutputNodeKey, {1});
        (void)scene.Blend(5, 2, weight);
        MachineOptions options;
        options.resetOnRelevant = resets;
        (void)scene.AddMachine(0, options);
        (void)scene.t.Pose(AnimationReferencePoseNodeKey, {});
        REQUIRE(scene.Start() && scene.Advance(Frame));
        scene.Set(weight, 0.0f);
        REQUIRE(scene.Advance(Frame));
        scene.Request("Go");
        REQUIRE(scene.Advance(Frame));
        scene.Set(weight, 1.0f);
        CHECK(scene.Changes() == 1 && scene.IsIn(resets ? "A" : "B"));
    }
}

// 바깥 상태 기계는 Away와 Inside이고, Inside에 A와 B를 요청으로 오가는 상태 기계가 있다.
struct NestedRequestScene : RequestScene {
    explicit NestedRequestScene(bool startsInside) noexcept : outer(t) {
        AddPair();
        const uint32 away = outer.State("Away");
        const uint32 inside = outer.State("Inside");
        TransitionOptions cut;
        cut.seconds = 0.0f;
        enters = Switch("Enters");
        (void)outer.Go(away, inside, enters, cut);
        (void)t.Pose(AnimationOutputNodeKey, {1});
        MachineOptions options;
        options.name = "Outer";
        const uint32 inputs[] = {5, 2};
        (void)outer.Add(startsInside ? inside : away, inputs, options);
        (void)AddMachine();
        (void)PlayClip(0);
        started = Start();
        CHECK(started);
    }

    MachineBuilder outer;
    AnimationValueRef enters;
    bool started = false;
};

// 처음 상태에 들어가며 안쪽을 되돌리지만, 첫 갱신 앞에 온 요청은 남는다.
TEST(AnimationGraphMachineRequests_NestedMachineOnTheFirstUpdate) {
    NestedRequestScene scene(true);
    REQUIRE(scene.started);
    scene.Request("Go");
    REQUIRE(scene.Advance(0.0));
    CHECK(scene.IsIn("Inside", "Outer") && scene.IsIn("B"));
    // 인스턴스를 되돌린 뒤도 첫 갱신이다. 되돌리기 앞의 요청은 버린다.
    scene.Request("Go");
    scene.graph->Reset();
    REQUIRE(scene.Advance(Frame));
    CHECK(scene.IsIn("A"));
    scene.graph->Reset();
    scene.Request("Go");
    REQUIRE(scene.Advance(Frame));
    CHECK(scene.IsIn("B"));
}

// 뒤에 상태에 들어가며 되돌린 안쪽 상태 기계는 그 앞에 온 요청을 버린다.
TEST(AnimationGraphMachineRequests_EnteringDropsTheInnerRequests) {
    NestedRequestScene scene(false);
    REQUIRE(scene.started && scene.Advance(Frame));
    scene.Request("Go");
    scene.On(scene.enters);
    REQUIRE(scene.Advance(Frame));
    CHECK(scene.IsIn("Inside", "Outer") && scene.IsIn("A"));
    scene.Request("Go");
    REQUIRE(scene.Advance(Frame));
    CHECK(scene.IsIn("B"));
}

// 상태 기계의 조건이 아니면 요청이 없다.
TEST(AnimationGraphMachineRequests_OutsideACondition) {
    PlayScene scene;
    const AnimationValueContext context;
    CHECK(!context.IsTransitionRequested(scene.N("Go")));
}

// 자리는 만들 때 모두 잡는다.
TEST(AnimationGraphMachineRequests_NeverAllocate) {
    constexpr uint32 WarmUpdates = 16;
    constexpr uint32 Updates = 64;
    RequestScene scene;
    scene.AddPair();
    REQUIRE(scene.Begin(4));
    NFailAllocator failing(scene.Memory());
    failing.DisableFailure();
    AnimationGraphInstance instance(failing);
    REQUIRE(instance.Initialize(scene.binding));
    const auto runs = [&](uint32 update) noexcept {
        AnimationTransitionRequestOptions options;
        options.lifetime = 0.5f;
        options.queue = update % 2 == 0 ? Queue::Shared : Queue::Unique;
        for (const Overwrite overwrite :
             {Overwrite::Append, Overwrite::Ignore, Overwrite::Overwrite}) {
            options.overwrite = overwrite;
            CHECK(instance.RequestTransition(scene.N("Go"), options, scene.worldSeconds));
        }

        return instance.Update(scene.NextStep(Frame)).IsOk();
    };
    for (uint32 update = 0; update < WarmUpdates; ++update) {
        REQUIRE(runs(update));
    }

    failing.FailFromAttempt(1);
    for (uint32 update = 0; update < Updates; ++update) {
        CHECK(runs(update));
    }

    CHECK(failing.Attempts() == 0);
    failing.DisableFailure();
}

} // namespace animation_graph_machine_request_tests
