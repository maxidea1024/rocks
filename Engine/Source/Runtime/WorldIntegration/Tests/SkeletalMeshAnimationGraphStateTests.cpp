#include "AnimationGraphComponentRig.h"

#include <AnimationGraph/AnimationStateChange.generated.h>
#include <AnimationGraph/AnimationStateChange.h>
#include <AnimationGraph/AnimationTransitionRequestOptions.h>
#include <AnimationGraph/Nodes/AnimationTransitionRequestedProperties.generated.h>
#include <AnimationGraph/Nodes/AnimationTransitionRequestedProperties.h>
#include <AnimationGraph/Tests/AnimationMachineTableBuilder.h>
#include <Core/Math/MathUtility.h>
#include <Core/Text/StringBuilder.h>

#include <Base/InitializerList.h>

// 컴포넌트가 재생하는 상태 기계다(Docs/Design/AnimationGraph 16.10·16.11절): 상태를 묻는 함수,
// animationStateChanged, 그래프의 알림, 월드 시간, 전이 요청, 경고.
namespace rocks::test {
namespace skeletal_mesh_animation_graph_state_tests_file {

using namespace graph_component_fixture;
using animation_graph_test::ConstantBool;
using animation_graph_test::MachineBuilder;
using animation_graph_test::MainMachine;
using animation_graph_test::MakeCondition;
using animation_graph_test::TransitionOptions;

// Calm의 클립에 step이 있는 시각이다.
constexpr float StepTime = 0.25f;
constexpr float BlendSeconds = 0.5f;
constexpr double ShortFrame = 0.0625;

struct StateGraphSpec {
    // Calm에서 Fast로 섞는 시간이다.
    float seconds = BlendSeconds;
    // Fast에 다시 들어가기까지의 최소 시간이다.
    float minReentry = -1.0f;
    // 입구가 나갈 수 없는 분기점이다.
    bool startsBlocked = false;
    // Fast에서 End로 늘 넘어간다. 한 프레임에 상태 둘을 지난다.
    bool chains = false;
    // Go를 요청해도 Calm에서 Fast로 간다. 섞지 않는다.
    bool takesRequests = false;
};

// 늘 다음 상태로 넘어가는 줄의 길이다. 상태의 이름은 S0, S1, …이다.
constexpr uint32 LongChainStates = 14;

struct StateRig : GraphRig {
    StateRig() noexcept : changes(fixture.allocator) {
    }

    // Run이 참이면 Calm에서 Fast로, Rest가 참이면 Fast에서 Calm으로 간다. 앞 전이의 시작 알림은
    // go다. Calm은 step이 있는 CalmArm 클립을, Fast와 End는 FastestArm 클립을 재생한다.
    MutableGraph NewStateGraph(const StateGraphSpec& spec = {}) noexcept {
        auto made = MutableGraph::TryMake(fixture.allocator, fixture.allocator);
        if (!made) {
            CHECK(false);
            return {};
        }

        AnimationGraphShared& graph = *made.Value();
        graph.skeleton = SkeletonAsset;
        TableBuilder t(fixture.allocator);
        const AnimationValueRef run = Parameter(t, N("Run"), AnimationValueType::Bool);
        const AnimationValueRef rest = Parameter(t, N("Rest"), AnimationValueType::Bool);
        const SharedAnimationClip calm = NewClip(CalmArm);
        AddGraphEvent(calm, "step", StepTime);
        for (const SharedAnimationClip& clip : {calm, NewClip(FastestArm), NewClip(FastestArm)}) {
            const auto index = static_cast<uint32>(graph.clips.Size());
            CHECK(graph.clips.TryPushBack(clip));
            CHECK(t.tables.references.TryPushBack(
                AnimationReference{AnimationReferenceKind::Clip, ReferenceId(index)}));
        }

        (void)t.Pose(AnimationOutputNodeKey, {1});
        MachineBuilder machine(t);
        const uint32 first = machine.State("Calm");
        const uint32 second = machine.State("Fast");
        const uint32 last = machine.State("End");
        TransitionOptions there;
        there.seconds = spec.seconds;
        there.minReentry = spec.minReentry;
        there.started = "go";
        TransitionOptions back;
        back.seconds = 0.0f;
        (void)machine.Go(first, second, run, there);
        (void)machine.Go(second, first, rest, back);
        if (spec.chains) {
            (void)machine.Go(second, last, ConstantBool(t, true), back);
        }

        if (spec.takesRequests) {
            const uint32 command = t.Command(AnimationTransitionRequestedNodeKey, {});
            t.CommandProperties<AnimationTransitionRequestedProperties>(
                [](NodePropertyWriter& writer) noexcept {
                    return writer.WriteText("name", "Go").IsOk();
                });
            (void)machine.Go(first, second,
                             MakeCondition(t, TableBuilder::Result(command), {command}), back);
        }

        uint32 entry = first;
        if (spec.startsBlocked) {
            entry = machine.Junction("Start", ConstantBool(t, true));
            (void)machine.Go(entry, first, run, back);
        }

        const uint32 inputs[] = {2, 3, 4};
        (void)machine.Add(entry, inputs);
        for (uint32 clip = 0; clip < 3; ++clip) {
            AddClipNode(t, clip);
        }

        auto program =
            LinkAnimationProgram(t.tables, EngineAnimationNodes(), assets.names, fixture.allocator);
        CHECK(program);
        if (!program) {
            return {};
        }

        graph.program = Move(program.Value());
        return Move(made.Value());
    }

    // 한 갱신에 상태 셋을 지나는 긴 줄이다. 섞기가 아주 길어 전이가 쌓인다.
    MutableGraph NewLongChain() noexcept {
        auto made = MutableGraph::TryMake(fixture.allocator, fixture.allocator);
        if (!made) {
            CHECK(false);
            return {};
        }

        AnimationGraphShared& graph = *made.Value();
        graph.skeleton = SkeletonAsset;
        TableBuilder t(fixture.allocator);
        CHECK(graph.clips.TryPushBack(NewClip(CalmArm)));
        CHECK(t.tables.references.TryPushBack(
            AnimationReference{AnimationReferenceKind::Clip, ReferenceId(0)}));
        (void)t.Pose(AnimationOutputNodeKey, {1});
        MachineBuilder machine(t);
        const AnimationValueRef always = ConstantBool(t, true);
        TransitionOptions slow;
        slow.seconds = 100.0f;
        uint32 inputs[LongChainStates];
        for (uint32 state = 0; state < LongChainStates; ++state) {
            StringBuilder<> name(fixture.allocator);
            CHECK(name.TryAppendFormat("S{0}", state));
            (void)machine.State(name.View());
            inputs[state] = state + 2;
            if (state > 0) {
                (void)machine.Go(state - 1, state, always, slow);
            }
        }

        (void)machine.Add(0, inputs);
        for (uint32 state = 0; state < LongChainStates; ++state) {
            AddClipNode(t, 0);
        }

        auto program =
            LinkAnimationProgram(t.tables, EngineAnimationNodes(), assets.names, fixture.allocator);
        CHECK(program);
        if (!program) {
            return {};
        }

        graph.program = Move(program.Value());
        return Move(made.Value());
    }

    // 상태가 바뀐 것을 changes에 적는다. 한 번만 부른다.
    bool Listen() noexcept {
        return With([&](SkeletalMeshComponent& c) noexcept {
            return c.animationStateChanged
                .TryAddLambda([this](WeakObjectRef<SkeletalMeshComponent>,
                                     const AnimationStateChange& change) noexcept {
                    CHECK(changes.TryPushBack(change));
                    // 이 프레임의 clipEvent보다 먼저다.
                    eventsBefore = recorder.seen.Size();
                })
                .IsOk();
        });
    }

    // 상태가 바뀔 때마다 Listen 뒤에 act를 부른다. act는 rig보다 오래 산다.
    template <typename Act>
    bool OnChange(Act& act) noexcept {
        return With([&](SkeletalMeshComponent& c) noexcept {
            return c.animationStateChanged
                .TryAddLambda(
                    [&act, &c](WeakObjectRef<SkeletalMeshComponent>,
                               const AnimationStateChange& change) noexcept { act(c, change); })
                .IsOk();
        });
    }

    bool PlayStates(const StateGraphSpec& spec = {}) noexcept {
        return ready && Listen() && UseGraph(NewStateGraph(spec));
    }

    bool Changed(usize index, StringView previous, StringView next) noexcept {
        const Name from = previous.IsEmpty() ? Name{} : N(previous);
        return index < changes.Size() && changes[index].machine == N(MainMachine) &&
               changes[index].previous == from && changes[index].next == N(next);
    }

    // 지금 상태가 name인지다. name이 비었으면 이름이 빈 상태다.
    bool IsIn(StringView name) noexcept {
        const Name expected = name.IsEmpty() ? Name{} : N(name);
        const Name machine = N(MainMachine);
        return With([&](SkeletalMeshComponent& c) noexcept {
            const Optional<Name> state = c.CurrentAnimationState(machine);
            return state && *state == expected;
        });
    }

    // 없으면 음수다.
    float WeightOf(StringView state) noexcept {
        const Name machine = N(MainMachine);
        const Name name = N(state);
        float weight = -1.0f;
        (void)With([&](SkeletalMeshComponent& c) noexcept {
            weight = c.AnimationStateWeight(machine, name).ValueOr(weight);
            return true;
        });
        return weight;
    }

    double Seconds() noexcept {
        const Name machine = N(MainMachine);
        double seconds = -1.0;
        (void)With([&](SkeletalMeshComponent& c) noexcept {
            seconds = c.AnimationStateSeconds(machine).ValueOr(seconds);
            return true;
        });
        return seconds;
    }

    // 상태 기계나 상태를 물어도 답이 없는지다.
    bool KnowsNothingOf(StringView machineName) noexcept {
        const Name machine = N(machineName);
        const Name state = N("Calm");
        return With([&](SkeletalMeshComponent& c) noexcept {
            return !c.CurrentAnimationState(machine) && !c.AnimationStateWeight(machine, state) &&
                   !c.AnimationStateSeconds(machine);
        });
    }

    ErrorCode RequestError(StringView name, float lifetime = 0.2f) noexcept {
        AnimationTransitionRequestOptions options;
        options.lifetime = lifetime;
        const Name request = name.IsEmpty() ? Name{} : N(name);
        ErrorCode error = ErrorCode::OutOfMemory;
        (void)With([&](SkeletalMeshComponent& c) noexcept {
            error = ErrorOf(c.RequestAnimationTransition(request, options));
            return true;
        });
        return error;
    }

    bool Request(StringView name) noexcept {
        return RequestError(name) == ErrorCode::None;
    }

    // 빈 이름이면 모두 지운다.
    bool ClearRequests(StringView name) noexcept {
        const Name request = name.IsEmpty() ? Name{} : N(name);
        return With([&](SkeletalMeshComponent& c) noexcept {
            c.ClearAnimationTransitionRequests(request);
            return true;
        });
    }

    Array<AnimationStateChange> changes;
    // 마지막으로 상태가 바뀐 것을 받았을 때 이미 나온 이벤트의 수다.
    usize eventsBefore = 0;
};

TEST(SkeletalMeshGraphState_Queries) {
    StateRig rig;
    REQUIRE(rig.ready && rig.SetGraph());
    // 로드하기 전이다.
    CHECK(rig.KnowsNothingOf(MainMachine));
    REQUIRE(rig.UseGraph(rig.NewStateGraph()));
    // 시작할 때 진행 0으로 갱신한다.
    CHECK(rig.IsIn("Calm") && rig.WeightOf("Calm") == 1.0f && rig.WeightOf("Fast") == 0.0f);
    CHECK(rig.KnowsNothingOf("Missing") && rig.WeightOf("Missing") < 0.0f);
    REQUIRE(rig.Tick(ShortFrame));
    const double before = rig.Seconds();
    REQUIRE(rig.Tick(ShortFrame));
    CHECK(math::Abs(rig.Seconds() - before - ShortFrame) < GraphTolerance);

    REQUIRE(rig.Set("Run", true) && rig.Tick(ShortFrame) && rig.Tick(ShortFrame));
    const float calm = rig.WeightOf("Calm");
    const float fast = rig.WeightOf("Fast");
    CHECK(rig.IsIn("Fast") && calm > 0.0f && fast > 0.0f);
    CHECK(math::Abs(calm + fast - 1.0f) < GraphTolerance);
    CHECK(rig.IsArm(CalmArm * calm + FastestArm * fast));
    REQUIRE(rig.Tick(BlendSeconds));
    CHECK(rig.WeightOf("Calm") == 0.0f && rig.WeightOf("Fast") == 1.0f && rig.IsArm(FastestArm));

    // 그래프를 멈추면 답이 없다.
    REQUIRE(rig.SetGraph(AssetId{}));
    CHECK(rig.KnowsNothingOf(MainMachine));
}

// 시작할 때 들어간 상태는 첫 프레임에 오고, 그 프레임의 이벤트보다 먼저다.
TEST(SkeletalMeshGraphState_ChangesComeBeforeEvents) {
    StateRig rig;
    REQUIRE(rig.PlayStates());
    CHECK(rig.changes.IsEmpty());
    REQUIRE(rig.Tick(ShortFrame));
    CHECK(rig.changes.Size() == 1 && rig.Changed(0, "", "Calm"));

    // step을 지나며 상태가 바뀐다.
    REQUIRE(rig.Set("Run", true) && rig.Tick(StepTime));
    CHECK(rig.changes.Size() == 2 && rig.Changed(1, "Calm", "Fast") && rig.eventsBefore == 0);
    CHECK(rig.recorder.Are(
        {Fired({}, Phase::Triggered, rig.N("go")), Fired({}, Phase::Triggered, rig.N("step"))}));
    REQUIRE(rig.Tick(ShortFrame));
    CHECK(rig.changes.Size() == 2);
}

// 그래프의 알림에는 이름만 있다.
TEST(SkeletalMeshGraphState_NoticesHaveOnlyAName) {
    StateRig rig;
    uint32 notices = 0;
    auto check = [&](SkeletalMeshComponent&, const SkeletalMeshClipEvent& event) noexcept {
        if (event.name == rig.N("go")) {
            ++notices;
            CHECK(event.phase == Phase::Triggered && event.type.IsNone());
            CHECK(event.time == 0.0f && event.duration == 0.0f && event.instanceId == 0);
        }
    };
    REQUIRE(rig.PlayStates() && rig.OnEvent(check) && rig.Tick(ShortFrame));
    REQUIRE(rig.Set("Run", true) && rig.Tick(ShortFrame));
    CHECK(notices == 1);
}

// suppressNotifyEventDispatch는 알림과 클립의 이벤트만 버린다.
TEST(SkeletalMeshGraphState_SuppressKeepsChanges) {
    StateRig rig;
    REQUIRE(rig.PlayStates() && rig.With([](SkeletalMeshComponent& c) noexcept {
        c.SetSuppressNotifyEventDispatch(true);
        return true;
    }));
    REQUIRE(rig.Tick(ShortFrame) && rig.Set("Run", true) && rig.Tick(StepTime));
    CHECK(rig.changes.Size() == 2 && rig.Changed(1, "Calm", "Fast"));
    CHECK(rig.recorder.seen.IsEmpty());
}

// 처리기가 그래프를 바꾸면 이번 목록과 이벤트를 옛 자료로 끝까지 내고, 새 그래프의 첫 상태는 다음
// 프레임에 온다. 메시를 비우거나 재생 방식을 바꿔도 이번 목록은 끝까지 온다. 컴포넌트를 없애면 남은
// 것은 오지 않는다.
TEST(SkeletalMeshGraphState_ChangeInsideHandler) {
    enum class Act : uint8 {
        NewGraph,
        SameGraphAgain,
        NoMesh,
        OtherMode,
        Destroy
    };
    for (const Act act :
         {Act::NewGraph, Act::SameGraphAgain, Act::NoMesh, Act::OtherMode, Act::Destroy}) {
        StateRig rig;
        StateGraphSpec spec;
        spec.chains = true;
        const GraphData next = rig.NewStateGraph();
        const AssetId asset = act == Act::NewGraph ? OtherGraphAsset : GraphAsset;
        const auto reference = rig.GraphReference(asset);
        const SoftObjectRef<SkinnedAsset> noMesh(rig.fixture.allocator);
        const Name fast = rig.N("Fast");
        uint32 acted = 0;
        REQUIRE(next && rig.PlayStates(spec) && rig.Tick(ShortFrame));
        auto react = [&](SkeletalMeshComponent& c, const AnimationStateChange& change) noexcept {
            if (change.next != fast || acted != 0) {
                return;
            }

            bool done = true;
            switch (act) {
            case Act::NewGraph:
            case Act::SameGraphAgain:
                done = c.SetAnimationGraph(reference).IsOk() &&
                       c.ApplyLoadedAnimationGraph(asset, next).IsOk();
                break;
            case Act::NoMesh:
                done = c.SetSkinnedAsset(noMesh).IsOk();
                break;
            case Act::OtherMode:
                c.SetAnimationMode(AnimationMode::AnimationSingleNode);
                break;
            case Act::Destroy:
                done = rig.fixture.world->DestroyComponent(rig.component).IsOk();
                break;
            }

            acted += done ? 1 : 0;
        };
        REQUIRE(rig.OnChange(react));
        REQUIRE(rig.Set("Run", true) && rig.Tick(StepTime));
        CHECK(acted == 1);
        if (act == Act::Destroy) {
            CHECK(rig.changes.Size() == 2 && rig.recorder.seen.IsEmpty());
            continue;
        }

        CHECK(rig.changes.Size() == 3 && rig.Changed(1, "Calm", "Fast") &&
              rig.Changed(2, "Fast", "End"));
        CHECK(rig.CountOf(Phase::Triggered, "go") == 1);
        if (act == Act::NoMesh || act == Act::OtherMode) {
            CHECK(rig.KnowsNothingOf(MainMachine));
            REQUIRE(rig.Tick(ShortFrame));
            CHECK(rig.changes.Size() == 3);
            continue;
        }

        // 다른 그래프면 준 파라미터도 사라진다. 같은 그래프면 Run이 남아 시작하며 Fast로 간다.
        const bool keepsRun = act == Act::SameGraphAgain;
        CHECK(rig.Loaded() == next.Get() && rig.IsIn(keepsRun ? "Fast" : "Calm"));
        REQUIRE(rig.Tick(ShortFrame));
        CHECK(rig.changes.Size() == (keepsRun ? 5u : 4u) && rig.Changed(3, "", "Calm"));
        CHECK(!keepsRun || rig.Changed(4, "Calm", "Fast"));
    }
}

// 아직 내지 않은 상태 변경은 그래프를 바꾸면 이벤트와 함께 버린다.
TEST(SkeletalMeshGraphState_DroppedWithTheGraph) {
    StateRig rig;
    REQUIRE(rig.PlayStates() && rig.UseGraph(rig.NewStateGraph(), OtherGraphAsset));
    CHECK(rig.changes.IsEmpty());
    REQUIRE(rig.Tick(ShortFrame));
    CHECK(rig.changes.Size() == 1 && rig.Changed(0, "", "Calm"));
}

// 이동이 먼저 진행해 나온 것도 Tick 전에 그래프를 바꾸면 버린다.
TEST(SkeletalMeshGraphState_DroppedAfterMover) {
    StateRig rig;
    REQUIRE(rig.SetMode(RootMotionMode::Everything) && rig.PlayStates() && rig.Tick(ShortFrame));
    REQUIRE(rig.changes.Size() == 1 && rig.Set("Run", true));
    (void)rig.Advance(ShortFrame);
    CHECK(rig.IsIn("Fast") && rig.changes.Size() == 1);
    REQUIRE(rig.UseGraph(rig.NewStateGraph(), OtherGraphAsset));
    // 이 프레임의 시간은 이미 흘렀다.
    REQUIRE(rig.Tick(ShortFrame) && rig.Tick(ShortFrame));
    CHECK(rig.changes.Size() == 2 && rig.Changed(1, "", "Calm"));
}

// 다시 들어가기까지의 시간은 재생이 아니라 월드의 시간으로 잰다.
TEST(SkeletalMeshGraphState_ReentryUsesWorldTime) {
    constexpr double Reentry = 0.5;
    constexpr double WorldFrame = 1.0 / 64.0;
    StateRig rig;
    StateGraphSpec spec;
    spec.seconds = 0.0f;
    spec.minReentry = static_cast<float>(Reentry);
    REQUIRE(rig.PlayStates(spec) && rig.Tick(ShortFrame));
    REQUIRE(rig.Set("Run", true) && rig.Tick(ShortFrame) && rig.IsIn("Fast"));
    REQUIRE(rig.Set("Run", false) && rig.Set("Rest", true) && rig.Tick(ShortFrame) &&
            rig.IsIn("Calm"));
    REQUIRE(rig.Set("Run", true) && rig.Set("Rest", false));
    // 재생의 시간만 흐른다.
    REQUIRE(rig.Tick(Reentry) && rig.Tick(Reentry));
    CHECK(rig.IsIn("Calm"));
    const GameClock& clock = rig.fixture.world->Clock();
    const double start = clock.GameTimeSeconds();
    constexpr uint32 MaxFrames = 256;
    for (uint32 frame = 0; frame < MaxFrames && clock.GameTimeSeconds() < start + Reentry * 1.5;
         ++frame) {
        REQUIRE(rig.fixture.world->Tick(WorldFrame));
    }

    REQUIRE(clock.GameTimeSeconds() >= start + Reentry);
    REQUIRE(rig.Tick(ShortFrame));
    CHECK(rig.IsIn("Fast"));
}

TEST(SkeletalMeshGraphState_TransitionRequest) {
    StateRig rig;
    StateGraphSpec spec;
    spec.takesRequests = true;
    REQUIRE(rig.PlayStates(spec) && rig.Tick(ShortFrame));
    REQUIRE(rig.Request("Go") && rig.ClearRequests("Go") && rig.Tick(ShortFrame));
    CHECK(rig.IsIn("Calm"));
    REQUIRE(rig.Request("Go") && rig.ClearRequests("Else") && rig.Tick(ShortFrame));
    CHECK(rig.IsIn("Fast"));
    // 한 번 쓰면 사라진다.
    REQUIRE(rig.Set("Rest", true) && rig.Tick(ShortFrame) && rig.Tick(ShortFrame));
    CHECK(rig.IsIn("Calm"));
}

// 요청의 유지 시간(0.2초)은 월드의 시간으로 잰다. globalAnimRateScale이 바꾸지 않는다.
TEST(SkeletalMeshGraphState_RequestLifetimeIgnoresTheRate) {
    struct Case {
        float rate;
        double frame;
        bool seen;
    };
    // 요청한 지 0.5초 뒤에 끝나는 프레임이다. 0.4초 프레임만 요청이 살아 있던 때를 다룬다.
    const Case cases[] = {{4.0f, 0.25, false}, {0.25f, 0.4, true}};
    for (const Case& each : cases) {
        constexpr uint32 WorldFrames = 16;
        StateRig rig;
        StateGraphSpec spec;
        spec.takesRequests = true;
        REQUIRE(rig.PlayStates(spec) && rig.Tick(ShortFrame));
        REQUIRE(rig.With([&](SkeletalMeshComponent& c) noexcept {
            c.SetPauseAnims(true);
            return c.SetGlobalAnimRateScale(each.rate).IsOk();
        }));
        REQUIRE(rig.Request("Go"));
        for (uint32 frame = 0; frame < WorldFrames; ++frame) {
            REQUIRE(rig.fixture.world->Tick(1.0 / 32.0));
        }

        REQUIRE(rig.With([](SkeletalMeshComponent& c) noexcept {
            c.SetPauseAnims(false);
            return true;
        }) && rig.Tick(each.frame));
        CHECK(rig.IsIn(each.seen ? "Fast" : "Calm"));
    }
}

TEST(SkeletalMeshGraphState_TransitionRequestErrors) {
    StateRig rig;
    REQUIRE(rig.ready);
    CHECK(rig.RequestError("Go") == ErrorCode::NotReady);
    REQUIRE(rig.SetGraph());
    CHECK(rig.RequestError("") == ErrorCode::InvalidArgument);
    CHECK(rig.RequestError("Go", 0.0f) == ErrorCode::InvalidArgument);
    CHECK(rig.RequestError("Go") == ErrorCode::None);
    REQUIRE(rig.SetPlayMode(AnimationMode::AnimationSingleNode));
    CHECK(rig.RequestError("Go") == ErrorCode::NotReady);
}

// 로드하기 전의 요청은 재생을 시작할 때 쓴다. 유지 시간도 그때부터 잰다.
TEST(SkeletalMeshGraphState_TransitionRequestBeforeLoad) {
    enum class Act : uint8 {
        None,
        WaitLong,
        Clear,
        OtherGraph,
        OtherMode
    };
    for (const Act act : {Act::None, Act::WaitLong, Act::Clear, Act::OtherGraph, Act::OtherMode}) {
        StateRig rig;
        StateGraphSpec spec;
        spec.takesRequests = true;
        REQUIRE(rig.ready && rig.SetGraph() && rig.Request("Go"));
        bool keeps = false;
        switch (act) {
        case Act::None:
            keeps = true;
            break;
        case Act::WaitLong:
            keeps = true;
            for (uint32 frame = 0; frame < 32; ++frame) {
                REQUIRE(rig.fixture.world->Tick(1.0 / 32.0));
            }

            break;
        case Act::Clear:
            REQUIRE(rig.ClearRequests(""));
            break;
        case Act::OtherGraph:
            REQUIRE(rig.SetGraph(OtherGraphAsset) && rig.SetGraph());
            break;
        case Act::OtherMode:
            REQUIRE(rig.SetPlayMode(AnimationMode::AnimationSingleNode) &&
                    rig.SetPlayMode(AnimationMode::AnimationGraph));
            break;
        }

        REQUIRE(rig.UseGraph(rig.NewStateGraph(spec)));
        CHECK(rig.IsIn(keeps ? "Fast" : "Calm"));
    }
}

// 받지 못한 요청은 한 번만 알린다.
TEST(SkeletalMeshGraphState_DroppedRequestsAreLoggedOnce) {
    // 기억하는 수와 상태 기계가 받는 수보다 많다.
    constexpr uint32 Requests = 80;
    GraphLogCapture log;
    StateRig rig;
    StateGraphSpec spec;
    spec.takesRequests = true;
    REQUIRE(log.ready && rig.ready && rig.SetGraph());
    const auto requestMany = [&]() noexcept {
        bool requested = true;
        for (uint32 request = 0; request < Requests; ++request) {
            requested = rig.Request("Else") && requested;
        }

        return requested;
    };
    REQUIRE(requestMany());
    CHECK(log.Pumped().droppedRequests == 1);
    REQUIRE(rig.UseGraph(rig.NewStateGraph(spec)));
    CHECK(log.Pumped().tooManyRequests == 1);
    REQUIRE(requestMany() && rig.Tick(ShortFrame));
    CHECK(log.Pumped().droppedRequests == 1 && log.Pumped().tooManyRequests == 1);
}

// 막힌 입구는 한 번만 알린다.
TEST(SkeletalMeshGraphState_BlockedEntryIsLoggedOnce) {
    GraphLogCapture log;
    StateRig rig;
    StateGraphSpec spec;
    spec.startsBlocked = true;
    REQUIRE(log.ready && rig.PlayStates(spec) && rig.Tick(ShortFrame) && rig.Tick(ShortFrame));
    CHECK(rig.IsIn("") && rig.changes.IsEmpty() && rig.IsArm(ReferenceArm));
    CHECK(log.Pumped().entryBlocked == 1);
    REQUIRE(rig.Set("Run", true) && rig.Tick(ShortFrame));
    // 분기점은 앞 상태가 아니다. Run이 참이라 Calm에 머물지 않는다.
    CHECK(rig.Changed(0, "", "Calm") && log.Pumped().entryBlocked == 1);
}

// 전이가 너무 많이 쌓인 것도 한 번만 알린다.
TEST(SkeletalMeshGraphState_TooManyTransitionsAreLoggedOnce) {
    GraphLogCapture log;
    StateRig rig;
    REQUIRE(log.ready && rig.ready && rig.UseGraph(rig.NewLongChain()));
    // 시작할 때 셋은 섞지 않고 지난다. 두 프레임에 여섯이 쌓인다.
    REQUIRE(rig.Tick(ShortFrame) && rig.Tick(ShortFrame));
    CHECK(rig.IsIn("S9") && log.Pumped().tooManyTransitions == 0);
    REQUIRE(rig.Tick(ShortFrame));
    CHECK(rig.IsIn("S12") && log.Pumped().tooManyTransitions == 1);
    REQUIRE(rig.Tick(ShortFrame));
    CHECK(rig.IsIn("S13") && log.Pumped().tooManyTransitions == 1);
}

} // namespace skeletal_mesh_animation_graph_state_tests_file
} // namespace rocks::test
