#include "AnimationGraphMachineTestScene.h"

#include <Core/Math/MathUtility.h>

// 상태 기계의 할당과 실패다(Docs/Design/AnimationGraph 16.9·16.10절).
namespace animation_graph_machine_memory_tests {

using namespace animation_graph_play_test;

// 준비하는 할당의 수보다 넉넉하다.
constexpr uint64 MaxAttempts = 4096;

// A, B, C를 차례로 돌며 알림과 기록과 관성 요청을 낸다. 인스턴스는 시험이 만든다.
struct FailureScene : MachineScene {
    // transitions는 갱신마다 하는 전이의 수다. mixes면 상태 기계를 weight로 섞고, graphs면 전이
    // 그래프로 섞는다.
    explicit FailureScene(uint32 transitions = 1, bool mixes = false, bool graphs = false) noexcept
        : failing(clips.allocator) {
        const uint32 a = Hold("A", 1.0f, {true, "AIn", "AOut", "AFull", "AGone"});
        const uint32 b = Hold("B", 3.0f, {true, "BIn", "BOut", "BFull", "BGone"});
        const uint32 c = Hold("C", 5.0f, {true, "CIn", "COut", "CFull", "CGone"});
        CHECK(clips.AddCurve(0, "Smile", 1.0f, 1.0f) && clips.AddCurve(1, "Smile", 3.0f, 3.0f) &&
              clips.AddCurve(2, "Smile", 5.0f, 5.0f));
        TransitionOptions options;
        options.allowSelf = true;
        options.started = "Start";
        options.ended = "End";
        options.interrupted = "Stop";
        options.mode = graphs ? AnimationTransitionMode::Custom : AnimationTransitionMode::Standard;
        const uint32 links[] = {
            machine.Go(a, b, always, options),
            machine.Go(b, c, always, options),
            machine.Go(c, a, always, options),
        };
        (void)t.Pose(AnimationOutputNodeKey, {1});
        if (mixes) {
            weight = Float("Weight", 1.0f);
            (void)Blend(2, 3, weight);
            (void)t.Pose(AnimationReferencePoseNodeKey, {});
        }

        MachineOptions machineOptions;
        machineOptions.maxTransitions = transitions;
        machineOptions.skipFirstTransition = false;
        (void)AddMachine(a, machineOptions);
        for (const uint32 link : links) {
            if (graphs) {
                Crossfade(link);
            }
        }

        // 표를 먼저 만들어 두고 시험하는 할당만 실패시킨다.
        auto made = Bind(Memory());
        started = made.IsOk() && pose.Reset(clips.bones);
        CHECK(started);
        if (made) {
            binding = Move(made.Value());
        }
    }

    NFailAllocator failing;
    AnimationValueRef weight;
    bool started = false;
};

void CreateFailsAtEveryAllocation(FailureScene& scene) noexcept {
    REQUIRE(scene.started);
    bool created = false;
    uint64 failures = 0;
    for (uint64 attempt = 1; attempt < MaxAttempts && !created; ++attempt) {
        scene.failing.FailOnAttempt(attempt);
        AnimationGraphInstance instance(scene.failing);
        const auto made = instance.Initialize(scene.binding);
        created = made.IsOk();
        failures += created ? 0 : 1;
        CHECK(created || made.Error() == ErrorCode::OutOfMemory);
    }

    scene.failing.DisableFailure();
    CHECK(created && failures > 0);
}

TEST(AnimationGraphMachineMemory_CreateFailsAtEveryAllocation) {
    FailureScene plain;
    CreateFailsAtEveryAllocation(plain);
    FailureScene graphs(1, false, true);
    CreateFailsAtEveryAllocation(graphs);
}

// 갱신이 실패해도 이미 바뀐 상태의 기록은 다음에 성공한 갱신이 함께 준다.
TEST(AnimationGraphMachineMemory_FailedUpdateKeepsTheChanges) {
    // 한 갱신에 알림이 많아 상태를 바꾼 뒤에도 할당한다.
    constexpr uint32 Transitions = 3;
    FailureScene scene(Transitions);
    REQUIRE(scene.started);
    AnimationGraphEventStep events{scene.random};
    AnimationGraphStep step;
    step.deltaSeconds = 0.125;
    step.events = &events;
    bool updated = false;
    uint64 failures = 0;
    uint64 kept = 0;
    for (uint64 attempt = 1; attempt < MaxAttempts && !updated; ++attempt) {
        scene.failing.DisableFailure();
        AnimationGraphInstance instance(scene.failing);
        REQUIRE(instance.Initialize(scene.binding));
        scene.failing.FailOnAttempt(attempt);
        const auto result = instance.Update(step);
        scene.failing.DisableFailure();
        updated = result.IsOk();
        if (updated) {
            CHECK(instance.StateChanges().Size() == Transitions + 1);
            break;
        }

        ++failures;
        CHECK(result.Error() == ErrorCode::OutOfMemory && instance.Events().IsEmpty());
        const usize recorded = instance.StateChanges().Size();
        kept += recorded > 0 ? 1 : 0;
        REQUIRE(instance.Update(step));
        // 들어간 상태에서 이어 간다. 첫 상태에 두 번 들어가지 않는다.
        CHECK(instance.StateChanges().Size() == math::Max<usize>(recorded, 1) + Transitions);
        // 기록은 빠짐없이 이어진다: 앞의 next가 다음의 previous다.
        Name current;
        for (const AnimationStateChange& change : instance.StateChanges()) {
            CHECK(change.previous == current);
            current = change.next;
        }

        const Optional<Name> state = instance.CurrentState(scene.N(MainMachine));
        CHECK(state && *state == current);
        REQUIRE(instance.Update(step));
        CHECK(instance.StateChanges().Size() == Transitions);
        CHECK(instance.Evaluate(scene.clips.required, scene.pose, scene.poseChannels));
    }

    CHECK(updated && failures > 0 && kept > 0);
}

// 들어가다가 실패한 뒤 상태 기계를 쓰지 않은 갱신이 성공했으면 처음부터 다시 들어간다.
TEST(AnimationGraphMachineMemory_FailedEntryThenSkipped) {
    constexpr uint32 Transitions = 3;
    FailureScene scene(Transitions, true);
    REQUIRE(scene.started);
    AnimationGraphEventStep events{scene.random};
    AnimationGraphStep step;
    step.deltaSeconds = 0.125;
    step.events = &events;
    bool updated = false;
    uint64 kept = 0;
    for (uint64 attempt = 1; attempt < MaxAttempts && !updated; ++attempt) {
        scene.failing.DisableFailure();
        AnimationGraphInstance instance(scene.failing);
        REQUIRE(instance.Initialize(scene.binding));
        scene.Set(scene.weight, 1.0f);
        REQUIRE(instance.SetParameters(scene.values.View()));
        scene.failing.FailOnAttempt(attempt);
        updated = instance.Update(step).IsOk();
        scene.failing.DisableFailure();
        if (updated || instance.StateChanges().IsEmpty()) {
            continue;
        }

        ++kept;
        scene.Set(scene.weight, 0.0f);
        REQUIRE(instance.SetParameters(scene.values.View()) && instance.Update(step));
        scene.Set(scene.weight, 1.0f);
        REQUIRE(instance.SetParameters(scene.values.View()) && instance.Update(step));
        const Span<const AnimationStateChange> changes = instance.StateChanges();
        REQUIRE(changes.Size() == Transitions + 1);
        CHECK(changes[0].previous.IsNone() && changes[0].next == scene.N("A"));
    }

    CHECK(updated && kept > 0);
}

void FailedEvaluationChangesNothing(FailureScene& scene) noexcept {
    REQUIRE(scene.started);
    bool evaluated = false;
    uint64 failures = 0;
    for (uint64 attempt = 1; attempt < MaxAttempts && !evaluated; ++attempt) {
        scene.failing.DisableFailure();
        AnimationGraphInstance instance(scene.failing);
        REQUIRE(instance.Initialize(scene.binding));
        AnimationGraphStep step;
        step.deltaSeconds = 0.125;
        // 전이가 셋 쌓인 뒤에 평가한다.
        REQUIRE(instance.Update(step) && instance.Update(step) && instance.Update(step));
        scene.failing.FailOnAttempt(attempt);
        const auto result = instance.Evaluate(scene.clips.required, scene.pose, scene.poseChannels);
        scene.failing.DisableFailure();
        evaluated = result.IsOk();
        failures += evaluated ? 0 : 1;
        CHECK(evaluated || result.Error() == ErrorCode::OutOfMemory);
        CHECK(instance.Buffers().FreeCount() == instance.Buffers().Count());
        // 다시 평가하면 된다.
        REQUIRE(instance.Evaluate(scene.clips.required, scene.pose, scene.poseChannels));
        const float x = scene.X();
        CHECK(Near(scene.poseChannels.curves.Get(scene.N("Smile")), x, PlayTolerance));
        CHECK(x > 1.0f && x < 5.0f);
    }

    CHECK(evaluated && failures > 0);
}

TEST(AnimationGraphMachineMemory_FailedEvaluationChangesNothing) {
    FailureScene plain;
    FailedEvaluationChangesNothing(plain);
    FailureScene graphs(1, false, true);
    FailedEvaluationChangesNothing(graphs);
}

void StopsAllocatingAfterAWhile(FailureScene& scene) noexcept {
    constexpr uint32 WarmUpdates = 64;
    constexpr uint32 Updates = 64;
    REQUIRE(scene.started);
    AnimationGraphInstance instance(scene.failing);
    REQUIRE(instance.Initialize(scene.binding));
    AnimationGraphEventStep events{scene.random};
    AnimationGraphStep step;
    step.deltaSeconds = 0.0625;
    step.events = &events;
    const auto runs = [&]() noexcept {
        const bool ran = instance.Update(step) &&
                         instance.Evaluate(scene.clips.required, scene.pose, scene.poseChannels);
        instance.ClearInertialRequests();
        return ran;
    };
    for (uint32 update = 0; update < WarmUpdates; ++update) {
        REQUIRE(runs());
    }

    scene.failing.FailFromAttempt(1);
    for (uint32 update = 0; update < Updates; ++update) {
        CHECK(runs());
    }

    CHECK(scene.failing.Attempts() == 0);
    scene.failing.DisableFailure();
}

TEST(AnimationGraphMachineMemory_StopsAllocatingAfterAWhile) {
    FailureScene plain;
    StopsAllocatingAfterAWhile(plain);
    // 같은 전이가 여러 번 쌓인다.
    FailureScene graphs(1, false, true);
    StopsAllocatingAfterAWhile(graphs);
}

} // namespace animation_graph_machine_memory_tests
