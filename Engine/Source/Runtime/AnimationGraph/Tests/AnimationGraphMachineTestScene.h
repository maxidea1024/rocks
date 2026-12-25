#pragma once

#include "AnimationGraphPlayTestScene.h"
#include "AnimationMachineTableBuilder.h"

#include <AnimationGraph/AnimationGraphProgram.h>
#include <AnimationGraph/AnimationStateChange.h>
#include <AnimationGraph/AnimationStateWarning.h>

// 상태 기계를 재생하는 시험이 함께 쓰는 장면이다(Docs/Design/AnimationGraph 16.12절).
namespace animation_graph_play_test {

// 출력 <- 상태 기계다. 상태마다 클립 하나를 재생한다. 상태와 전이를 machine에 더하고 StartMachine을
// 부른 뒤, 조건을 On과 Off로 바꾸며 Step으로 진행한다. 시간은 모두 이진 소수로 준다.
struct MachineScene : PlayScene {
    MachineScene() noexcept : machine(t), stateClips(Memory()) {
        always = ConstantBool(t, true);
        CHECK(ready);
    }

    // --- 상태 ---

    // clip을 재생하는 상태다.
    uint32 Play(StringView name, uint32 clip, const StateOptions& options = {},
                bool loop = true) noexcept {
        PlayOptions play;
        play.loop = loop;
        CHECK(stateClips.TryPushBack(StateClip{clip, play}));
        return machine.State(name, options);
    }

    // x가 늘 같은 상태다.
    uint32 Hold(StringView name, float x, const StateOptions& options = {}) noexcept {
        CHECK(AddHold(x));
        return Play(name, LastClip(), options);
    }

    // x가 0에서 8로 가는 1초 클립의 상태다.
    uint32 Slider(StringView name, const StateOptions& options = {}, bool loop = true) noexcept {
        CHECK(AddSlide(0.0f, SlideDistance));
        return Play(name, LastClip(), options, loop);
    }

    uint32 LastClip() const noexcept {
        return static_cast<uint32>(clips.data.clips.Size() - 1);
    }

    // --- 조건 ---

    AnimationValueRef Switch(StringView name) noexcept {
        return Param(name, AnimationValueType::Bool, Slot::FromBool(false));
    }

    void On(AnimationValueRef parameter) noexcept {
        Set(parameter, Slot::FromBool(true));
    }

    void Off(AnimationValueRef parameter) noexcept {
        Set(parameter, Slot::FromBool(false));
    }

    // --- 재생 ---

    // 다음 번호에 상태 기계를, 그 뒤에 상태의 클립을 더한다.
    uint32 AddMachine(uint32 entry = 0, const MachineOptions& options = {}) noexcept {
        Array<uint32> inputs(Memory());
        const uint32 first = static_cast<uint32>(t.tables.poses.Size()) + 1;
        for (uint32 index = 0; index < stateClips.Size(); ++index) {
            CHECK(inputs.TryPushBack(first + index));
        }

        const uint32 node = machine.Add(entry, inputs.View(), options);
        for (const StateClip& state : stateClips) {
            (void)PlayClip(state.clip, state.options);
        }

        return node;
    }

    bool StartMachine(uint32 entry = 0, const MachineOptions& options = {}) noexcept {
        (void)t.Pose(AnimationOutputNodeKey, {1});
        (void)AddMachine(entry, options);
        return Start();
    }

    // --- 전이 그래프 ---

    // 출력과 상태 기계와 상태의 클립을 놓는다. 뒤에 전이 그래프를 더하고 Start를 부른다.
    void AddStates(uint32 entry = 0, const MachineOptions& options = {}) noexcept {
        (void)t.Pose(AnimationOutputNodeKey, {1});
        (void)AddMachine(entry, options);
    }

    // 다음 번호에 두 상태의 pose를 value 명령의 결과로 섞는 노드 셋을 더한다. 명령은 모두 결과
    // 하나를 낸다.
    uint32 AddCrossfade(uint32 value,
                        AnimationPoseSpace space = AnimationPoseSpace::Pose) noexcept {
        const auto next = static_cast<uint32>(t.tables.poses.Size()) + 1;
        const uint32 node = Blend(next, next + 1, TableBuilder::Result(value), {value}, space);
        (void)t.Pose(AnimationTransitionSourceNodeKey, {}, {}, {}, space);
        (void)t.Pose(AnimationTransitionTargetNodeKey, {}, {}, {}, space);
        return node;
    }

    // transition의 그래프는 두 상태의 pose를 key 값 노드의 결과로 섞는다.
    void Crossfade(uint32 transition, StringView key = AnimationTransitionAlphaNodeKey,
                   AnimationPoseSpace space = AnimationPoseSpace::Pose) noexcept {
        machine.SetGraph(transition, AddCrossfade(t.Command(key, {}), space));
    }

    // transition의 그래프는 노드 하나다.
    void ShowOnly(uint32 transition, StringView key) noexcept {
        machine.SetGraph(transition, t.Pose(key, {}));
    }

    void ShowClip(uint32 transition, uint32 clip) noexcept {
        machine.SetGraph(transition, PlayClip(clip));
    }

    // 월드 시간과 함께 갱신한다.
    bool Advance(double seconds) noexcept {
        return Update(NextStep(seconds));
    }

    // 갱신하고 평가한 child의 x다.
    float Step(double seconds) noexcept {
        CHECK(Advance(seconds) && Evaluate() && BuffersAreFree());
        return X();
    }

    AnimationGraphStep NextStep(double seconds) noexcept {
        worldSeconds += seconds;
        AnimationGraphStep step;
        step.deltaSeconds = seconds;
        step.worldSeconds = worldSeconds;
        step.worldDeltaSeconds = seconds;
        return step;
    }

    // 알림을 모으며 갱신하고, 나온 이름이 expected와 같은지 본다. 빈 이름은 클립의 이벤트다.
    bool StepEvents(double seconds, std::initializer_list<StringView> expected) noexcept {
        AnimationGraphEventStep events{random};
        AnimationGraphStep step = NextStep(seconds);
        step.events = &events;
        if (!Update(step) || graph->Events().Size() != expected.size()) {
            return false;
        }

        usize index = 0;
        for (const StringView name : expected) {
            const QueuedClipEvent& event = graph->Events()[index++];
            const bool matches =
                name.IsEmpty() ? event.name.IsNone() && event.source != nullptr
                               : event.name == N(name) && event.source == nullptr && !event.isState;
            if (!matches) {
                return false;
            }
        }

        return true;
    }

    // --- 읽기 ---

    bool IsIn(StringView state, StringView name = MainMachine) noexcept {
        const Optional<Name> current = graph->CurrentState(N(name));
        return current && *current == N(state);
    }

    // 없는 상태면 음수다.
    float Weight(StringView state, StringView name = MainMachine) noexcept {
        const Optional<float> weight = graph->StateWeight(N(name), N(state));
        return weight ? *weight : -1.0f;
    }

    double Seconds(StringView name = MainMachine) noexcept {
        const Optional<double> seconds = graph->StateSeconds(N(name));
        return seconds ? *seconds : -1.0;
    }

    // 마지막 갱신에서 상태가 previous에서 next로 바뀐 것이 index번째 기록이다.
    bool Changed(usize index, StringView previous, StringView next) noexcept {
        const Span<const AnimationStateChange> changes = graph->StateChanges();
        const Name from = previous.IsEmpty() ? Name() : N(previous);
        return index < changes.Size() && changes[index].machine == N(MainMachine) &&
               changes[index].previous == from && changes[index].next == N(next);
    }

    usize ChangeCount() const noexcept {
        return graph->StateChanges().Size();
    }

    struct StateClip {
        uint32 clip = 0;
        PlayOptions options;
    };

    static constexpr float SlideDistance = 8.0f;

    MachineBuilder machine;
    // 분기점이 아닌 상태마다의 클립이다.
    Array<StateClip> stateClips;
    AnimationValueRef always;
    double worldSeconds = 0.0;
};

} // namespace animation_graph_play_test
