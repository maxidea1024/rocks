#include <AnimationGraph/AnimationEvaluateContext.h>
#include <AnimationGraph/AnimationGraphInstance.h>
#include <AnimationRuntime/CurveBlend.h>
#include <AnimationRuntime/PoseBlend.h>
#include <AnimationRuntime/PoseSkeleton.h>
#include <Core/Assert.h>
#include <Core/Move.h>

// 인스턴스의 평가다(Docs/Design/AnimationGraph 14.7절).
namespace rocks {

Result<void> AnimationGraphInstance::Evaluate(const RequiredBones& required, Pose& pose,
                                              CurveSet& curves,
                                              const AnimationGraphEvaluation& options) noexcept {
    ROCKS_ASSERT(binding_);
    const PoseSkeleton& bones = binding_->Bones();
    ROCKS_ASSERT(pose.Local().Size() == bones.BoneCount());
    if (status_ == Status::UpdateFailed) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    if (status_ == Status::NeverUpdated) {
        ResetToReferencePose(bones, required.Evaluate(), pose.Local());
        curves.Clear();
        return Result<void>::Success();
    }

    if (auto evaluated = EvaluateNodes(required, options); !evaluated) {
        buffers_.ReleaseAll();
        return evaluated;
    }

    // 부르는 쪽에 쓰다가 실패하지 않도록 할당하는 일을 먼저 한다.
    AnimationPoseBuffer& result = buffers_.Buffer(records_[0].output);
    auto written = OverrideCurves(curves, result.Curves());
    if (written) {
        const Span<Transform3f> out = pose.Local();
        for (const uint16 bone : required.Evaluate()) {
            out[bone] = result.Local()[bone];
        }

        NormalizePoseRotations(required.Evaluate(), out);
        if (!options.isQuery) {
            // 버퍼는 앞 평가의 커브 자리를 이어받는다.
            CurveSet previous = Move(poseCurves_);
            poseCurves_ = Move(result.Curves());
            result.Curves() = Move(previous);
        }
    }

    buffers_.Release(records_[0].output);
    return written;
}

bool AnimationGraphInstance::IsEvaluated(uint32 node) const noexcept {
    return records_[node].requested == update_ && records_[node].evaluate;
}

void AnimationGraphInstance::CountReaders() noexcept {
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

Result<void>
AnimationGraphInstance::EvaluateNodes(const RequiredBones& required,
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

Result<void>
AnimationGraphInstance::EvaluateNode(uint32 node, const RequiredBones& required,
                                     const AnimationGraphEvaluation& options) noexcept {
    const AnimationPoseNode& pose = Program().Poses()[node];
    AnimationPoseRecord& record = records_[node];
    record.taken = false;
    if (!HasAnimationPoseFunctions(pose.kind)) {
        // 입력의 버퍼를 그대로 결과로 넘긴다.
        record.output = records_[pose.poses[0]].output;
        if (pose.kind == AnimationNodeKind::SavePose) {
            // 하나는 저장 노드가 받은 것을 넘긴다.
            buffers_.AddReaders(record.output, record.readers - 1);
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
    // 읽지 않은 입력도 놓는다.
    for (const uint32 input : pose.poses) {
        if (IsEvaluated(input) && !records_[input].taken) {
            buffers_.Release(records_[input].output);
        }
    }

    return Result<void>::Success();
}

Result<void> AnimationGraphInstance::SizeWorkPose(Array<Transform3f>& pose) noexcept {
    return pose.TryResize(binding_->Bones().BoneCount());
}

} // namespace rocks
