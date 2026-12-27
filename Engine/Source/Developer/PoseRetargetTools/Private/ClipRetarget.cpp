#include <PoseRetargetTools/ClipRetarget.h>

#include "ClipKeyRecorder.h"
#include "ReferenceAdditive.h"

#include <AnimationRuntime/ClipBinding.h>
#include <AnimationRuntime/ClipEvaluation.h>
#include <AnimationRuntime/Pose.h>
#include <Core/Containers/Array.h>
#include <Core/Optional.h>
#include <Core/Time/FrameRate.h>
#include <PoseRetarget/RetargetCurve.h>
#include <PoseRetarget/RetargetInput.h>
#include <PoseRetarget/RetargetRunner.h>
#include <PoseRetargetTools/ClipRetargetRig.h>

namespace rocks {

namespace {

// 클립의 한 시간에서 원본 메시의 component pose와 커브를 구한다.
class SourceSampler {
public:
    SourceSampler(const ClipRetargetInput& input, Allocator& allocator) noexcept
        : rig_(*input.rig), playback_(*input.playback), binding_(*input.binding), pose_(allocator),
          component_(allocator), values_(allocator), curves_(allocator) {
    }

    Result<void> Prepare() noexcept {
        auto step = pose_.Reset(rig_.Source());
        if (step) {
            step = component_.TryResize(rig_.Source().BoneCount());
        }

        if (step) {
            step = values_.TryResize(playback_.curves.Size());
        }

        if (step) {
            step = curves_.TryResize(playback_.curves.Size());
        }

        return step;
    }

    void Sample(double seconds) noexcept {
        // 새 클립도 같은 루트 설정을 가지므로 여기서는 잠그지 않는다. 보간은 Linear다. Step은 초로
        // 바꾸며 생긴 반올림 때문에 앞 키를 읽을 수 있다.
        ClipPoseContext context;
        context.seconds = seconds;
        EvaluateClipPose(rig_.Source(), binding_, playback_, rig_.SourceBones(), context,
                         pose_.Local(), component_.View());
        FillComponentSpace(rig_.Source(), pose_.Local(), rig_.SourceBones().Component(),
                           component_.View());
        EvaluateClipCurves(playback_, seconds, values_.View());
        for (usize index = 0; index < curves_.Size(); ++index) {
            curves_[index] = {playback_.curves[index].name, values_[index]};
        }
    }

    Span<const Transform3f> Component() const noexcept {
        return component_.View();
    }

    Span<const RetargetCurve> Curves() const noexcept {
        return curves_.View();
    }

private:
    const ClipRetargetRig& rig_;
    const ClipPlayback& playback_;
    const ClipBinding& binding_;
    Pose pose_;
    Array<Transform3f> component_;
    Array<float> values_;
    Array<RetargetCurve> curves_;
};

// 까닭마다 처음 생긴 것을 남긴다.
void KeepFirst(const RetargetResult& frame, RetargetResult& all) noexcept {
    if (all.rejectedStep == RetargetResult::None) {
        all.rejectedStep = frame.rejectedStep;
    }

    if (all.invalidSourceBone == RetargetResult::None) {
        all.invalidSourceBone = frame.invalidSourceBone;
    }

    if (all.missingCurve.IsNone()) {
        all.missingCurve = frame.missingCurve;
    }

    if (all.missingGameValue.IsNone()) {
        all.missingGameValue = frame.missingGameValue;
    }
}

} // namespace

Result<void> RetargetClip(const ClipRetargetInput& input, Allocator& allocator,
                          RetargetedClip& out) noexcept {
    if (input.rig == nullptr || input.playback == nullptr || input.binding == nullptr ||
        input.binding->BoneCount() != input.rig->Source().BoneCount() ||
        input.binding->TrackCount() != input.playback->tracks.Size() ||
        input.playback->sampleCount == 0) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const ClipRetargetRig& rig = *input.rig;
    const uint32 keys = input.playback->sampleCount;
    const FrameRate rate = input.playback->sampleRate;
    SourceSampler sampler(input, allocator);
    clip_retarget::ClipKeyRecorder recorder(rig.Target(), allocator);
    RetargetRunner runner(allocator);
    Optional<clip_retarget::ReferenceAdditive> additive;
    if (clip_retarget::ReferenceAdditive::IsNeeded(input)) {
        additive.Emplace(input, allocator);
    }

    Array<Transform3f> local(allocator);
    auto step = sampler.Prepare();
    if (step) {
        step = recorder.Begin(keys);
    }

    if (step) {
        step = runner.Bind(rig.Binding());
    }

    if (step) {
        step = local.TryResize(rig.Target().BoneCount());
    }

    if (step && additive.HasValue()) {
        step = additive->Prepare();
    }

    if (!step) {
        return step;
    }

    RetargetedClip made(allocator);
    made.source.frameRate = rate;
    made.source.frameCount = keys - 1;
    for (uint32 key = 0; key < keys; ++key) {
        if (auto checked = input.cancel.CheckCancelled(); !checked) {
            return checked;
        }

        sampler.Sample(rate.AsSeconds(FrameTime(FrameNumber(static_cast<int32>(key)))));
        RetargetInput frame;
        frame.source = sampler.Component();
        frame.deltaSeconds = key == 0 ? 0.0 : rate.AsInterval();
        frame.curves = sampler.Curves();
        frame.gameValues = input.gameValues;
        KeepFirst(runner.Run(frame, local.View()), made.issues);
        if (additive.HasValue()) {
            additive->Apply(frame, local.View());
        }

        recorder.Record(local.View());
    }

    const bool isAdditive = input.additiveType != AdditiveType::None;
    made.lostTranslation = recorder.FindLostTranslation(isAdditive);
    if (auto taken = recorder.TakeTracks(input.keepsOnlyMovedBones, isAdditive, made.source.tracks);
        !taken) {
        return taken;
    }

    out = Move(made);
    return Result<void>::Success();
}

} // namespace rocks
