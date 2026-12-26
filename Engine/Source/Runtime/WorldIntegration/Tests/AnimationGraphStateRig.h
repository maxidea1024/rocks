#pragma once

#include "AnimationGraphComponentRig.h"

#include <AnimationGraph/AnimationStateChange.h>
#include <AnimationGraph/AnimationTransitionRequestOptions.h>
#include <AnimationGraph/Nodes/AnimationTransitionRequestedProperties.generated.h>
#include <AnimationGraph/Nodes/AnimationTransitionRequestedProperties.h>
#include <AnimationGraph/Tests/AnimationMachineTableBuilder.h>
#include <Core/Text/StringBuilder.h>

#include <Base/InitializerList.h>

// 컴포넌트가 재생하는 그래프에 상태 기계가 있는 시험이 함께 쓰는
// 장면이다(Docs/Design/AnimationGraph 16.10절).
namespace rocks::test::graph_component_fixture {

using animation_graph_test::ConstantBool;
using animation_graph_test::MachineBuilder;
using animation_graph_test::MainMachine;
using animation_graph_test::MakeCondition;
using animation_graph_test::TransitionOptions;

// Calm의 클립에 step이 있는 시각이다.
inline constexpr float StepTime = 0.25f;
inline constexpr float BlendSeconds = 0.5f;
inline constexpr double ShortFrame = 0.0625;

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
inline constexpr uint32 LongChainStates = 14;

struct StateRig : GraphRig {
    explicit StateRig(WorldKind kind = WorldKind::Game) noexcept
        : GraphRig(kind), changes(fixture.allocator) {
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

} // namespace rocks::test::graph_component_fixture
