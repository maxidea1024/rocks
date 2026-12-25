#include <AnimationGraph/AnimationBlendPlayback.h>
#include <AnimationGraph/AnimationClipPlayback.h>
#include <AnimationGraph/AnimationGraphInstance.h>
#include <AnimationGraph/AnimationUpdateContext.h>
#include <Core/Assert.h>
#include <Core/Hash/TypeHash.h>

namespace rocks {

double AnimationUpdateContext::DeltaSeconds() const noexcept {
    return instance_.step_.deltaSeconds;
}

bool AnimationUpdateContext::IsRestarted() const noexcept {
    return instance_.IsRestarted(node_);
}

float AnimationUpdateContext::Weight() const noexcept {
    return instance_.records_[node_].weight;
}

float AnimationUpdateContext::RootMotionWeight() const noexcept {
    return instance_.records_[node_].rootMotion;
}

bool AnimationUpdateContext::IsInactive() const noexcept {
    return instance_.records_[node_].inactive;
}

int32 AnimationUpdateContext::Lod() const noexcept {
    return instance_.step_.lod;
}

AnimationValueSlot AnimationUpdateContext::Value(uint32 index) const noexcept {
    return instance_.values_.Value(instance_.Program().Poses()[node_].inputs[index]);
}

float AnimationUpdateContext::PoseCurve(Name name) const noexcept {
    return instance_.poseCurves_.Get(name);
}

void AnimationUpdateContext::ReportInvalid() noexcept {
    instance_.values_.ReportInvalid();
}

RandomStream AnimationUpdateContext::MakeRandomStream() const noexcept {
    return RandomStream(HashCombine(instance_.randomSeed_, node_));
}

uint32 AnimationUpdateContext::PoseCount() const noexcept {
    return static_cast<uint32>(instance_.Program().Poses()[node_].poses.Size());
}

const AnimationGraphBinding& AnimationUpdateContext::Binding() const noexcept {
    return *instance_.binding_;
}

const AnimationCompositionPlayer* AnimationUpdateContext::Compositions() const noexcept {
    return instance_.step_.compositions;
}

Result<void> AnimationUpdateContext::ShareSlot(Name slot) noexcept {
    return instance_.nextSlotShares_.TryPushBack(AnimationGraphSlotShare{slot, RootMotionWeight()});
}

Result<void>
AnimationUpdateContext::RequestInertialBlend(const AnimationInertialRequest& request) noexcept {
    return instance_.RequestInertialBlend(node_, request);
}

void AnimationUpdateContext::ReportCompositionInertia() noexcept {
    instance_.nextCompositionInertia_ = true;
}

void AnimationUpdateContext::UpdatePose(uint32 index, float weight,
                                        const AnimationPoseUpdate& options) noexcept {
    instance_.RequestPose(node_, instance_.Program().Poses()[node_].poses[index], weight, options);
}

void AnimationUpdateContext::ResetPose(uint32 index) noexcept {
    instance_.records_[instance_.Program().Poses()[node_].poses[index]].reset = true;
}

bool AnimationUpdateContext::StatesRemainingTime() const noexcept {
    const AnimationGraphProgram& program = instance_.Program();
    return program.PoseFunctions(program.Poses()[node_]).countsForRemainingTime != nullptr;
}

template <typename T>
void AnimationUpdateContext::BeginRequest(T& playback) noexcept {
    ROCKS_ASSERT(playback.requested_ != instance_.update_);
    // 쓰이지 않다가 다시 쓰이면 다 들어온 적이 없는 재생이다.
    if (playback.requested_ < instance_.succeeded_) {
        playback.sync_.wasFull = false;
    }

    playback.requested_ = instance_.update_;
}

Result<void> AnimationUpdateContext::Play(AnimationClipPlayback& playback,
                                          const AnimationClipPlayStep& step) noexcept {
    ROCKS_ASSERT(StatesRemainingTime());
    BeginRequest(playback);
    playback.Request(step);
    return instance_.playbacks_.TryPushBack(AnimationPlaybackRecord{&playback, nullptr, node_});
}

Result<void> AnimationUpdateContext::Play(AnimationBlendPlayback& playback,
                                          const AnimationBlendPlayStep& step) noexcept {
    ROCKS_ASSERT(StatesRemainingTime());
    BeginRequest(playback);
    playback.Request(step);
    return instance_.playbacks_.TryPushBack(AnimationPlaybackRecord{nullptr, &playback, node_});
}

Result<void> AnimationUpdateContext::Sample(AnimationClipPlayback& playback,
                                            const AnimationClipSampleStep& step) noexcept {
    BeginRequest(playback);
    playback.Request(step, IsRestarted());
    return instance_.playbacks_.TryPushBack(AnimationPlaybackRecord{&playback, nullptr, node_});
}

Result<void> AnimationUpdateContext::Sample(AnimationBlendPlayback& playback,
                                            const AnimationBlendSampleStep& step) noexcept {
    BeginRequest(playback);
    playback.Request(step, IsRestarted());
    return instance_.playbacks_.TryPushBack(AnimationPlaybackRecord{nullptr, &playback, node_});
}

} // namespace rocks
