#include "AnimationGraphUnit.h"

#include <AnimationGraph/AnimationBlendPlayback.h>
#include <AnimationGraph/AnimationClipPlayback.h>
#include <AnimationGraph/AnimationGraphInstance.h>
#include <AnimationGraph/AnimationUpdateContext.h>
#include <Base/Compiler.h>
#include <Core/Assert.h>
#include <Core/Hash/TypeHash.h>

namespace rocks {

double AnimationUpdateContext::DeltaSeconds() const noexcept {
    return unit_.Instance().step_.deltaSeconds;
}

double AnimationUpdateContext::WorldSeconds() const noexcept {
    return unit_.Instance().step_.worldSeconds;
}

bool AnimationUpdateContext::IsRestarted() const noexcept {
    return unit_.IsRestarted(node_);
}

float AnimationUpdateContext::Weight() const noexcept {
    return unit_.Record(node_).weight;
}

float AnimationUpdateContext::RootMotionWeight() const noexcept {
    return unit_.Record(node_).rootMotion;
}

bool AnimationUpdateContext::IsInactive() const noexcept {
    return unit_.Record(node_).inactive;
}

int32 AnimationUpdateContext::Lod() const noexcept {
    return unit_.Instance().step_.lod;
}

AnimationValueSlot AnimationUpdateContext::Value(uint32 index) const noexcept {
    return unit_.Values().Value(unit_.Program().Poses()[node_].inputs[index]);
}

float AnimationUpdateContext::PoseCurve(Name name) const noexcept {
    return unit_.Instance().poseCurves_.Get(name);
}

void AnimationUpdateContext::ReportInvalid() noexcept {
    unit_.Values().ReportInvalid();
}

RandomStream AnimationUpdateContext::MakeRandomStream() const noexcept {
    return RandomStream(HashCombine(unit_.RandomSeed(), node_));
}

uint32 AnimationUpdateContext::PoseCount() const noexcept {
    return static_cast<uint32>(unit_.Program().Poses()[node_].poses.Size());
}

const AnimationGraphBinding& AnimationUpdateContext::Binding() const noexcept {
    return unit_.Binding();
}

const AnimationCompositionPlayer* AnimationUpdateContext::Compositions() const noexcept {
    return unit_.Instance().step_.compositions;
}

Result<void> AnimationUpdateContext::ShareSlot(Name slot) noexcept {
    return unit_.Instance().nextSlotShares_.TryPushBack(
        AnimationGraphSlotShare{slot, RootMotionWeight()});
}

Result<void>
AnimationUpdateContext::RequestInertialBlend(const AnimationInertialRequest& request) noexcept {
    return unit_.RequestInertialBlend(node_, request);
}

void AnimationUpdateContext::ReportCompositionInertia() noexcept {
    unit_.Instance().nextCompositionInertia_ = true;
}

void AnimationUpdateContext::UpdatePose(uint32 index, float weight,
                                        const AnimationPoseUpdate& options) noexcept {
    unit_.RequestPose(unit_.Record(node_), unit_.Program().Poses()[node_].poses[index], weight,
                      options);
}

void AnimationUpdateContext::ResetPose(uint32 index) noexcept {
    unit_.Record(unit_.Program().Poses()[node_].poses[index]).reset = true;
}

bool AnimationUpdateContext::StatesRemainingTime() const noexcept {
    const AnimationGraphProgram& program = unit_.Program();
    return program.PoseFunctions(program.Poses()[node_]).countsForRemainingTime != nullptr;
}

Optional<double>
AnimationUpdateContext::MovedSeconds(const AnimationClipPlayback& playback) const noexcept {
#if ROCKS_WITH_EDITOR_DATA
    if (playback.movesAt_ == unit_.Instance().update_) {
        return playback.movedSeconds_;
    }
#else
    (void)playback;
#endif
    return {};
}

template <typename T>
void AnimationUpdateContext::BeginRequest(T& playback) noexcept {
    ROCKS_ASSERT(playback.requested_ != unit_.Instance().update_);
    // 쓰이지 않다가 다시 쓰이면 다 들어온 적이 없는 재생이다.
    if (playback.requested_ < unit_.Instance().succeeded_) {
        playback.sync_.wasFull = false;
    }

    playback.requested_ = unit_.Instance().update_;
}

Result<void> AnimationUpdateContext::Play(AnimationClipPlayback& playback,
                                          const AnimationClipPlayStep& step) noexcept {
    ROCKS_ASSERT(StatesRemainingTime());
    BeginRequest(playback);
    playback.Request(step);
    return unit_.Instance().playbacks_.TryPushBack(
        AnimationPlaybackRecord{&playback, nullptr, &unit_, node_});
}

Result<void> AnimationUpdateContext::Play(AnimationBlendPlayback& playback,
                                          const AnimationBlendPlayStep& step) noexcept {
    ROCKS_ASSERT(StatesRemainingTime());
    BeginRequest(playback);
    playback.Request(step);
    return unit_.Instance().playbacks_.TryPushBack(
        AnimationPlaybackRecord{nullptr, &playback, &unit_, node_});
}

Result<void> AnimationUpdateContext::Sample(AnimationClipPlayback& playback,
                                            const AnimationClipSampleStep& step) noexcept {
    BeginRequest(playback);
    playback.Request(step, IsRestarted());
    return unit_.Instance().playbacks_.TryPushBack(
        AnimationPlaybackRecord{&playback, nullptr, &unit_, node_});
}

Result<void> AnimationUpdateContext::Sample(AnimationBlendPlayback& playback,
                                            const AnimationBlendSampleStep& step) noexcept {
    BeginRequest(playback);
    playback.Request(step, IsRestarted());
    return unit_.Instance().playbacks_.TryPushBack(
        AnimationPlaybackRecord{nullptr, &playback, &unit_, node_});
}

} // namespace rocks
