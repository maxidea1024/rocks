#include "AnimationGraphMachineTestScene.h"

#include <AnimationGraph/AnimationProgramLimits.h>
#include <Base/InitializerList.h>

// 상태 기계의 전이 규칙이다(Docs/Design/AnimationGraph 6.2–6.5절, 16.9절). 섞는 모양이 고르므로
// 값을 손으로 계산한다.
namespace animation_graph_machine_tests {

using namespace animation_graph_play_test;

// A(x = 0)에서 B(x = 8)로 가고 돌아오는 기계다.
struct PairScene : MachineScene {
    explicit PairScene(const TransitionOptions& there = {}, const TransitionOptions& back = {},
                       const MachineOptions& options = {}) noexcept {
        toB = Switch("ToB");
        toA = Switch("ToA");
        const uint32 a = Hold("A", 0.0f);
        const uint32 b = Hold("B", 8.0f);
        (void)machine.Go(a, b, toB, there);
        (void)machine.Go(b, a, toA, back);
        started = StartMachine(0, options);
        CHECK(started);
    }

    void GoToB() noexcept {
        On(toB);
        Off(toA);
    }

    void GoToA() noexcept {
        Off(toB);
        On(toA);
    }

    AnimationValueRef toB;
    AnimationValueRef toA;
    bool started = false;
};

TransitionOptions Seconds(float seconds) noexcept {
    TransitionOptions options;
    options.seconds = seconds;
    return options;
}

// --- 들어가기와 섞기 ---

TEST(AnimationGraphMachine_StartsInTheEntry) {
    PairScene scene;
    REQUIRE(scene.started);
    // 갱신하기 전에는 상태가 없다.
    CHECK(scene.IsIn("") && scene.Weight("A") == 0.0f && scene.Seconds() == 0.0);
    CHECK(!scene.graph->CurrentState(scene.N("Other")));
    CHECK(!scene.graph->StateSeconds(scene.N("Other")));
    CHECK(!scene.graph->StateWeight(scene.N("Main"), scene.N("Other")));
    CHECK(!scene.graph->StateWeight(scene.N("Main"), Name()));

    CHECK(scene.Step(0.25) == 0.0f);
    CHECK(scene.IsIn("A") && scene.Weight("A") == 1.0f && scene.Weight("B") == 0.0f);
    CHECK(scene.Seconds() == 0.25);
    CHECK(scene.ChangeCount() == 1 && scene.Changed(0, "", "A"));
    CHECK(scene.Step(0.25) == 0.0f);
    CHECK(scene.Seconds() == 0.5 && scene.ChangeCount() == 0);
}

TEST(AnimationGraphMachine_BlendsToTheTarget) {
    PairScene scene;
    REQUIRE(scene.started);
    (void)scene.Step(0.25);
    scene.GoToB();
    CHECK(Near(scene.Step(0.25), 2.0f, PlayTolerance));
    CHECK(scene.IsIn("B") && scene.Changed(0, "A", "B") && scene.Seconds() == 0.25);
    CHECK(Near(scene.Weight("A"), 0.75f, PlayTolerance) &&
          Near(scene.Weight("B"), 0.25f, PlayTolerance));
    CHECK(Near(scene.Step(0.25), 4.0f, PlayTolerance));
    CHECK(Near(scene.Step(0.25), 6.0f, PlayTolerance));
    CHECK(scene.Step(0.25) == 8.0f);
    CHECK(scene.Weight("A") == 0.0f && scene.Weight("B") == 1.0f);
}

TEST(AnimationGraphMachine_NoBlendTimeFinishesAtOnce) {
    PairScene scene(Seconds(0.0f));
    REQUIRE(scene.started);
    (void)scene.Step(0.25);
    scene.GoToB();
    CHECK(scene.Step(0.25) == 8.0f && scene.Weight("A") == 0.0f);
}

TEST(AnimationGraphMachine_ZeroDeltaStartsTheBlend) {
    PairScene scene;
    REQUIRE(scene.started);
    (void)scene.Step(0.25);
    scene.GoToB();
    CHECK(scene.Step(0.0) == 0.0f);
    CHECK(scene.IsIn("B") && scene.Weight("A") == 1.0f && scene.Seconds() == 0.0);
    CHECK(Near(scene.Step(0.5), 4.0f, PlayTolerance));
}

// 섞는 모양은 전이가 정한다.
TEST(AnimationGraphMachine_UsesTheEasing) {
    TransitionOptions options;
    options.easing = BlendEasing::Hermite;
    PairScene scene(options);
    REQUIRE(scene.started);
    (void)scene.Step(0.25);
    scene.GoToB();
    // 3t² − 2t³이다.
    CHECK(Near(scene.Step(0.25), 8.0f * 0.15625f, PlayTolerance));
}

// 곡선이 늘 0.25를 주다가 시간이 다 되면 끝난다. 키가 없는 곡선은 인스턴스를 만들 때 거부한다.
TEST(AnimationGraphMachine_UsesTheCustomCurve) {
    for (const bool hasKeys : {true, false}) {
        MachineScene scene;
        TangentCurve curve(scene.Memory());
        REQUIRE(!hasKeys || (curve.TryAddKey(0.0f, 0.25f) && curve.TryAddKey(1.0f, 0.25f)));
        REQUIRE(scene.curves.TryPushBack(Move(curve)));
        const AnimationValueRef toB = scene.Switch("ToB");
        const uint32 a = scene.Hold("A", 0.0f);
        const uint32 b = scene.Hold("B", 8.0f);
        TransitionOptions options;
        options.easing = BlendEasing::Custom;
        options.curve = CurveGuid;
        (void)scene.machine.Go(a, b, toB, options);
        (void)scene.t.Pose(AnimationOutputNodeKey, {1});
        (void)scene.AddMachine();
        if (!hasKeys) {
            const auto binding = scene.Bind(scene.Memory());
            REQUIRE(binding);
            AnimationGraphInstance instance(scene.Memory());
            const auto made = instance.Initialize(binding.Value());
            CHECK(!made && made.Error() == ErrorCode::InvalidArgument);
            continue;
        }

        REQUIRE(scene.Start());
        (void)scene.Step(0.25);
        scene.On(toB);
        CHECK(Near(scene.Step(0.5), 2.0f, PlayTolerance));
        CHECK(Near(scene.Step(0.25), 2.0f, PlayTolerance));
        CHECK(scene.Step(0.25) == 8.0f);
    }
}

// --- 한 갱신의 전이 여럿 ---

// S0 → S1 → S2 → …이고 조건이 모두 go인 줄이다. x는 번호의 8배다.
struct ChainScene : MachineScene {
    static constexpr uint32 MaxStates = 11;

    explicit ChainScene(uint32 count, const TransitionOptions& transition = {},
                        const MachineOptions& options = {}) noexcept {
        go = Switch("Go");
        for (uint32 index = 0; index < count; ++index) {
            (void)Hold(StateNames[index], 8.0f * static_cast<float>(index));
        }

        for (uint32 index = 1; index < count; ++index) {
            (void)machine.Go(index - 1, index, go, transition);
        }

        started = StartMachine(0, options);
        CHECK(started);
    }

    static constexpr StringView StateNames[MaxStates] = {"S0", "S1", "S2", "S3", "S4", "S5",
                                                         "S6", "S7", "S8", "S9", "S10"};

    AnimationValueRef go;
    bool started = false;
};

TEST(AnimationGraphMachine_FollowsSeveralTransitionsInOneUpdate) {
    MachineOptions options;
    options.maxTransitions = 2;
    ChainScene scene(5, {}, options);
    REQUIRE(scene.started);
    (void)scene.Step(0.25);
    scene.On(scene.go);
    // 두 전이가 함께 0.25씩 섞인다: (0 → 8) → 16.
    CHECK(Near(scene.Step(0.25), 5.5f, PlayTolerance));
    CHECK(scene.ChangeCount() == 2 && scene.Changed(0, "S0", "S1") && scene.Changed(1, "S1", "S2"));
    CHECK(Near(scene.Weight("S0"), 0.5625f, PlayTolerance) &&
          Near(scene.Weight("S1"), 0.1875f, PlayTolerance) &&
          Near(scene.Weight("S2"), 0.25f, PlayTolerance));
    (void)scene.Step(0.25);
    CHECK(scene.IsIn("S4"));
}

TEST(AnimationGraphMachine_FirstUpdateSkipsTheBlend) {
    for (const bool skips : {true, false}) {
        MachineOptions options;
        options.skipFirstTransition = skips;
        ChainScene scene(3, {}, options);
        REQUIRE(scene.started);
        scene.On(scene.go);
        const float x = scene.Step(0.25);
        CHECK(Near(x, skips ? 16.0f : 5.5f, PlayTolerance));
        CHECK(scene.IsIn("S2") && scene.ChangeCount() == 3);
        CHECK(scene.Changed(0, "", "S0") && scene.Changed(1, "S0", "S1") &&
              scene.Changed(2, "S1", "S2"));
        CHECK((scene.Weight("S2") == 1.0f) == skips);
    }
}

// 우선순위는 컴파일러가 정한 순서다. 처음으로 맞는 전이를 고른다.
TEST(AnimationGraphMachine_TakesTheFirstReadyTransition) {
    MachineScene scene;
    const AnimationValueRef first = scene.Switch("First");
    const uint32 a = scene.Hold("A", 0.0f);
    const uint32 b = scene.Hold("B", 8.0f);
    const uint32 c = scene.Hold("C", 16.0f);
    (void)scene.machine.Go(a, b, first, Seconds(0.0f));
    (void)scene.machine.Go(a, c, scene.always, Seconds(0.0f));
    (void)scene.machine.Go(c, a, first, Seconds(0.0f));
    REQUIRE(scene.StartMachine());
    CHECK(scene.Step(0.25) == 16.0f);
    scene.On(first);
    // C에서 A로 돌아와 이번에는 앞의 전이를 고른다.
    CHECK(scene.Step(0.25) == 8.0f && scene.ChangeCount() == 2);
}

// 한 전이를 여러 상태가 함께 쓴다.
TEST(AnimationGraphMachine_SharedTransitions) {
    MachineScene scene;
    const AnimationValueRef next = scene.Switch("Next");
    const AnimationValueRef stop = scene.Switch("Stop");
    const uint32 a = scene.Hold("A", 0.0f);
    const uint32 b = scene.Hold("B", 8.0f);
    const uint32 end = scene.Hold("End", 16.0f);
    const uint32 toEnd = scene.machine.Go(a, end, stop, Seconds(0.0f));
    (void)scene.machine.Go(a, b, next, Seconds(0.0f));
    scene.machine.Share(b, toEnd);
    REQUIRE(scene.StartMachine());
    scene.On(next);
    CHECK(scene.Step(0.25) == 8.0f);
    scene.On(stop);
    CHECK(scene.Step(0.25) == 16.0f && scene.Changed(0, "B", "End"));
}

// --- 되돌아가기 ---

TEST(AnimationGraphMachine_ReturningUsesTheRemainingShare) {
    PairScene scene;
    REQUIRE(scene.started);
    (void)scene.Step(0.25);
    scene.GoToB();
    (void)scene.Step(0.25);
    // A의 가중이 0.75라 0.25초만 섞는다. 앞 전이는 이어서 0.375까지 간다.
    scene.GoToA();
    CHECK(Near(scene.Step(0.125), 1.5f, PlayTolerance));
    CHECK(Near(scene.Weight("A"), 0.8125f, PlayTolerance) &&
          Near(scene.Weight("B"), 0.1875f, PlayTolerance));
    CHECK(scene.Step(0.125) == 0.0f && scene.Weight("A") == 1.0f);
}

// Hermite는 남은 몫을 섞는 데 걸리는 시간을 근사식으로 구한다.
TEST(AnimationGraphMachine_ReturningWithHermite) {
    TransitionOptions options;
    options.easing = BlendEasing::Hermite;
    PairScene scene(options, options);
    REQUIRE(scene.started);
    (void)scene.Step(0.25);
    scene.GoToB();
    (void)scene.Step(0.25);
    // 남은 몫이 0.15625이므로 0.21667초다.
    scene.GoToA();
    (void)scene.Step(0.2109375);
    CHECK(scene.Weight("B") > 0.0f);
    CHECK(scene.Step(0.0078125) == 0.0f && scene.Weight("B") == 0.0f);
}

// 전이 셋이 쌓이고 같은 상태가 두 번 나온다. 커브도 같은 비율로 섞는다.
TEST(AnimationGraphMachine_StacksTransitions) {
    MachineScene scene;
    const AnimationValueRef toB = scene.Switch("ToB");
    const AnimationValueRef toA = scene.Switch("ToA");
    const uint32 a = scene.Hold("A", 0.0f);
    const uint32 b = scene.Hold("B", 8.0f);
    REQUIRE(scene.clips.AddCurve(0, "Smile", 1.0f, 1.0f) &&
            scene.clips.AddCurve(1, "Smile", 3.0f, 3.0f));
    (void)scene.machine.Go(a, b, toB);
    (void)scene.machine.Go(b, a, toA);
    REQUIRE(scene.StartMachine());
    const auto matches = [&](float x) noexcept {
        const float weight = x / 8.0f;
        return Near(scene.X(), x, PlayTolerance) &&
               Near(scene.Weight("B"), weight, PlayTolerance) &&
               Near(scene.Weight("A"), 1.0f - weight, PlayTolerance) &&
               Near(scene.poseChannels.curves.Get(scene.N("Smile")), 1.0f + 2.0f * weight,
                    PlayTolerance);
    };
    (void)scene.Step(0.25);
    scene.On(toB);
    (void)scene.Step(0.5);
    CHECK(matches(4.0f));
    // A의 남은 몫은 0.5다: 0.625까지 간 앞 전이 위에 0.25를 섞는다.
    scene.Off(toB);
    scene.On(toA);
    (void)scene.Step(0.125);
    CHECK(matches(3.75f));
    // B의 남은 몫은 0.53125다: (0.75, 0.5) 위에 0.125 / 0.53125 = 4 / 17을 섞는다.
    scene.Off(toA);
    scene.On(toB);
    (void)scene.Step(0.125);
    CHECK(matches(71.0f / 17.0f));
}

// 어떤 순서로 전이해도 pose는 상태를 가중대로 더한 것이고 가중의 합은 1이다.
TEST(AnimationGraphMachine_RandomTransitionsMatchTheWeights) {
    constexpr uint32 States = 4;
    constexpr uint32 Updates = 400;
    constexpr StringView Names[States] = {"A", "B", "C", "D"};
    constexpr float Places[States] = {0.0f, 8.0f, -4.0f, 24.0f};
    MachineScene scene;
    AnimationValueRef enabled[States][States];
    constexpr StringView Parameters[States * States] = {"P0",  "P1",  "P2",  "P3", "P4",  "P5",
                                                        "P6",  "P7",  "P8",  "P9", "P10", "P11",
                                                        "P12", "P13", "P14", "P15"};
    for (uint32 state = 0; state < States; ++state) {
        StateOptions options;
        options.alwaysReset = state % 2 == 0;
        (void)scene.Hold(Names[state], Places[state], options);
    }

    RandomStream random(7);
    for (uint32 from = 0; from < States; ++from) {
        for (uint32 to = 0; to < States; ++to) {
            enabled[from][to] = scene.Switch(Parameters[from * States + to]);
            TransitionOptions options;
            options.seconds = 0.125f * static_cast<float>(random.NextUInt32Below(9));
            options.easing = random.NextBool() ? BlendEasing::Hermite : BlendEasing::Linear;
            options.allowSelf = random.NextBool();
            (void)scene.machine.Go(from, to, enabled[from][to], options);
        }
    }

    REQUIRE(scene.StartMachine());
    for (uint32 update = 0; update < Updates; ++update) {
        for (auto& row : enabled) {
            for (const AnimationValueRef parameter : row) {
                scene.Set(parameter, Slot::FromBool(random.NextUInt32Below(8) == 0));
            }
        }

        const float x = scene.Step(0.03125 * random.NextUInt32Below(5));
        float weights = 0.0f;
        float expected = 0.0f;
        for (uint32 state = 0; state < States; ++state) {
            const float weight = scene.Weight(Names[state]);
            CHECK(weight >= 0.0f);
            weights += weight;
            expected += weight * Places[state];
        }

        CHECK(Near(weights, 1.0f, PlayTolerance));
        CHECK(Near(x, expected, 10.0f * PlayTolerance));
    }
}

// --- 상태의 초기화 ---

// A(미끄러지는 클립)에서 B(x = 0)로 가다가 돌아온 x다.
float ReturnToSlider(bool alwaysReset) noexcept {
    MachineScene scene;
    const AnimationValueRef toB = scene.Switch("ToB");
    const AnimationValueRef toA = scene.Switch("ToA");
    StateOptions options;
    options.alwaysReset = alwaysReset;
    const uint32 a = scene.Slider("A", options);
    const uint32 b = scene.Hold("B", 0.0f);
    (void)scene.machine.Go(a, b, toB);
    (void)scene.machine.Go(b, a, toA);
    if (!Must(scene.StartMachine())) {
        return -1.0f;
    }

    CHECK(Near(scene.Step(0.25), 2.0f, PlayTolerance));
    scene.On(toB);
    CHECK(Near(scene.Step(0.25), 3.0f, PlayTolerance));
    scene.Off(toB);
    scene.On(toA);
    return scene.Step(0.125);
}

// 가중이 남은 상태는 이어서 재생하고, alwaysResetOnEntry면 처음부터 재생한다.
TEST(AnimationGraphMachine_ReturningContinuesUnlessAlwaysReset) {
    CHECK(Near(ReturnToSlider(false), 0.8125f * 5.0f, PlayTolerance));
    CHECK(Near(ReturnToSlider(true), 0.8125f * 1.0f, PlayTolerance));
}

// 다 사라진 상태는 늘 처음부터 재생한다.
TEST(AnimationGraphMachine_FadedStatesRestart) {
    MachineScene scene;
    const AnimationValueRef away = scene.Switch("Away");
    const AnimationValueRef back = scene.Switch("Back");
    const uint32 a = scene.Slider("A");
    const uint32 b = scene.Hold("B", 0.0f);
    (void)scene.machine.Go(a, b, away, Seconds(0.0f));
    (void)scene.machine.Go(b, a, back, Seconds(0.0f));
    REQUIRE(scene.StartMachine());
    CHECK(Near(scene.Step(0.5), 4.0f, PlayTolerance));
    scene.On(away);
    CHECK(scene.Step(0.25) == 0.0f);
    scene.Off(away);
    scene.On(back);
    CHECK(Near(scene.Step(0.125), 1.0f, PlayTolerance));
}

TEST(AnimationGraphMachine_SelfTransitions) {
    const auto play = [](bool allowSelf, bool alwaysReset, usize changes) noexcept {
        MachineScene scene;
        const AnimationValueRef again = scene.Switch("Again");
        StateOptions state;
        state.alwaysReset = alwaysReset;
        const uint32 a = scene.Slider("A", state);
        TransitionOptions options;
        options.allowSelf = allowSelf;
        (void)scene.machine.Go(a, a, again, options);
        MachineOptions once;
        once.maxTransitions = 1;
        if (!Must(scene.StartMachine(0, once))) {
            return -1.0f;
        }

        (void)scene.Step(0.25);
        scene.On(again);
        const float x = scene.Step(0.25);
        CHECK(scene.ChangeCount() == changes && scene.Weight("A") == 1.0f);
        CHECK(changes == 0 || scene.Changed(0, "A", "A"));
        CHECK(scene.Seconds() == (changes == 0 ? 0.5 : 0.25));
        return x;
    };
    CHECK(Near(play(false, true, 0), 4.0f, PlayTolerance));
    CHECK(Near(play(true, false, 1), 4.0f, PlayTolerance));
    CHECK(Near(play(true, true, 1), 2.0f, PlayTolerance));
}

// 쓰이지 않다가 다시 쓰이면 입구로 돌아간다.
TEST(AnimationGraphMachine_ResetsWhenRelevantAgain) {
    for (const bool resets : {true, false}) {
        MachineScene scene;
        const AnimationValueRef weight = scene.Float("Weight", 1.0f);
        const AnimationValueRef toB = scene.Switch("ToB");
        const uint32 a = scene.Hold("A", 0.0f);
        const uint32 b = scene.Hold("B", 8.0f);
        (void)scene.machine.Go(a, b, toB, Seconds(0.0f));
        (void)scene.t.Pose(AnimationOutputNodeKey, {1});
        (void)scene.Blend(2, 3, weight);
        (void)scene.t.Pose(AnimationReferencePoseNodeKey, {});
        MachineOptions options;
        options.resetOnRelevant = resets;
        (void)scene.AddMachine(0, options);
        REQUIRE(scene.Start());
        scene.On(toB);
        CHECK(scene.Step(0.25) == 8.0f && scene.IsIn("B"));
        scene.Off(toB);
        scene.Set(weight, 0.0f);
        CHECK(scene.Step(0.25) == 0.0f && scene.ChangeCount() == 0);
        scene.Set(weight, 1.0f);
        CHECK(scene.Step(0.25) == (resets ? 0.0f : 8.0f));
        CHECK(scene.IsIn(resets ? "A" : "B"));
        CHECK(scene.Seconds() == (resets ? 0.25 : 0.5));
        CHECK(scene.ChangeCount() == (resets ? 1u : 0u));
        CHECK(!resets || scene.Changed(0, "", "A"));
    }
}

// --- 분기점 ---

TEST(AnimationGraphMachine_JunctionsJoinTransitions) {
    MachineScene scene;
    const AnimationValueRef opens = scene.Switch("Opens");
    const AnimationValueRef leaves = scene.Switch("Leaves");
    const AnimationValueRef falls = scene.Switch("Falls");
    const uint32 a = scene.Hold("A", 0.0f);
    const uint32 b = scene.Hold("B", 8.0f);
    const uint32 c = scene.Hold("C", 16.0f);
    const uint32 junction = scene.machine.Junction("Junction", opens);
    (void)scene.machine.Go(a, junction, scene.always, Seconds(4.0f));
    (void)scene.machine.Go(a, c, falls);
    (void)scene.machine.Go(junction, b, leaves);
    REQUIRE(scene.StartMachine());
    // 분기점의 조건이나 나가는 전이가 막히면 지나가지 못한다.
    CHECK(scene.Step(0.25) == 0.0f && scene.IsIn("A"));
    scene.On(opens);
    CHECK(scene.Step(0.25) == 0.0f && scene.IsIn("A"));
    scene.Off(opens);
    scene.On(leaves);
    CHECK(scene.Step(0.25) == 0.0f && scene.IsIn("A"));
    // 섞는 시간은 마지막 전이의 것이고, 분기점은 기록에 없다.
    scene.On(opens);
    CHECK(Near(scene.Step(0.25), 2.0f, PlayTolerance));
    CHECK(scene.ChangeCount() == 1 && scene.Changed(0, "A", "B"));
    CHECK(!scene.graph->StateWeight(scene.N("Main"), scene.N("Junction")));
}

TEST(AnimationGraphMachine_BlockedJunctionFallsBack) {
    MachineScene scene;
    const AnimationValueRef never = ConstantBool(scene.t, false);
    const uint32 a = scene.Hold("A", 0.0f);
    const uint32 b = scene.Hold("B", 8.0f);
    const uint32 c = scene.Hold("C", 16.0f);
    const uint32 junction = scene.machine.Junction("Junction", scene.always);
    (void)scene.machine.Go(a, junction, scene.always, Seconds(0.0f));
    (void)scene.machine.Go(a, c, scene.always, Seconds(0.0f));
    (void)scene.machine.Go(junction, b, never, Seconds(0.0f));
    REQUIRE(scene.StartMachine());
    CHECK(scene.Step(0.25) == 16.0f && scene.IsIn("C"));
}

// 분기점이 서로를 가리켜도 한 번씩만 본다.
TEST(AnimationGraphMachine_JunctionCyclesEnd) {
    MachineScene scene;
    const AnimationValueRef leaves = scene.Switch("Leaves");
    const uint32 a = scene.Hold("A", 0.0f);
    const uint32 b = scene.Hold("B", 8.0f);
    const uint32 first = scene.machine.Junction("First", scene.always);
    const uint32 second = scene.machine.Junction("Second", scene.always);
    (void)scene.machine.Go(a, first, scene.always);
    (void)scene.machine.Go(first, first, scene.always);
    (void)scene.machine.Go(first, second, scene.always);
    (void)scene.machine.Go(second, first, scene.always);
    (void)scene.machine.Go(second, b, leaves, Seconds(0.0f));
    REQUIRE(scene.StartMachine());
    CHECK(scene.Step(0.25) == 0.0f && scene.IsIn("A"));
    scene.On(leaves);
    CHECK(scene.Step(0.25) == 8.0f && scene.IsIn("B"));
}

// 입구가 분기점이면 갈 곳이 생길 때까지 참조 pose를 내고 한 번만 경고한다.
TEST(AnimationGraphMachine_EntryJunctionWaits) {
    for (const bool skips : {true, false}) {
        MachineScene scene;
        const AnimationValueRef leaves = scene.Switch("Leaves");
        const uint32 entry = scene.machine.Junction("Entry", ConstantBool(scene.t, false));
        const uint32 a = scene.Hold("A", 8.0f);
        (void)scene.machine.Go(entry, a, leaves);
        MachineOptions options;
        options.skipFirstTransition = skips;
        REQUIRE(scene.StartMachine(entry, options));
        CHECK(scene.Step(0.25) == 0.0f && scene.pose.Local()[Child].translation.y == 10.0f);
        CHECK(scene.IsIn("") && scene.ChangeCount() == 0 && scene.Weight("A") == 0.0f);
        const Span<const AnimationStateWarning> warnings = scene.graph->StateWarnings();
        REQUIRE(warnings.Size() == 1);
        CHECK(warnings[0].kind == AnimationStateWarningKind::EntryBlocked &&
              warnings[0].machine == scene.N("Main"));
        (void)scene.Step(0.25);
        CHECK(scene.graph->StateWarnings().IsEmpty());
        // 분기점에는 pose가 없으므로 섞지 않는다.
        scene.On(leaves);
        CHECK(scene.Step(0.25) == 8.0f && scene.Weight("A") == 1.0f);
        CHECK(scene.ChangeCount() == 1 && scene.Changed(0, "", "A"));
    }
}

// --- 전이의 조건 밖의 규칙 ---

TEST(AnimationGraphMachine_MinTimeBeforeReentry) {
    TransitionOptions there;
    there.seconds = 0.0f;
    // 들어간 적이 없는 상태는 막지 않는다.
    there.minReentry = 100.0f;
    TransitionOptions back;
    back.seconds = 0.0f;
    back.minReentry = 0.5f;
    PairScene scene(there, back);
    REQUIRE(scene.started);
    // A에 0.25초에 들어간다.
    (void)scene.Step(0.25);
    scene.GoToB();
    CHECK(scene.Step(0.25) == 8.0f);
    scene.GoToA();
    CHECK(scene.Step(0.125) == 8.0f && scene.IsIn("B"));
    CHECK(scene.Step(0.125) == 0.0f && scene.IsIn("A"));
}

// 상태 기계 안의 상태 기계다. 바깥이 떠나는 중이면 안쪽은 비활성이다.
TEST(AnimationGraphMachine_OnlyWhenActive) {
    for (const bool onlyWhenActive : {true, false}) {
        MachineScene scene;
        const AnimationValueRef go = scene.Switch("Go");
        MachineBuilder outer(scene.t);
        const uint32 first = outer.State("Inner");
        const uint32 second = outer.State("Other");
        (void)outer.Go(first, second, go);
        TransitionOptions options = Seconds(0.0f);
        options.onlyWhenActive = onlyWhenActive;
        const uint32 a = scene.Hold("A", 0.0f);
        const uint32 b = scene.Hold("B", 8.0f);
        (void)scene.machine.Go(a, b, go, options);
        REQUIRE(scene.AddHold(16.0f));
        (void)scene.t.Pose(AnimationOutputNodeKey, {1});
        MachineOptions outerOptions;
        outerOptions.name = "Outer";
        const uint32 inputs[] = {2, 5};
        (void)outer.Add(first, inputs, outerOptions);
        (void)scene.AddMachine();
        (void)scene.PlayClip(2);
        REQUIRE(scene.Start());
        CHECK(scene.Step(0.25) == 0.0f && scene.IsIn("Inner", "Outer") && scene.IsIn("A"));
        scene.On(go);
        // 바깥은 0.25를 섞었다. 안쪽은 비활성이어도 갱신한다.
        CHECK(Near(scene.Step(0.25), onlyWhenActive ? 4.0f : 10.0f, PlayTolerance));
        CHECK(scene.IsIn("Other", "Outer") && scene.IsIn(onlyWhenActive ? "A" : "B"));
        CHECK(scene.Seconds() == (onlyWhenActive ? 0.5 : 0.25));
    }
}

// 진행 중인 전이가 상한을 넘으면 가장 오래된 것을 끝내고 한 번만 경고한다.
TEST(AnimationGraphMachine_TooManyTransitions) {
    MachineOptions options;
    options.maxTransitions = 1;
    ChainScene scene(ChainScene::MaxStates, Seconds(16.0f), options);
    REQUIRE(scene.started);
    (void)scene.Step(0.0625);
    scene.On(scene.go);
    for (uint32 update = 1; update < ChainScene::MaxStates; ++update) {
        const float x = scene.Step(0.0625);
        CHECK(scene.IsIn(ChainScene::StateNames[update]));
        const bool overflows = update == AnimationMaxActiveTransitions + 1;
        CHECK(scene.graph->StateWarnings().Size() == (overflows ? 1u : 0u));
        CHECK(!overflows || scene.graph->StateWarnings()[0].kind ==
                                AnimationStateWarningKind::TooManyTransitions);
        float weights = 0.0f;
        float expected = 0.0f;
        for (uint32 state = 0; state < ChainScene::MaxStates; ++state) {
            const float weight = scene.Weight(ChainScene::StateNames[state]);
            weights += weight;
            expected += weight * 8.0f * static_cast<float>(state);
        }

        CHECK(Near(weights, 1.0f, PlayTolerance) && Near(x, expected, 10.0f * PlayTolerance));
        // 끝낸 전이의 출발 상태는 사라진다.
        CHECK((scene.Weight("S0") == 0.0f) == (update > AnimationMaxActiveTransitions));
    }
}

// 처음 상태로 되돌리면 다시 입구에서 시작한다.
TEST(AnimationGraphMachine_InstanceReset) {
    PairScene scene;
    REQUIRE(scene.started);
    (void)scene.Step(0.25);
    scene.GoToB();
    (void)scene.Step(0.25);
    scene.graph->Reset();
    CHECK(scene.IsIn("") && scene.Weight("B") == 0.0f && scene.Seconds() == 0.0);
    CHECK(scene.ChangeCount() == 0);
    scene.Off(scene.toB);
    CHECK(scene.Step(0.25) == 0.0f && scene.IsIn("A") && scene.Weight("A") == 1.0f);
}

// 다시 들어간 상태 안의 상태 기계도 입구로 돌아간다. 바깥이 되돌리므로 resetOnRelevant와 상관없다.
TEST(AnimationGraphMachine_NestedMachineRestartsWithItsState) {
    for (const bool resets : {true, false}) {
        MachineScene scene;
        const AnimationValueRef toB = scene.Switch("ToB");
        const AnimationValueRef leaves = scene.Switch("Leaves");
        const AnimationValueRef returns = scene.Switch("Returns");
        MachineBuilder outer(scene.t);
        const uint32 first = outer.State("Inner");
        const uint32 second = outer.State("Other");
        (void)outer.Go(first, second, leaves, Seconds(0.0f));
        (void)outer.Go(second, first, returns, Seconds(0.0f));
        const uint32 a = scene.Hold("A", 0.0f);
        const uint32 b = scene.Hold("B", 8.0f);
        (void)scene.machine.Go(a, b, toB, Seconds(0.0f));
        REQUIRE(scene.AddHold(16.0f));
        (void)scene.t.Pose(AnimationOutputNodeKey, {1});
        MachineOptions outerOptions;
        outerOptions.name = "Outer";
        const uint32 inputs[] = {2, 5};
        (void)outer.Add(first, inputs, outerOptions);
        MachineOptions options;
        options.resetOnRelevant = resets;
        (void)scene.AddMachine(0, options);
        (void)scene.PlayClip(2);
        REQUIRE(scene.Start());
        scene.On(toB);
        CHECK(scene.Step(0.25) == 8.0f && scene.IsIn("B"));
        scene.Off(toB);
        scene.On(leaves);
        CHECK(scene.Step(0.25) == 16.0f && scene.IsIn("Other", "Outer"));
        scene.Off(leaves);
        scene.On(returns);
        CHECK(scene.Step(0.25) == 0.0f && scene.IsIn("Inner", "Outer") && scene.IsIn("A"));
        CHECK(scene.ChangeCount() == 2 && scene.Changed(1, "", "A"));
    }
}

// 인스턴스를 되돌려도 같은 경고를 다시 내지 않는다.
TEST(AnimationGraphMachine_ResetKeepsTheWarnings) {
    MachineScene scene;
    const uint32 entry = scene.machine.Junction("Entry", scene.always);
    const uint32 a = scene.Hold("A", 8.0f);
    (void)scene.machine.Go(entry, a, ConstantBool(scene.t, false));
    REQUIRE(scene.StartMachine(entry));
    (void)scene.Step(0.25);
    CHECK(scene.graph->StateWarnings().Size() == 1);
    scene.graph->Reset();
    CHECK(scene.graph->StateWarnings().IsEmpty());
    (void)scene.Step(0.25);
    CHECK(scene.graph->StateWarnings().IsEmpty());
}

// --- 섞기의 나머지 ---

// 상태가 모두 가산이면 상태 기계도 가산이고, 갈 곳이 없는 분기점은 움직임이 없다.
TEST(AnimationGraphMachine_AdditiveStates) {
    MachineScene scene;
    const AnimationValueRef leaves = scene.Switch("Leaves");
    const AnimationValueRef toB = scene.Switch("ToB");
    REQUIRE(scene.AddHold(1.0f) && scene.AddHold(5.0f) && scene.AddHold(9.0f));
    const uint32 entry = scene.machine.Junction("Entry", scene.always);
    const uint32 a = scene.machine.State("A");
    const uint32 b = scene.machine.State("B");
    (void)scene.machine.Go(entry, a, leaves);
    (void)scene.machine.Go(a, b, toB);
    (void)scene.t.Pose(AnimationOutputNodeKey, {1});
    (void)scene.t.Pose(AnimationApplyAdditiveNodeKey, {2, 3}, {scene.t.Constant(1.0f)});
    (void)scene.PlayClip(0);
    const uint32 inputs[] = {4, 7};
    (void)scene.machine.Add(entry, inputs, {}, AnimationPoseSpace::LocalAdditive);
    for (const uint32 clip : {1u, 2u}) {
        const uint32 next = static_cast<uint32>(scene.t.tables.poses.Size()) + 1;
        (void)scene.t.Pose(AnimationMakeAdditiveNodeKey, {next, next + 1}, {}, {},
                           AnimationPoseSpace::LocalAdditive);
        (void)scene.PlayClip(0);
        (void)scene.PlayClip(clip);
    }

    REQUIRE(scene.Start());
    CHECK(Near(scene.Step(0.25), 1.0f, PlayTolerance));
    scene.On(leaves);
    CHECK(Near(scene.Step(0.25), 5.0f, PlayTolerance));
    scene.On(toB);
    CHECK(Near(scene.Step(0.25), 6.0f, PlayTolerance));
}

} // namespace animation_graph_machine_tests
