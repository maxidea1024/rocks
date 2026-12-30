#include "AnimationGraphUnit.h"

#include <AnimationGraph/AnimationBlendPlayback.h>
#include <AnimationGraph/AnimationClipPlayback.h>
#include <AnimationGraph/AnimationEvaluateContext.h>
#include <AnimationGraph/AnimationGraphInstance.h>
#include <AnimationRuntime/Attributes/AnimationAttributeBlend.h>
#include <AnimationRuntime/Attributes/ClipAttributeEvaluation.h>
#include <AnimationRuntime/Blend/AnimationBlendEvaluation.h>
#include <AnimationRuntime/CurveBlend.h>
#include <AnimationRuntime/PoseBlend.h>
#include <AnimationRuntime/PoseSkeleton.h>
#include <AnimationRuntime/RequiredBones.h>
#include <AnimationRuntime/SharedAnimationClipEvaluation.h>
#include <Core/Assert.h>

namespace rocks {

const PoseSkeleton& AnimationEvaluateContext::Bones() const noexcept {
    return unit_.Binding().Bones();
}

const RequiredBones& AnimationEvaluateContext::Required() const noexcept {
    return required_;
}

const AnimationGraphBinding& AnimationEvaluateContext::Binding() const noexcept {
    return unit_.Binding();
}

AnimationPoseSpace AnimationEvaluateContext::Space() const noexcept {
    return unit_.Program().Poses()[node_].space;
}

AnimationPoseSpace AnimationEvaluateContext::InputSpace(uint32 index) const noexcept {
    return unit_.Program().Poses()[InputNode(index)].space;
}

bool AnimationEvaluateContext::LocksRoot() const noexcept {
    return unit_.Instance().step_.lockRoot;
}

bool AnimationEvaluateContext::LocksSlotRoot() const noexcept {
    return unit_.Instance().step_.lockSlotRoot;
}

const AnimationGraphEvaluation& AnimationEvaluateContext::Options() const noexcept {
    return options_;
}

void AnimationEvaluateContext::ReportInvalid() noexcept {
    unit_.Values().ReportInvalid();
}

bool AnimationEvaluateContext::IsInputEvaluated(uint32 index) const noexcept {
    return unit_.IsEvaluated(InputNode(index));
}

const AnimationPoseBuffer& AnimationEvaluateContext::Input(uint32 index) const noexcept {
    const uint32 input = InputNode(index);
    ROCKS_ASSERT(unit_.IsEvaluated(input) && !unit_.Record(input).taken);
    return unit_.Instance().buffers_.Buffer(unit_.Record(input).output);
}

Result<AnimationPoseBuffer*> AnimationEvaluateContext::TakeInput(uint32 index) noexcept {
    using Output = Result<AnimationPoseBuffer*>;
    const AnimationPoseBuffer& input = Input(index);
    AnimationPoseRecord& record = unit_.Record(InputNode(index));
    AnimationPoseBufferPool& buffers = unit_.Instance().buffers_;
    if (buffers.Readers(record.output) == 1) {
        record.taken = true;
        return Output::Success(SetOutput(record.output));
    }

    // 다른 노드도 이 자세를 읽는다.
    auto output = NewOutput();
    if (!output) {
        return output;
    }

    if (auto copied = output.Value()->Channels().TryAssign(input.Channels()); !copied) {
        return Output::Failure(copied.Error());
    }

    const Span<Transform3f> local = output.Value()->Local();
    for (const uint16 bone : required_.Evaluate()) {
        local[bone] = input.Local()[bone];
    }

    record.taken = true;
    buffers.Release(record.output);
    return output;
}

Result<AnimationPoseBuffer*> AnimationEvaluateContext::NewOutput() noexcept {
    auto buffer = unit_.Instance().buffers_.Acquire(Bones().BoneCount());
    return buffer ? Result<AnimationPoseBuffer*>::Success(SetOutput(buffer.Value()))
                  : Result<AnimationPoseBuffer*>::Failure(buffer.Error());
}

Result<void> AnimationEvaluateContext::Evaluate(const AnimationClipPlayback& playback) noexcept {
    auto output = NewOutput();
    return output ? EvaluateTo(playback, *output.Value()) : Result<void>::Failure(output.Error());
}

Result<void> AnimationEvaluateContext::Evaluate(const AnimationClipPlayback& first,
                                                const AnimationClipPlayback& second,
                                                float weightOfFirst) noexcept {
    ROCKS_ASSERT(weightOfFirst >= 0.0f && weightOfFirst <= 1.0f);
    auto output = NewOutput();
    if (!output) {
        return Result<void>::Failure(output.Error());
    }

    if (auto evaluated = EvaluateTo(first, *output.Value()); !evaluated) {
        return evaluated;
    }

    // 실패하면 인스턴스가 모든 버퍼를 놓는다.
    AnimationPoseBufferPool& buffers = unit_.Instance().buffers_;
    auto acquired = buffers.Acquire(Bones().BoneCount());
    if (!acquired) {
        return Result<void>::Failure(acquired.Error());
    }

    AnimationPoseBuffer& other = buffers.Buffer(acquired.Value());
    if (auto evaluated = EvaluateTo(second, other); !evaluated) {
        return evaluated;
    }

    AnimationPoseBuffer& result = *output.Value();
    BlendTwoPoses(result.Local(), other.Local(), weightOfFirst, required_.Evaluate(),
                  result.Local());
    const float weightOfSecond = 1.0f - weightOfFirst;
    PoseChannels& channels = result.Channels();
    if (auto blended = LerpCurvesTo(channels.curves, other.Channels().curves, weightOfSecond);
        !blended) {
        return blended;
    }

    auto blended =
        BlendAnimationAttributes(channels.attributes, other.Channels().attributes, weightOfSecond);
    buffers.Release(acquired.Value());
    return blended;
}

Result<void> AnimationEvaluateContext::EvaluateTo(const AnimationClipPlayback& playback,
                                                  AnimationPoseBuffer& out) noexcept {
    ROCKS_ASSERT(playback.HasStarted());
    if (auto sized = unit_.Instance().SizeWorkPose(unit_.Instance().component_); !sized) {
        return sized;
    }

    if (auto sized = unit_.Instance().SizeWorkPose(unit_.Instance().baseLocal_); !sized) {
        return sized;
    }

    const Span<const SharedAnimationClip> clips = Binding().Data().clips.View();
    EvaluateSharedAnimationClip(Bones(), required_, clips, Binding().Clips(), playback.Clip(),
                                playback.Seconds(), LocksRoot(), out.Local(),
                                unit_.Instance().component_.View(),
                                unit_.Instance().baseLocal_.View());
    PoseChannels& channels = out.Channels();
    PoseChannels& baseChannels = unit_.Instance().baseChannels_;
    if (auto evaluated = EvaluateSharedAnimationClipAttributes(
            required_, clips, Binding().Clips(), playback.Clip(), playback.Seconds(),
            options_.attributeModes, channels.attributes, baseChannels.attributes);
        !evaluated) {
        return evaluated;
    }

    if (!options_.evaluatesCurves) {
        return Result<void>::Success();
    }

    return EvaluateSharedAnimationClipCurves(clips, Binding().Clips(), playback.Clip(),
                                             playback.Seconds(), channels.curves,
                                             baseChannels.curves);
}

Result<void> AnimationEvaluateContext::Evaluate(AnimationBlendPlayback& playback) noexcept {
    ROCKS_ASSERT(playback.HasStarted());
    auto output = NewOutput();
    if (!output) {
        return Result<void>::Failure(output.Error());
    }

    const AnimationBlendData& data = *Binding().Data().blends[playback.Blend()];
    const Span<const ClipBinding> clips = Binding().BlendClips(playback.Blend());
    EvaluateAnimationBlend(Bones(), required_, data, clips, playback.player_, LocksRoot(),
                           output.Value()->Local(), playback.scratch_);
    PoseChannels& channels = output.Value()->Channels();
    if (auto evaluated = EvaluateAnimationBlendAttributes(required_, data, clips, playback.player_,
                                                          options_.attributeModes,
                                                          channels.attributes, playback.scratch_);
        !evaluated) {
        return evaluated;
    }

    if (!options_.evaluatesCurves) {
        return Result<void>::Success();
    }

    return EvaluateAnimationBlendCurves(data, clips, playback.player_, channels.curves,
                                        playback.scratch_);
}

Result<Span<Transform3f>> AnimationEvaluateContext::WorkPose() noexcept {
    if (auto sized = unit_.Instance().SizeWorkPose(unit_.Instance().workPose_); !sized) {
        return Result<Span<Transform3f>>::Failure(sized.Error());
    }

    return Result<Span<Transform3f>>::Success(unit_.Instance().workPose_.View());
}

AnimationAttributeBlender& AnimationEvaluateContext::AttributeBlender() noexcept {
    return unit_.Instance().attributeBlender_;
}

uint32 AnimationEvaluateContext::InputNode(uint32 index) const noexcept {
    return unit_.Program().Poses()[node_].poses[index];
}

AnimationPoseBuffer* AnimationEvaluateContext::SetOutput(uint32 buffer) noexcept {
    ROCKS_ASSERT(!hasOutput_);
    hasOutput_ = true;
    unit_.Record(node_).output = buffer;
    return &unit_.Instance().buffers_.Buffer(buffer);
}

} // namespace rocks
