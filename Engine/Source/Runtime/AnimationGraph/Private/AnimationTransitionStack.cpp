#include "AnimationTransitionStack.h"

#include <AnimationGraph/AnimationEvaluateContext.h>
#include <AnimationGraph/AnimationGraphInstance.h>
#include <Core/Assert.h>

namespace rocks {

void AnimationTransitionStack::Start(uint32 input) noexcept {
    ROCKS_ASSERT(current_ == NoBuffer && context_.IsInputEvaluated(input));
    AnimationGraphInstance& instance = context_.instance_;
    current_ = instance.records_[context_.InputNode(input)].output;
    // 입력이 갖던 것은 상태 기계 노드의 평가가 끝날 때 놓는다. 뒤의 전이도 같은 입력을 읽을 수
    // 있다.
    instance.buffers_.AddReaders(current_, 1);
}

Result<AnimationTransitionStack::Blend> AnimationTransitionStack::BeginBlend() noexcept {
    ROCKS_ASSERT(current_ != NoBuffer && next_ == NoBuffer);
    AnimationPoseBufferPool& buffers = context_.instance_.buffers_;
    next_ = current_;
    if (buffers.Readers(current_) != 1) {
        auto acquired = buffers.Acquire(context_.Bones().BoneCount());
        if (!acquired) {
            return Result<Blend>::Failure(acquired.Error());
        }

        next_ = acquired.Value();
    }

    return Result<Blend>::Success(Blend{&buffers.Buffer(current_), &buffers.Buffer(next_)});
}

void AnimationTransitionStack::EndBlend() noexcept {
    ROCKS_ASSERT(next_ != NoBuffer);
    if (next_ != current_) {
        Replace(next_);
    }

    next_ = NoBuffer;
}

Result<void> AnimationTransitionStack::EvaluateGraph(const AnimationMachineTransition& transition,
                                                     uint32 target, bool repeats) noexcept {
    AnimationGraphInstance& instance = context_.instance_;
    const Span<const AnimationPoseNode> poses = instance.Program().Poses();
    AnimationGraphEvaluation options = context_.options_;
    if (repeats) {
        options.isQuery = true;
        KeepSavedPoses(transition);
    }

    // 주는 노드가 뒤에 있다.
    for (usize index = transition.nodes.Size(); index > 0; --index) {
        const uint32 node = transition.nodes[index - 1];
        if (!instance.IsEvaluated(node)) {
            continue;
        }

        if (poses[node].kind == AnimationNodeKind::TransitionSource) {
            Share(node, current_);
        } else if (poses[node].kind == AnimationNodeKind::TransitionTarget) {
            ROCKS_ASSERT(context_.IsInputEvaluated(target));
            Share(node, instance.records_[context_.InputNode(target)].output);
        } else if (auto evaluated = instance.EvaluateNode(node, context_.required_, options);
                   !evaluated) {
            return evaluated;
        }
    }

    const uint32 result = context_.InputNode(transition.input);
    ROCKS_ASSERT(instance.IsEvaluated(result));
    instance.records_[result].taken = true;
    Replace(instance.records_[result].output);
    return Result<void>::Success();
}

void AnimationTransitionStack::Finish() noexcept {
    ROCKS_ASSERT(current_ != NoBuffer && next_ == NoBuffer);
    context_.SetOutput(current_);
    current_ = NoBuffer;
}

void AnimationTransitionStack::Share(uint32 node, uint32 buffer) noexcept {
    ROCKS_ASSERT(buffer != NoBuffer);
    AnimationGraphInstance& instance = context_.instance_;
    AnimationPoseRecord& record = instance.records_[node];
    record.taken = false;
    record.output = buffer;
    instance.buffers_.AddReaders(buffer, 1);
}

void AnimationTransitionStack::KeepSavedPoses(
    const AnimationMachineTransition& transition) noexcept {
    AnimationGraphInstance& instance = context_.instance_;
    const Span<const AnimationPoseNode> poses = instance.Program().Poses();
    for (const uint32 node : transition.nodes) {
        if (poses[node].kind != AnimationNodeKind::UsePose || !instance.IsEvaluated(node)) {
            continue;
        }

        const uint32 saved = poses[node].poses[0];
        if (poses[saved].transition == NoAnimationTransition) {
            instance.buffers_.AddReaders(instance.records_[saved].output, 1);
        }
    }
}

void AnimationTransitionStack::Replace(uint32 buffer) noexcept {
    if (current_ != NoBuffer) {
        context_.instance_.buffers_.Release(current_);
    }

    current_ = buffer;
}

} // namespace rocks
