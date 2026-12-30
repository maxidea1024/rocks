#include "AnimationGraphMachineTestScene.h"

#include <AnimationGraph/AnimationInertialRequest.h>
#include <AnimationGraph/AnimationValueContext.h>
#include <AnimationGraph/Nodes/AnimationInertializeNodeProperties.generated.h>
#include <AnimationGraph/Nodes/AnimationInertializeNodeProperties.h>
#include <AnimationGraph/Nodes/AnimationSelectBlend.generated.h>
#include <AnimationGraph/Nodes/AnimationSelectBlend.h>
#include <AnimationGraph/Nodes/AnimationSelectByBoolProperties.generated.h>
#include <AnimationGraph/Nodes/AnimationSelectByBoolProperties.h>
#include <AnimationGraph/Nodes/AnimationStateSecondsProperties.generated.h>
#include <AnimationGraph/Nodes/AnimationStateSecondsProperties.h>
#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>

// 전이 그래프로 두 상태를 섞는 재생이다(Docs/Design/AnimationGraph 17.6절). 섞는 모양이 고르므로
// 값을 손으로 계산한다.
namespace animation_graph_transition_graph_tests {

using namespace animation_graph_play_test;

// A(x = 0)에서 B(x = 8)로 가고 돌아오는 기계다. 가는 전이에는 전이 그래프가 있고, 돌아오는 전이는
// 고르게 섞는다. 그래프를 더하고 Start를 부른다.
struct PairScene : MachineScene {
    explicit PairScene(const TransitionOptions& there = WithGraph(),
                       const TransitionOptions& back = {}) noexcept {
        toB = Switch("ToB");
        toA = Switch("ToA");
        const uint32 a = Hold("A", 0.0f);
        const uint32 b = Hold("B", 8.0f);
        goThere = machine.Go(a, b, toB, there);
        goBack = machine.Go(b, a, toA, back);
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
    uint32 goThere = 0;
    uint32 goBack = 0;
};

// --- 두 pose를 섞기 ---

constexpr uint32 MaxChainLinks = 10;
constexpr StringView ChainNames[MaxChainLinks + 1] = {"S0", "S1", "S2", "S3", "S4", "S5",
                                                      "S6", "S7", "S8", "S9", "S10"};
constexpr float ChainPlaces[MaxChainLinks + 1] = {0.0f, 8.0f,  -4.0f, 16.0f, 2.0f, -8.0f,
                                                  4.0f, 12.0f, -2.0f, 6.0f,  1.0f};

// 전이 links개로 차례로 이어진 상태들이다. customs의 bit마다 그 전이가 전이 그래프로 섞는다.
struct ChainScene : MachineScene {
    ChainScene(uint32 links, uint32 customs) noexcept : linkCount(links) {
        for (uint32 state = 0; state <= links; ++state) {
            const float place = ChainPlaces[state];
            (void)Hold(ChainNames[state], place);
            CHECK(clips.AddCurve(LastClip(), "Smile", place, place));
        }

        constexpr StringView Switches[MaxChainLinks] = {"Go0", "Go1", "Go2", "Go3", "Go4",
                                                        "Go5", "Go6", "Go7", "Go8", "Go9"};
        for (uint32 link = 0; link < links; ++link) {
            go[link] = Switch(Switches[link]);
            TransitionOptions options = WithGraph(1.0f, BlendEasing::Hermite);
            if (!IsCustom(customs, link)) {
                options.mode = AnimationTransitionMode::Standard;
            }

            (void)machine.Go(link, link + 1, go[link], options);
        }

        AddStates();
        for (uint32 link = 0; link < links; ++link) {
            if (IsCustom(customs, link)) {
                Crossfade(link);
            }
        }

        started = Start();
        CHECK(started);
    }

    static bool IsCustom(uint32 customs, uint32 link) noexcept {
        return (customs >> link & 1u) != 0;
    }

    // delta마다 갱신하며 갱신 둘에 하나씩 전이를 시작한다. 끝까지 expected와 같은지다.
    void MatchesWhileStacking(ChainScene& expected, double delta, uint32 updates) noexcept {
        REQUIRE(expected.started && started);
        for (uint32 update = 0; update < updates; ++update) {
            if (update % 2 == 1 && update / 2 < linkCount) {
                expected.On(expected.go[update / 2]);
                On(go[update / 2]);
            }

            const float x = expected.Step(delta);
            CHECK(Near(Step(delta), x, PlayTolerance));
            CHECK(Near(poseChannels.curves.Get(N("Smile")), x, PlayTolerance));
            for (uint32 state = 0; state <= linkCount; ++state) {
                const StringView name = ChainNames[state];
                CHECK(Near(Weight(name), expected.Weight(name), PlayTolerance));
            }

            // 다시 평가해도 같다.
            CHECK(Evaluate() && BuffersAreFree());
            CHECK(Near(X(), x, PlayTolerance));
        }

        CHECK(IsIn(ChainNames[linkCount]) && Weight(ChainNames[linkCount]) == 1.0f);
    }

    AnimationValueRef go[MaxChainLinks];
    uint32 linkCount = 0;
    bool started = false;
};

// 두 상태를 TransitionAlpha로 섞는 그래프는 Standard와 같다. 쌓인 전이에서 둘이 섞여 있어도 같다.
TEST(AnimationGraphMachineTransition_CrossfadeMatchesStandard) {
    constexpr uint32 Links = 4;
    for (uint32 customs = 1; customs < 1u << Links; ++customs) {
        ChainScene expected(Links, 0);
        ChainScene scene(Links, customs);
        // 섞는 시간은 1초다. 넷이 모두 쌓인다.
        scene.MatchesWhileStacking(expected, 0.125, 20);
    }
}

// 진행 중인 전이가 상한(8)을 넘어 오래된 것을 버려도 같다. 버린 뒤에는 뒤의 전이가 첫째가 된다.
TEST(AnimationGraphMachineTransition_FullStackMatchesStandard) {
    for (const uint32 customs : {0x3ffu, 0x155u, 0x2aau, 0x001u, 0x004u, 0x200u}) {
        ChainScene expected(MaxChainLinks, 0);
        ChainScene scene(MaxChainLinks, customs);
        scene.MatchesWhileStacking(expected, 1.0 / 32.0, 56);
    }
}

// 그래프가 두 상태를 읽지 않으면 그 클립만 보인다. 끝나면 새 상태를 처음부터 재생한다.
TEST(AnimationGraphMachineTransition_PlaysItsOwnClip) {
    MachineScene scene;
    const AnimationValueRef toB = scene.Switch("ToB");
    const uint32 a = scene.Hold("A", 32.0f);
    const uint32 b = scene.Slider("B");
    const uint32 go = scene.machine.Go(a, b, toB, WithGraph(0.5f));
    REQUIRE(scene.AddSlide(16.0f, 24.0f));
    const uint32 clip = scene.LastClip();
    scene.AddStates();
    scene.ShowClip(go, clip);
    REQUIRE(scene.Start());
    CHECK(scene.Step(0.25) == 32.0f);
    scene.On(toB);
    CHECK(Near(scene.Step(0.125), 17.0f, PlayTolerance));
    CHECK(Near(scene.Weight("B"), 0.25f, PlayTolerance));
    CHECK(Near(scene.Step(0.25), 19.0f, PlayTolerance));
    // 섞기가 끝난 갱신에 B의 첫 0.25초를 재생한다.
    CHECK(Near(scene.Step(0.25), 2.0f, PlayTolerance) && scene.Weight("B") == 1.0f);
}

// 분기점을 지나온 전이는 마지막 전이의 그래프로 섞는다. 분기점으로 가는 전이에는 그래프가 없다.
TEST(AnimationGraphMachineTransition_ThroughAJunction) {
    MachineScene scene;
    const AnimationValueRef leaves = scene.Switch("Leaves");
    const uint32 a = scene.Hold("A", 0.0f);
    const uint32 split = scene.machine.Junction("Split", scene.always);
    const uint32 b = scene.Hold("B", 8.0f);
    (void)scene.machine.Go(a, split, leaves, WithGraph());
    const uint32 last = scene.machine.Go(split, b, scene.always, WithGraph());
    scene.AddStates();
    scene.Crossfade(last);
    REQUIRE(scene.Start());
    CHECK(scene.Step(0.25) == 0.0f);
    scene.On(leaves);
    CHECK(Near(scene.Step(0.25), 2.0f, PlayTolerance) && scene.IsIn("B"));
}

TEST(AnimationGraphMachineTransition_NoBlendTimeFinishesAtOnce) {
    PairScene scene(WithGraph(0.0f));
    scene.AddStates();
    scene.ShowOnly(scene.goThere, AnimationTransitionSourceNodeKey);
    REQUIRE(scene.Start());
    CHECK(scene.Step(0.25) == 0.0f);
    scene.GoToB();
    CHECK(scene.Step(0.25) == 8.0f);
}

// A(x = 0)에서 B(1초에 0에서 8)로 1초에 섞어 가고, B는 전이 그래프로 자기 자신에게 간다. 한 갱신에
// 한 번만 바뀐다. 상태의 가중이 1이면 섞는 시간이 0이므로 가는 도중에 다시 간다.
struct AgainScene : MachineScene {
    explicit AgainScene(const StateOptions& state = {}) noexcept {
        toB = Switch("ToB");
        again = Switch("Again");
        const uint32 a = Hold("A", 0.0f);
        const uint32 b = Slider("B", state);
        (void)machine.Go(a, b, toB);
        TransitionOptions options = WithGraph(2.0f);
        options.allowSelf = true;
        go = machine.Go(b, b, again, options);
        MachineOptions once;
        once.maxTransitions = 1;
        AddStates(0, once);
    }

    // B로 1/4만큼 간다.
    void GoPartWay() noexcept {
        CHECK(Step(0.25) == 0.0f);
        On(toB);
        CHECK(Near(Step(0.25), 0.5f, PlayTolerance));
    }

    // seconds만큼 갱신하는 동안 자기 자신으로 가는 전이를 시작한다.
    float GoAgain(double seconds) noexcept {
        On(again);
        const float x = Step(seconds);
        Off(again);
        return x;
    }

    AnimationValueRef toB;
    AnimationValueRef again;
    uint32 go = 0;
};

// 상태가 자기 자신으로 가면 두 pose가 한 상태의 것이다.
TEST(AnimationGraphMachineTransition_SelfTransition) {
    AgainScene scene;
    scene.Crossfade(scene.go);
    REQUIRE(scene.Start());
    scene.GoPartWay();
    // 섞는 시간은 2초의 3/4이다. 앞의 결과 2와 B의 4를 1/6로 섞는다.
    CHECK(Near(scene.GoAgain(0.25), 2.0f + 2.0f / 6.0f, PlayTolerance));
    // 4.5와 6을 1/3로 섞는다.
    CHECK(Near(scene.Step(0.25), 5.0f, PlayTolerance) && scene.BuffersAreFree());
    // 앞의 전이가 끝나 출발과 목적이 모두 B다.
    CHECK(Near(scene.Step(0.25), 8.0f, PlayTolerance) && scene.BuffersAreFree());
    CHECK(scene.Weight("B") == 1.0f && scene.Weight("A") == 0.0f);
    // 가중이 1이면 섞지 않는다.
    CHECK(Near(scene.GoAgain(0.25), 2.0f, PlayTolerance) && scene.BuffersAreFree());
}

// 상태가 모두 가산이면 전이 그래프의 pose도 가산이다.
TEST(AnimationGraphMachineTransition_AdditiveStates) {
    constexpr auto Space = AnimationPoseSpace::LocalAdditive;
    MachineScene scene;
    const AnimationValueRef toB = scene.Switch("ToB");
    REQUIRE(scene.AddHold(1.0f) && scene.AddHold(5.0f) && scene.AddHold(9.0f));
    const uint32 a = scene.machine.State("A");
    const uint32 b = scene.machine.State("B");
    const uint32 go = scene.machine.Go(a, b, toB, WithGraph());
    (void)scene.t.Pose(AnimationOutputNodeKey, {1});
    (void)scene.t.Pose(AnimationApplyAdditiveNodeKey, {2, 3}, {scene.t.Constant(1.0f)});
    (void)scene.PlayClip(0);
    const uint32 inputs[] = {4, 7};
    (void)scene.machine.Add(a, inputs, {}, Space);
    for (const uint32 clip : {1u, 2u}) {
        const uint32 next = static_cast<uint32>(scene.t.tables.poses.Size()) + 1;
        (void)scene.t.Pose(AnimationMakeAdditiveNodeKey, {next, next + 1}, {}, {}, Space);
        (void)scene.PlayClip(0);
        (void)scene.PlayClip(clip);
    }

    scene.Crossfade(go, AnimationTransitionAlphaNodeKey, Space);
    REQUIRE(scene.Start());
    CHECK(Near(scene.Step(0.25), 5.0f, PlayTolerance));
    scene.On(toB);
    CHECK(Near(scene.Step(0.25), 6.0f, PlayTolerance));
}

// --- 갱신하는 상태와 이동 ---

// 그래프가 보이는 것이다.
enum class Shows : uint8 {
    Source,
    Target,
    Both,
    Clip
};

// 그래프가 읽는 상태만 갱신하고 이벤트를 낸다. 이동은 상태의 몫으로만 한다.
TEST(AnimationGraphMachineTransition_UpdatesTheStatesItReads) {
    struct Case {
        Shows shows;
        bool source;
        bool target;
        float motion;
    };

    // A는 2.5를 0.75만큼, B는 5를 0.25만큼 낸다.
    const Case cases[] = {
        {Shows::Source, true, false, 1.875f},
        {Shows::Target, false, true, 1.25f},
        {Shows::Both, true, true, 3.125f},
        {Shows::Clip, false, false, 0.0f},
    };
    for (const Case& each : cases) {
        MachineScene scene;
        const AnimationValueRef toB = scene.Switch("ToB");
        REQUIRE(scene.clips.AddMover(1, 1, 10.0f) && scene.clips.AddEvent(0, 0.375f) &&
                scene.clips.AddMover(1, 1, 20.0f) && scene.clips.AddEvent(1, 0.125f) &&
                scene.clips.AddMover(1, 1, 40.0f) && scene.clips.AddEvent(2, 0.125f));
        const uint32 a = scene.Play("A", 0);
        const uint32 b = scene.Play("B", 1);
        const uint32 go = scene.machine.Go(a, b, toB, WithGraph());
        scene.AddStates();
        switch (each.shows) {
        case Shows::Source:
            scene.ShowOnly(go, AnimationTransitionSourceNodeKey);
            break;
        case Shows::Target:
            scene.ShowOnly(go, AnimationTransitionTargetNodeKey);
            break;
        case Shows::Both:
            scene.Crossfade(go);
            break;
        case Shows::Clip:
            scene.ShowClip(go, 2);
            break;
        }

        REQUIRE(scene.Start());
        CHECK(scene.Step(0.25) == 0.0f);
        scene.On(toB);
        AnimationGraphEventStep events{scene.random};
        AnimationGraphStep step = scene.NextStep(0.25);
        step.events = &events;
        step.extractRootMotion = true;
        step.lockRoot = true;
        REQUIRE(scene.Update(step) && scene.Evaluate() && scene.BuffersAreFree());
        const auto sends = [&](uint32 clip) noexcept {
            uint32 count = 0;
            for (const QueuedClipEvent& event : scene.graph->Events()) {
                count += event.source == scene.data->clips[clip].data.Get() ? 1 : 0;
            }

            return count;
        };
        CHECK(sends(0) == (each.source ? 1u : 0u) && sends(1) == (each.target ? 1u : 0u));
        CHECK(sends(2) == (each.shows == Shows::Clip ? 1u : 0u));
        const Optional<Transform3f> motion = scene.graph->RootMotion();
        const float moved = motion ? motion->translation.x : 0.0f;
        CHECK(Near(moved, each.motion, 1.0e-3f));
    }
}

// 뒤에 쌓인 전이는 앞 전이가 읽지 않은 상태에서도 앞의 결과를 받는다.
TEST(AnimationGraphMachineTransition_StacksOnTheResult) {
    PairScene scene;
    REQUIRE(scene.AddHold(16.0f));
    const uint32 clip = scene.LastClip();
    scene.AddStates();
    scene.ShowClip(scene.goThere, clip);
    REQUIRE(scene.Start());
    CHECK(scene.Step(0.25) == 0.0f);
    scene.GoToB();
    CHECK(scene.Step(0.25) == 16.0f);
    scene.GoToA();
    // A의 남은 가중이 0.75라 0.25초에 돌아간다. 0.125초면 반이다.
    CHECK(Near(scene.Step(0.125), 8.0f, PlayTolerance));
}

// --- 전이 값 노드 ---

TEST(AnimationGraphMachineTransition_Values) {
    struct Case {
        StringView key;
        float expected;
    };

    // 0.5초 전이를 시작하고 0.125초가 지났다. Hermite(0.25)는 0.15625다.
    const Case cases[] = {
        {AnimationTransitionSecondsNodeKey, 0.125f},
        {AnimationTransitionDurationNodeKey, 0.5f},
        {AnimationTransitionFractionNodeKey, 0.25f},
        {AnimationTransitionAlphaNodeKey, 0.15625f},
    };
    for (const Case& each : cases) {
        PairScene scene(WithGraph(0.5f, BlendEasing::Hermite));
        scene.AddStates();
        scene.Crossfade(scene.goThere, each.key);
        REQUIRE(scene.Start());
        CHECK(scene.Step(0.25) == 0.0f);
        scene.GoToB();
        CHECK(Near(scene.Step(0.125), 8.0f * each.expected, PlayTolerance));
    }
}

// 섞는 시간은 남은 가중만큼 줄인 뒤의 것이다.
TEST(AnimationGraphMachineTransition_DurationIsTheShortenedOne) {
    PairScene scene({}, WithGraph());
    scene.AddStates();
    scene.Crossfade(scene.goBack, AnimationTransitionDurationNodeKey);
    REQUIRE(scene.Start());
    CHECK(scene.Step(0.25) == 0.0f);
    scene.GoToB();
    CHECK(Near(scene.Step(0.25), 2.0f, PlayTolerance));
    scene.GoToA();
    // 앞의 전이는 3까지 갔고, 돌아가는 시간은 0.25초다.
    CHECK(Near(scene.Step(0.125), 3.0f * 0.75f, PlayTolerance));
}

// 상태 값 노드의 상태 기계 이름을 비우면 이 전이의 상태 기계다.
TEST(AnimationGraphMachineTransition_StateValuesUseItsMachine) {
    PairScene scene;
    scene.AddStates();
    const uint32 command = scene.t.Command(AnimationStateSecondsNodeKey, {});
    scene.CommandProperties<AnimationStateSecondsProperties>(
        [](NodePropertyWriter& writer) noexcept { return writer.WriteText("machine", "").IsOk(); });
    scene.machine.SetGraph(scene.goThere, scene.AddCrossfade(command));
    REQUIRE(scene.Start());
    CHECK(scene.Step(0.5) == 0.0f);
    scene.GoToB();
    // B에 머문 시간이다.
    CHECK(Near(scene.Step(0.125), 1.0f, PlayTolerance));
    CHECK(Near(scene.Step(0.25), 3.0f, PlayTolerance));
}

// 진행 중인 전이가 없으면 다 끝난 것으로 본다.
TEST(AnimationGraphMachineTransition_ValuesWithoutATransition) {
    const AnimationValueContext context;
    CHECK(context.TransitionSeconds() == 0.0f && context.TransitionDuration() == 0.0f);
    CHECK(context.TransitionFraction() == 1.0f && context.TransitionAlpha() == 1.0f);
}

// --- 되풀이와 초기화 ---

// 같은 전이가 두 번 쌓이면 값 노드는 둘 모두에서 가장 새것을 읽는다.
TEST(AnimationGraphMachineTransition_RepeatedReadsTheNewest) {
    PairScene scene;
    scene.AddStates();
    scene.Crossfade(scene.goThere);
    REQUIRE(scene.Start());
    CHECK(scene.Step(0.25) == 0.0f);
    scene.GoToB();
    CHECK(Near(scene.Step(0.25), 2.0f, PlayTolerance));
    scene.GoToA();
    // 0.25초에 걸쳐 돌아가는 전이가 반 지났다. 앞의 전이는 3까지 갔다.
    CHECK(Near(scene.Step(0.125), 1.5f, PlayTolerance));
    scene.GoToB();
    // B의 남은 가중이 0.375의 반이라 섞는 시간은 0.8125초다. 돌아가는 전이는 3/4 지났다.
    const float alpha = 0.0625f / 0.8125f;
    const float before = 8.0f * alpha * 0.25f;
    CHECK(Near(scene.Step(0.0625), math::Lerp(before, 8.0f, alpha), PlayTolerance));
    CHECK(scene.BuffersAreFree());
}

// 같은 전이가 두 번 쌓이면 그래프를 두 번 평가한다. 바깥의 저장한 pose도 두 번 읽는다.
TEST(AnimationGraphMachineTransition_RepeatedReadsTheSavedPoseAgain) {
    PairScene scene;
    REQUIRE(scene.AddHold(16.0f));
    const uint32 clip = scene.LastClip();
    // 출력, 상태 기계, 두 상태 뒤에 그래프 셋과 저장 노드가 온다.
    constexpr uint32 Graph = 4;
    constexpr uint32 Save = Graph + 3;
    scene.AddStates();
    (void)scene.Blend(Graph + 1, Graph + 2, scene.t.Constant(0.5f));
    (void)scene.t.Pose(AnimationTransitionSourceNodeKey, {});
    (void)scene.UsePose(Save);
    CHECK(scene.SavePose(Save + 1) == Save);
    (void)scene.PlayClip(clip);
    scene.machine.SetGraph(scene.goThere, Graph, 3);
    REQUIRE(scene.Start());
    CHECK(scene.Step(0.25) == 0.0f);
    scene.GoToB();
    CHECK(Near(scene.Step(0.125), 8.0f, PlayTolerance));
    scene.GoToA();
    // 0.125초에 걸쳐 돌아가는 전이가 1/4 지났다.
    CHECK(Near(scene.Step(0.03125), 6.0f, PlayTolerance));
    scene.GoToB();
    // 첫 그래프 8, 3/4 돌아가 2, 다시 그래프로 (2 + 16) / 2다.
    CHECK(Near(scene.Step(0.0625), 9.0f, PlayTolerance));
}

// 전이가 시작할 때마다 그래프를 처음부터 재생한다.
TEST(AnimationGraphMachineTransition_RestartsTheGraph) {
    PairScene scene;
    REQUIRE(scene.AddSlide(0.0f, 8.0f));
    const uint32 clip = scene.LastClip();
    scene.AddStates();
    scene.ShowClip(scene.goThere, clip);
    REQUIRE(scene.Start());
    CHECK(scene.Step(0.25) == 0.0f);
    scene.GoToB();
    CHECK(Near(scene.Step(0.125), 1.0f, PlayTolerance));
    scene.GoToA();
    (void)scene.Step(0.03125);
    scene.GoToB();
    CHECK(Near(scene.Step(0.0625), 0.5f, PlayTolerance));
}

TEST(AnimationGraphMachineTransition_InstanceReset) {
    PairScene scene;
    scene.AddStates();
    scene.Crossfade(scene.goThere);
    REQUIRE(scene.Start());
    (void)scene.Step(0.25);
    scene.GoToB();
    CHECK(Near(scene.Step(0.5), 4.0f, PlayTolerance));
    scene.graph->Reset();
    scene.GoToA();
    CHECK(scene.Step(0.25) == 0.0f && scene.Weight("A") == 1.0f);
    scene.GoToB();
    CHECK(Near(scene.Step(0.25), 2.0f, PlayTolerance));
}

// --- 관성 ---

// condition이 참이면 a, 거짓이면 b로 1초의 관성을 부탁하며 바꾸는 고르기다.
void AddInertialSwitch(MachineScene& scene, AnimationValueRef condition, uint32 a,
                       uint32 b) noexcept {
    (void)scene.t.Pose(AnimationSelectByBoolNodeKey, {a, b},
                       {condition, scene.t.Constant(1.0f), scene.t.Constant(1.0f)});
    const Array<uint8> blend =
        scene.Record<AnimationSelectBlend>([](NodePropertyWriter& writer) noexcept {
            return writer.WriteEnum("transition", AnimationSelectTransition::Inertial).IsOk();
        });
    scene.Properties<AnimationSelectByBoolProperties>([&](NodePropertyWriter& writer) noexcept {
        return writer
            .WriteRecord("blend", GeneratedType<AnimationSelectBlend>::Schema(), blend.View())
            .IsOk();
    });
}

void AddInertialize(MachineScene& scene, uint32 source) noexcept {
    (void)scene.t.Pose(AnimationInertializeNodeKey, {source});
    scene.Properties<AnimationInertializeNodeProperties>(
        [](NodePropertyWriter&) noexcept { return true; });
}

// 그래프 안의 관성 노드는 그 안의 요청을 받는다.
TEST(AnimationGraphMachineTransition_InertiaInsideTheGraph) {
    MachineScene scene;
    const AnimationValueRef toB = scene.Switch("ToB");
    const AnimationValueRef enters = scene.Switch("Enters");
    const uint32 a = scene.Hold("A", 1.0f);
    const uint32 b = scene.Hold("B", 0.0f);
    const uint32 go = scene.machine.Go(a, b, toB, WithGraph(4.0f));
    scene.AddStates();
    const auto first = static_cast<uint32>(scene.t.tables.poses.Size());
    AddInertialize(scene, first + 1);
    AddInertialSwitch(scene, enters, first + 2, first + 3);
    (void)scene.t.Pose(AnimationTransitionTargetNodeKey, {});
    (void)scene.t.Pose(AnimationTransitionSourceNodeKey, {});
    scene.machine.SetGraph(go, first);
    REQUIRE(scene.Start() && !scene.data->program->UsesComponentInertia());
    CHECK(scene.Step(0.25) == 1.0f);
    scene.On(toB);
    CHECK(scene.Step(0.25) == 1.0f && scene.Step(0.25) == 1.0f);
    scene.On(enters);
    // 멈춰 있던 크기 1이 1초에 줄 때의 값이다.
    CHECK(Near(scene.Step(0.25), 0.896484375f, PlayTolerance));
    CHECK(Near(scene.Step(0.25), 0.5f, PlayTolerance));
    CHECK(scene.graph->InertialRequests().IsEmpty());
}

// 상태에서 나온 요청은 전이 그래프가 아니라 상태 기계의 바깥으로 간다.
TEST(AnimationGraphMachineTransition_StateRequestsGoOutside) {
    MachineScene scene;
    const AnimationValueRef toB = scene.Switch("ToB");
    const AnimationValueRef drops = scene.Switch("Drops");
    REQUIRE(scene.AddHold(1.0f) && scene.AddHold(0.0f));
    const uint32 a = scene.machine.State("A");
    const uint32 b = scene.machine.State("B");
    const uint32 go = scene.machine.Go(a, b, toB, WithGraph(4.0f));
    (void)scene.t.Pose(AnimationOutputNodeKey, {1});
    const uint32 inputs[] = {2, 5};
    (void)scene.machine.Add(a, inputs);
    AddInertialSwitch(scene, drops, 3, 4);
    (void)scene.PlayClip(1);
    (void)scene.PlayClip(0);
    (void)scene.PlayClip(0);
    AddInertialize(scene, 7);
    (void)scene.t.Pose(AnimationTransitionSourceNodeKey, {});
    scene.machine.SetGraph(go, 6);
    REQUIRE(scene.Start() && scene.data->program->UsesComponentInertia());
    CHECK(scene.Step(0.25) == 1.0f);
    scene.On(toB);
    CHECK(scene.Step(0.25) == 1.0f && scene.Step(0.25) == 1.0f);
    CHECK(scene.graph->InertialRequests().IsEmpty());
    scene.On(drops);
    CHECK(scene.Step(0.25) == 0.0f);
    const Span<const AnimationInertialRequest> requests = scene.graph->InertialRequests();
    CHECK(requests.Size() == 1 && requests[0].seconds == 1.0f);
}

// 같은 전이가 두 번 쌓여도 그래프 안의 관성은 한 번만 진행한다. 앞의 평가는 기록을 바꾸지 않는다.
TEST(AnimationGraphMachineTransition_RepeatedKeepsTheInertia) {
    constexpr uint32 Updates = 10;
    constexpr uint32 EntersAt = 2;
    // 돌아오는 전이가 시험하는 동안 끝나지 않는다.
    TransitionOptions slow;
    slow.seconds = 64.0f;
    float once[Updates] = {};
    for (const bool repeats : {false, true}) {
        PairScene scene(WithGraph(4.0f), slow);
        const AnimationValueRef enters = scene.Switch("Enters");
        REQUIRE(scene.AddSlide(0.0f, 8.0f) && scene.AddHold(4.0f));
        const uint32 held = scene.LastClip();
        // 그래프는 두 상태를 읽지 않으므로 가장 새것의 결과만 보인다.
        scene.AddStates();
        const auto first = static_cast<uint32>(scene.t.tables.poses.Size());
        AddInertialize(scene, first + 1);
        AddInertialSwitch(scene, enters, first + 2, first + 3);
        (void)scene.PlayClip(held);
        (void)scene.PlayClip(held - 1);
        scene.machine.SetGraph(scene.goThere, first);
        REQUIRE(scene.Start());
        (void)scene.Step(0.25);
        if (repeats) {
            scene.GoToB();
        }

        (void)scene.Step(0.125);
        if (repeats) {
            scene.GoToA();
        }

        (void)scene.Step(0.03125);
        scene.GoToB();
        for (uint32 update = 0; update < Updates; ++update) {
            if (update == EntersAt) {
                scene.On(enters);
            }

            const float x = scene.Step(0.0625);
            CHECK(scene.BuffersAreFree());
            if (repeats) {
                CHECK(Near(x, once[update], PlayTolerance));
            } else {
                once[update] = x;
            }
        }
    }

    // 관성으로 이어졌다. 바로 바뀌었으면 4다.
    CHECK(!Near(once[EntersAt], 4.0f, 0.1f));
}

// 보이던 상태를 다시 시작해도 관성을 부탁하지 않는다. 튀지 않게 하는 것은 그래프의 몫이다.
TEST(AnimationGraphMachineTransition_RestartsWithoutInertia) {
    StateOptions state;
    state.alwaysReset = true;
    AgainScene scene(state);
    scene.ShowOnly(scene.go, AnimationTransitionTargetNodeKey);
    REQUIRE(scene.Start() && !scene.data->program->UsesComponentInertia());
    scene.GoPartWay();
    // 그래프가 처음부터 재생하는 B만 보인다.
    CHECK(Near(scene.GoAgain(0.125), 1.0f, PlayTolerance));
    CHECK(scene.graph->InertialRequests().IsEmpty());
    CHECK(Near(scene.Step(0.25), 3.0f, PlayTolerance));
    // 앞의 전이가 끝나 가중이 1이다. 섞을 시간이 없어 바로 바뀐다.
    CHECK(Near(scene.Step(0.375), 6.0f, PlayTolerance) && scene.Weight("B") == 1.0f);
    CHECK(Near(scene.GoAgain(0.125), 1.0f, PlayTolerance));
    CHECK(scene.graph->InertialRequests().IsEmpty());
}

// --- 남은 시간 ---

// 바깥 상태의 자동 전이는 안쪽 상태 기계의 전이 그래프가 재생하는 클립을 보지 않는다.
TEST(AnimationGraphMachineTransition_GraphPlaybackIsNotTheState) {
    MachineScene scene;
    const AnimationValueRef toB = scene.Switch("ToB");
    MachineBuilder outer(scene.t);
    const uint32 inside = outer.State("Inside");
    const uint32 after = outer.State("After");
    TransitionOptions leaves;
    leaves.seconds = 0.0f;
    leaves.triggerTime = 0.3125f;
    (void)outer.GoAtEnd(inside, after, leaves);
    const uint32 a = scene.Slider("A", {}, false);
    const uint32 b = scene.Slider("B", {}, false);
    const uint32 go = scene.machine.Go(a, b, toB, WithGraph(2.0f));
    REQUIRE(scene.AddHold(0.0f));
    const uint32 held = scene.LastClip();
    (void)scene.t.Pose(AnimationOutputNodeKey, {1});
    MachineOptions outerOptions;
    outerOptions.name = "Outer";
    const uint32 inputs[] = {2, 10};
    (void)outer.Add(inside, inputs, outerOptions);
    (void)scene.AddMachine();
    // 5: 두 상태를 섞은 것과 클립의 반반이다. 클립의 가중은 1이고 두 상태보다 늦게 끝난다.
    (void)scene.Blend(6, 9, scene.t.Constant(0.5f));
    (void)scene.AddCrossfade(scene.t.Command(AnimationTransitionAlphaNodeKey, {}));
    PlayOptions once;
    once.loop = false;
    (void)scene.PlayClip(held, once);
    scene.machine.SetGraph(go, 5);
    (void)scene.PlayClip(held);
    REQUIRE(scene.Start());
    (void)scene.Step(0.5);
    scene.On(toB);
    // A는 0.25초, 그래프의 클립은 0.75초 남았다. 바깥은 앞 갱신의 것을 본다.
    (void)scene.Step(0.25);
    CHECK(scene.IsIn("Inside", "Outer") && scene.IsIn("B"));
    (void)scene.Step(0.0625);
    CHECK(scene.IsIn("After", "Outer"));
}

// 그 그래프가 읽는 바깥 상태의 저장한 pose는 바깥 상태의 재생이다.
TEST(AnimationGraphMachineTransition_SavedPoseBelongsToTheState) {
    MachineScene scene;
    const AnimationValueRef toB = scene.Switch("ToB");
    MachineBuilder outer(scene.t);
    const uint32 inside = outer.State("Inside");
    const uint32 after = outer.State("After");
    TransitionOptions leaves;
    leaves.seconds = 0.0f;
    leaves.triggerTime = 0.3125f;
    (void)outer.GoAtEnd(inside, after, leaves);
    const uint32 a = scene.Hold("A", 0.0f);
    const uint32 b = scene.Hold("B", 0.0f);
    const uint32 go = scene.machine.Go(a, b, toB, WithGraph(4.0f));
    REQUIRE(scene.AddHold(8.0f));
    const uint32 held = scene.LastClip();
    // 출력, 바깥, 안쪽과 두 상태 뒤에 그래프, 저장 노드와 그 클립, After의 클립이 온다.
    constexpr uint32 Graph = 5;
    constexpr uint32 Save = Graph + 1;
    (void)scene.t.Pose(AnimationOutputNodeKey, {1});
    MachineOptions outerOptions;
    outerOptions.name = "Outer";
    const uint32 inputs[] = {2, Save + 2};
    (void)outer.Add(inside, inputs, outerOptions);
    (void)scene.AddMachine();
    CHECK(scene.UsePose(Save) == Graph && scene.SavePose(Save + 1) == Save);
    PlayOptions once;
    once.loop = false;
    (void)scene.PlayClip(held, once);
    (void)scene.PlayClip(held);
    scene.machine.SetGraph(go, Graph, 1);
    REQUIRE(scene.Start());
    CHECK(scene.Step(0.5) == 0.0f);
    scene.On(toB);
    for (uint32 update = 0; update < 3; ++update) {
        CHECK(scene.Step(0.25) == 8.0f);
        CHECK(scene.IsIn("Inside", "Outer") && scene.IsIn("B"));
    }

    // 저장한 클립이 0.25초 남았다. 바깥은 앞 갱신의 것을 본다.
    (void)scene.Step(0.0625);
    CHECK(scene.IsIn("After", "Outer"));
}

// --- 무작위 ---

// 전이마다 다른 그래프를 갖는 기계를 무작위로 오간다. 상태와 클립의 자리 밖으로 나가지 않고 버퍼를
// 모두 돌려준다.
TEST(AnimationGraphMachineTransition_RandomTransitionsStayInside) {
    enum class Form : uint8 {
        SavedPose,
        Standard,
        Crossfade,
        Source,
        Target,
        Clip,
        Count
    };
    constexpr uint32 NodesOf[] = {3, 0, 3, 1, 1, 1};
    constexpr uint32 Seeds = 8;
    constexpr uint32 Updates = 400;
    constexpr uint32 States = 3;
    constexpr uint32 Links = States * (States - 1);
    constexpr float Highest = 16.0f;
    constexpr StringView Names[States] = {"S0", "S1", "S2"};
    constexpr StringView Switches[Links] = {"Go0", "Go1", "Go2", "Go3", "Go4", "Go5"};
    for (uint32 seed = 1; seed <= Seeds; ++seed) {
        RandomStream random(seed);
        MachineScene scene;
        for (uint32 state = 0; state < States; ++state) {
            (void)scene.Hold(Names[state], 8.0f * static_cast<float>(state));
        }

        AnimationValueRef enabled[Links];
        Form forms[Links] = {};
        uint32 link = 0;
        // 출력, 상태 기계, 상태들 뒤에 그래프들이 오고, 그 뒤가 저장 노드다.
        uint32 save = 2 + States;
        for (uint32 from = 0; from < States; ++from) {
            for (uint32 to = 0; to < States; ++to) {
                if (from == to) {
                    continue;
                }

                // 저장한 pose는 적어도 한 곳에서 읽어야 한다.
                forms[link] = link == 0 ? Form::SavedPose
                                        : static_cast<Form>(random.NextUInt32Below(
                                              static_cast<uint32>(Form::Count)));
                save += NodesOf[static_cast<uint32>(forms[link])];
                enabled[link] = scene.Switch(Switches[link]);
                TransitionOptions options = WithGraph(2.0f, BlendEasing::Hermite);
                if (forms[link] == Form::Standard) {
                    options.mode = AnimationTransitionMode::Standard;
                }

                (void)scene.machine.Go(from, to, enabled[link], options);
                ++link;
            }
        }

        REQUIRE(scene.AddSlide(0.0f, 8.0f) && scene.AddHold(Highest));
        const uint32 held = scene.LastClip();
        scene.AddStates();
        for (link = 0; link < Links; ++link) {
            const auto next = static_cast<uint32>(scene.t.tables.poses.Size());
            switch (forms[link]) {
            case Form::SavedPose:
                (void)scene.Blend(next + 1, next + 2, scene.t.Constant(0.25f));
                (void)scene.t.Pose(AnimationTransitionSourceNodeKey, {});
                (void)scene.UsePose(save);
                scene.machine.SetGraph(link, next);
                break;
            case Form::Crossfade:
                scene.Crossfade(link);
                break;
            case Form::Source:
                scene.ShowOnly(link, AnimationTransitionSourceNodeKey);
                break;
            case Form::Target:
                scene.ShowOnly(link, AnimationTransitionTargetNodeKey);
                break;
            case Form::Clip:
                scene.ShowClip(link, held - 1);
                break;
            case Form::Standard:
            case Form::Count:
                break;
            }
        }

        CHECK(scene.SavePose(save + 1) == save);
        (void)scene.PlayClip(held);
        REQUIRE(scene.Start());
        for (uint32 update = 0; update < Updates; ++update) {
            for (const AnimationValueRef parameter : enabled) {
                scene.Set(parameter, Slot::FromBool(random.NextUInt32Below(4) == 0));
            }

            const float x = scene.Step(0.03125 * random.NextUInt32Below(5));
            CHECK(x >= -PlayTolerance && x <= Highest + PlayTolerance);
            // 물어보는 평가도 같은 자세를 낸다.
            AnimationGraphEvaluation query;
            query.isQuery = true;
            REQUIRE(
                scene.graph->Evaluate(scene.clips.required, scene.pose, scene.poseChannels, query));
            CHECK(Near(scene.X(), x, PlayTolerance) && scene.BuffersAreFree());
        }
    }
}

} // namespace animation_graph_transition_graph_tests
