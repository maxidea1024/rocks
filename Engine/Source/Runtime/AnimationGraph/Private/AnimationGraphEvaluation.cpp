#include "AnimationGraphUnit.h"
#include "AnimationPoseCaptures.h"

#include <AnimationGraph/AnimationEvaluateContext.h>
#include <AnimationGraph/AnimationGraphInstance.h>
#include <AnimationRuntime/PoseBlend.h>
#include <AnimationRuntime/PoseSkeleton.h>
#include <Base/Compiler.h>
#include <Core/Assert.h>
#include <Core/Move.h>

// 인스턴스와 실행 단위의 평가다(Docs/Design/AnimationGraph 14.7절).
namespace rocks {

Result<void> AnimationGraphInstance::Evaluate(const RequiredBones& required, Pose& pose,
                                              PoseChannels& channels,
                                              const AnimationGraphEvaluation& options) noexcept {
#if ROCKS_WITH_EDITOR_DATA
    // 노드가 받는 isQuery로 정하지 않는다. 같은 전이 그래프를 되풀이하는 평가가 그 값을 켠다.
    if (captures_ && !options.isQuery) {
        captures_->Begin();
        auto evaluated = EvaluateGraph(required, pose, channels, options);
        captures_->End(evaluated.IsOk());
        if (captures_->IsEmpty()) {
            captures_.Reset();
        }

        return evaluated;
    }
#endif

    return EvaluateGraph(required, pose, channels, options);
}

Result<void>
AnimationGraphInstance::EvaluateGraph(const RequiredBones& required, Pose& pose,
                                      PoseChannels& channels,
                                      const AnimationGraphEvaluation& options) noexcept {
    ROCKS_ASSERT(unit_);
    const PoseSkeleton& bones = unit_->Binding().Bones();
    ROCKS_ASSERT(pose.Local().Size() == bones.BoneCount());
    if (status_ == Status::UpdateFailed) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    if (status_ == Status::NeverUpdated) {
        ResetToReferencePose(bones, required.Evaluate(), pose.Local());
        channels.Clear();
        return Result<void>::Success();
    }

    if (auto evaluated = unit_->EvaluateNodes(required, options); !evaluated) {
        buffers_.ReleaseAll();
        return evaluated;
    }

    // 부르는 쪽에 쓰다가 실패하지 않도록 할당하는 일을 먼저 한다.
    const uint32 output = unit_->Record(0).output;
    AnimationPoseBuffer& result = buffers_.Buffer(output);
    auto written = channels.TryAssign(result.Channels());
    if (written) {
        const Span<Transform3f> out = pose.Local();
        for (const uint16 bone : required.Evaluate()) {
            out[bone] = result.Local()[bone];
        }

        NormalizePoseRotations(required.Evaluate(), out);
        if (!options.isQuery) {
            // 버퍼는 앞 평가의 커브 자리를 이어받는다.
            CurveSet previous = Move(poseCurves_);
            poseCurves_ = Move(result.Channels().curves);
            result.Channels().curves = Move(previous);
        }
    }

    buffers_.Release(output);
    return written;
}

Result<void> AnimationGraphInstance::SizeWorkPose(Array<Transform3f>& pose) noexcept {
    return pose.TryResize(unit_->Binding().Bones().BoneCount());
}

bool AnimationGraphUnit::IsEvaluated(uint32 node) const noexcept {
    return records_[node].requested == instance_.update_ && records_[node].evaluate;
}

void AnimationGraphUnit::CountReaders() noexcept {
    const Span<const AnimationPoseNode> poses = Program().Poses();
    for (AnimationPoseRecord& record : records_) {
        record.readers = 0;
    }

    for (uint32 node = 0; node < poses.Size(); ++node) {
        if (poses[node].kind == AnimationNodeKind::UsePose && IsEvaluated(node)) {
            ++records_[poses[node].poses[0]].readers;
        }
    }
}

Result<void> AnimationGraphUnit::EvaluateNodes(const RequiredBones& required,
                                               const AnimationGraphEvaluation& options) noexcept {
    CountReaders();
    const Span<const AnimationPoseNode> poses = Program().Poses();
    // 주는 노드가 뒤에 있으므로 차례가 오면 입력의 결과가 모두 있다. 전이 그래프의 노드는 떠나는
    // 자세가 정해진 뒤에 상태 기계가 평가한다(AnimationTransitionStack).
    for (uint32 node = static_cast<uint32>(records_.Size()); node > 0; --node) {
        if (poses[node - 1].transition != NoAnimationTransition || !IsEvaluated(node - 1)) {
            continue;
        }

        if (auto evaluated = EvaluateNode(node - 1, required, options); !evaluated) {
            return evaluated;
        }
    }

    return Result<void>::Success();
}

Result<void> AnimationGraphUnit::EvaluateNode(uint32 node, const RequiredBones& required,
                                              const AnimationGraphEvaluation& options) noexcept {
    auto produced = ProduceNode(node, required, options);
    if (produced) {
        CapturePose(node, required);
    }

    return produced;
}

void AnimationGraphUnit::CapturePose([[maybe_unused]] uint32 node,
                                     [[maybe_unused]] const RequiredBones& required) noexcept {
#if ROCKS_WITH_EDITOR_DATA
    AnimationPoseCaptures* const captures = instance_.captures_.Get();
    if (captures == nullptr || !captures->IsCapturing()) {
        return;
    }

    captures->Capture({.graph = path_, .program = binding_->Data().programHash, .node = node},
                      Program().Poses()[node].space, binding_->Bones(), required.Evaluate(),
                      instance_.buffers_.Buffer(records_[node].output));
#endif
}

Result<void> AnimationGraphUnit::ProduceNode(uint32 node, const RequiredBones& required,
                                             const AnimationGraphEvaluation& options) noexcept {
    const AnimationPoseNode& pose = Program().Poses()[node];
    AnimationPoseRecord& record = records_[node];
    record.taken = false;
    if (pose.kind == AnimationNodeKind::InputPose) {
        return EvaluateInputPose(pose, record, required, options);
    }

    if (pose.kind == AnimationNodeKind::CallGraph) {
        AnimationGraphUnit& called = Called(pose);
        if (auto evaluated = called.EvaluateNodes(required, options); !evaluated) {
            return evaluated;
        }

        record.output = called.records_[0].output;
        ReleaseInputs(pose);
        return Result<void>::Success();
    }

    if (!HasAnimationPoseFunctions(pose.kind)) {
        // 입력의 버퍼를 그대로 결과로 넘긴다.
        record.output = records_[pose.poses[0]].output;
        if (pose.kind == AnimationNodeKind::SavePose) {
            // 하나는 저장 노드가 받은 것을 넘긴다.
            instance_.buffers_.AddReaders(record.output, record.readers - 1);
        }

        return Result<void>::Success();
    }

    AnimationEvaluateContext context(*this, required, options, node);
    auto evaluated =
        Program().PoseFunctions(pose).evaluate(context, binding_->NodeData(node), State(pose));
    if (!evaluated) {
        return evaluated;
    }

    ROCKS_ASSERT(context.hasOutput_);
    ReleaseInputs(pose);
    return Result<void>::Success();
}

void AnimationGraphUnit::ReleaseInputs(const AnimationPoseNode& pose) noexcept {
    for (const uint32 input : pose.poses) {
        if (IsEvaluated(input) && !records_[input].taken) {
            instance_.buffers_.Release(records_[input].output);
        }
    }
}

} // namespace rocks
