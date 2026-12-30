#include "AnimationGraphUnit.h"
#include "AnimationPath.h"

#include <AnimationGraph/AnimationGraphInstance.h>
#include <AnimationRuntime/CurveBlend.h>
#include <AnimationRuntime/PoseSkeleton.h>
#include <Core/Assert.h>
#include <Core/Hash/TypeHash.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>

// 부르는 노드와 입력 pose가 실행 단위 사이를 잇는 부분이다(Docs/Design/AnimationGraph
// 19.5–19.7절).
namespace rocks {

namespace animation_graph_calls {

// 이름의 번호는 프로세스마다 달라서 글자를 섞는다.
Result<uint64> SeedOf(uint64 outer, NamePool& names, Name name) noexcept {
    auto text = names.Acquire(name);
    return text ? Result<uint64>::Success(
                      HashCombine(outer, HashStringBytesIgnoringAsciiCase(text.Value().View())))
                : Result<uint64>::Failure(text.Error());
}

} // namespace animation_graph_calls

// --- 수명 ---

Result<void> AnimationGraphUnit::InitializePaths() noexcept {
    NamePool& names = Program().Names();
    if (outer_ != nullptr) {
        const AnimationCallNode& call =
            outer_->Program().Calls()[outer_->Program().Poses()[outerNode_].boundary];
        auto path = JoinAnimationPath(names, allocator_, outer_->path_, call.settings->name);
        if (!path) {
            return Result<void>::Failure(path.Error());
        }

        path_ = path.Value();
        if (auto matched = MatchCall(call); !matched) {
            return matched;
        }
    }

    for (const AnimationMachineNode& machine : Program().Machines()) {
        auto path = JoinAnimationPath(names, allocator_, path_, machine.name);
        if (!path) {
            return Result<void>::Failure(path.Error());
        }

        if (auto added = machinePaths_.TryPushBack(path.Value()); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<void> AnimationGraphUnit::MatchCall(const AnimationCallNode& call) noexcept {
    const Span<const uint32> poses = outer_->Program().Poses()[call.pose].poses;
    // 연결할 때 이름이 모두 있는 것을 확인했다.
    for (const AnimationInputPoseNode& input : Program().InputPoses()) {
        usize index = 0;
        while (!(call.settings->inputs[index] == input.name)) {
            ++index;
        }

        if (auto added = outerInputs_.TryPushBack(uint32(poses[index])); !added) {
            return added;
        }
    }

    for (const AnimationCallValue& value : call.settings->parameters) {
        if (auto added = outerParameters_.TryPushBack(Program().FindParameter(value.name));
            !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<void> AnimationGraphUnit::InitializeCalls() noexcept {
    for (const AnimationCallNode& node : Program().Calls()) {
        auto made = MakeCalled(node, binding_->Graphs()[node.settings->graph], 0);
        if (!made) {
            return Result<void>::Failure(made.Error());
        }

        Call call;
        call.unit = Move(made.Value());
        if (auto added = calls_.TryPushBack(Move(call)); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<UniquePtr<AnimationGraphUnit>>
AnimationGraphUnit::MakeCalled(const AnimationCallNode& call,
                               SharedPtr<const AnimationGraphBinding> graph,
                               uint32 changes) noexcept {
    using Made = Result<UniquePtr<AnimationGraphUnit>>;
    auto seed = animation_graph_calls::SeedOf(randomSeed_, Program().Names(), call.settings->name);
    if (!seed) {
        return Made::Failure(seed.Error());
    }

    auto unit = UniquePtr<AnimationGraphUnit>::TryMake(allocator_, allocator_, instance_);
    if (!unit) {
        return unit;
    }

    unit.Value()->SetCaller(*this, call.pose);
    // 바꾼 레이어의 무작위 재생이 앞의 것과 같은 순서로 되풀이되지 않게 한다.
    const uint64 ownSeed = changes == 0 ? seed.Value() : HashCombine(seed.Value(), changes);
    if (auto ready = unit.Value()->Initialize(Move(graph), ownSeed); !ready) {
        return Made::Failure(ready.Error());
    }

    return unit;
}

bool AnimationGraphUnit::UsesComponentInertia() const noexcept {
    const AnimationGraphProgram& program = Program();
    if (program.UsesComponentInertia()) {
        return true;
    }

    for (usize index = 0; index < calls_.Size(); ++index) {
        if (program.Calls()[index].reachesOutput && calls_[index].unit->UsesComponentInertia()) {
            return true;
        }
    }

    return false;
}

// --- 갱신 ---

Result<void> AnimationGraphUnit::UpdateCall(uint32 node) noexcept {
    if (auto blended = BlendLayer(node); !blended) {
        return blended;
    }

    const AnimationPoseNode& pose = Program().Poses()[node];
    values_.EvaluateInputs(pose);
    AnimationGraphUnit& called = Called(pose);
    for (usize index = 0; index < pose.inputs.Size(); ++index) {
        called.values_.SetParameter(called.outerParameters_[index],
                                    values_.Value(pose.inputs[index]));
    }

    return called.Update(records_[node]);
}

void AnimationGraphUnit::PassRemainingTime() noexcept {
    if (outer_ == nullptr) {
        return;
    }

    AnimationPoseRecord& caller = outer_->records_[outerNode_];
    if (caller.updated != instance_.update_) {
        return;
    }

    caller.remaining = AnimationRemainingTime();
    caller.remainingWeight = 0.0f;
    for (const uint32 player : Program().Players()) {
        const AnimationPoseRecord& record = records_[player];
        const float weight = PlayerWeight(player);
        if (record.updated == instance_.update_ && weight > caller.remainingWeight) {
            caller.remaining = record.remaining;
            caller.remainingWeight = weight;
        }
    }
}

// --- 관성 요청 ---

Result<void>
AnimationGraphUnit::RequestInertialBlend(uint32 from,
                                         const AnimationInertialRequest& request) noexcept {
    // 보이지 않는 노드의 변화로 보이는 자세를 섞지 않는다.
    if (!IsEvaluated(from)) {
        return Result<void>::Success();
    }

    // 단위를 넘어도 번호 하나를 쓴다. 저장한 pose에서 갈라진 길이 모두 남는다.
    ++instance_.inertialRequestCount_;
    const uint64 number = instance_.inertialRequestCount_;
    AnimationGraphUnit* unit = this;
    uint32 node = from;
    while (true) {
        unit->records_[node].inertialRequest = number;
        if (auto raised = unit->RaiseInertialRequest(node, request); !raised) {
            return raised;
        }

        if (unit->records_[0].inertialRequest != number) {
            return Result<void>::Success();
        }

        if (unit->outer_ == nullptr) {
            return instance_.AddInertialRequest(request);
        }

        node = unit->outerNode_;
        unit = unit->outer_;
    }
}

Result<bool>
AnimationGraphUnit::RaiseThroughCall(uint32 node,
                                     const AnimationInertialRequest& request) noexcept {
    const uint64 number = instance_.inertialRequestCount_;
    AnimationGraphUnit& called = Called(Program().Poses()[node]);
    const Span<const AnimationInputPoseNode> inputs = called.Program().InputPoses();
    bool reaches = false;
    uint32 last = 0;
    for (usize index = 0; index < inputs.Size(); ++index) {
        const uint32 input = inputs[index].pose;
        if (records_[called.outerInputs_[index]].inertialRequest == number &&
            called.IsEvaluated(input)) {
            called.records_[input].inertialRequest = number;
            reaches = true;
            // 번호가 커지는 순서다. 가장 뒤의 입력에서 한 번만 올라간다.
            last = input;
        }
    }

    if (!reaches) {
        return Result<bool>::Success(false);
    }

    if (auto raised = called.RaiseInertialRequest(last, request); !raised) {
        return Result<bool>::Failure(raised.Error());
    }

    return Result<bool>::Success(called.records_[0].inertialRequest == number);
}

// --- 평가 ---

Result<void>
AnimationGraphUnit::EvaluateInputPose(const AnimationPoseNode& pose, AnimationPoseRecord& record,
                                      const RequiredBones& required,
                                      const AnimationGraphEvaluation& options) noexcept {
    if (outer_ != nullptr) {
        // 바깥 입력이 부르는 노드에 줄 몫을 넘겨받는다.
        AnimationPoseRecord& input = outer_->records_[outerInputs_[pose.boundary]];
        ROCKS_ASSERT(!input.taken);
        input.taken = true;
        record.output = input.output;
        return Result<void>::Success();
    }

    auto buffer = instance_.buffers_.Acquire(binding_->Bones().BoneCount());
    if (!buffer) {
        return Result<void>::Failure(buffer.Error());
    }

    record.output = buffer.Value();
    AnimationPoseBuffer& output = instance_.buffers_.Buffer(record.output);
    const AnimationGraphInput& input = options.input;
    if (input.local.IsEmpty()) {
        // 부르는 그래프도 고칠 자세도 없다.
        ResetToReferencePose(binding_->Bones(), required.Evaluate(), output.Local());
        return Result<void>::Success();
    }

    ROCKS_ASSERT(input.local.Size() == binding_->Bones().BoneCount());
    for (const uint16 bone : required.Evaluate()) {
        output.Local()[bone] = input.local[bone];
    }

    if (input.channels == nullptr) {
        return Result<void>::Success();
    }

    // 주는 쪽은 더 많은 본을 계산했을 수 있다.
    if (auto copied = output.Channels().attributes.TryAssign(input.channels->attributes, required);
        !copied) {
        return copied;
    }

    return options.evaluatesCurves
               ? OverrideCurves(output.Channels().curves, input.channels->curves)
               : Result<void>::Success();
}

} // namespace rocks
