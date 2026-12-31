#include "AnimationPoseCaptures.h"

#include <Animation/AnimationClip.h>
#include <AnimationGraph/AnimationGraphInstance.h>
#include <AnimationGraph/AnimationPoseBuffer.h>
#include <AnimationRuntime/CurveBlend.h>
#include <AnimationRuntime/Pose.h>
#include <AnimationRuntime/PoseAdditive.h>
#include <AnimationRuntime/PoseBlend.h>
#include <AnimationRuntime/PoseSkeleton.h>
#include <Base/Compiler.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Diagnostics/LogCategory.h>
#include <Core/Move.h>

#if ROCKS_WITH_EDITOR_DATA

namespace rocks {

namespace animation_pose_captures_file {

namespace {

constexpr LogCategory LogPoseCaptures{"AnimationGraph.PoseCapture"};

} // namespace

} // namespace animation_pose_captures_file

using namespace animation_pose_captures_file;

Result<bool> AnimationPoseCaptures::Ask(Span<const AnimationPoseCaptureKey> keys) noexcept {
    bool added = false;
    for (const AnimationPoseCaptureKey& key : keys) {
        usize index = 0;
        while (index < entries_.Size() && !(entries_[index].pose.key == key)) {
            ++index;
        }

        if (index == entries_.Size()) {
            Entry entry(allocator_);
            entry.pose.key = key;
            if (auto pushed = entries_.TryPushBack(Move(entry)); !pushed) {
                return Result<bool>::Failure(pushed.Error());
            }

            added = true;
        }

        entries_[index].remaining = AnimationPoseCaptureEvaluations;
    }

    return Result<bool>::Success(added);
}

const AnimationCapturedPose*
AnimationPoseCaptures::Find(const AnimationPoseCaptureKey& key) const noexcept {
    for (const Entry& entry : entries_) {
        if (entry.pose.key == key) {
            return &entry.pose;
        }
    }

    return nullptr;
}

void AnimationPoseCaptures::Begin() noexcept {
    for (usize index = entries_.Size(); index > 0; --index) {
        Entry& entry = entries_[index - 1];
        if (entry.remaining == 0) {
            (void)entries_.TryRemoveAt(index - 1);
            continue;
        }

        --entry.remaining;
        entry.pose.state = AnimationPoseCaptureState::NotEvaluated;
    }

    ++evaluation_;
    isCapturing_ = true;
}

void AnimationPoseCaptures::Capture(const AnimationPoseCaptureKey& key, AnimationPoseSpace space,
                                    const PoseSkeleton& skeleton, Span<const uint16> bones,
                                    const AnimationPoseBuffer& pose) noexcept {
    if (!isCapturing_) {
        return;
    }

    for (Entry& entry : entries_) {
        if (!(entry.pose.key == key)) {
            continue;
        }

        const auto filled = Fill(entry.pose, space, skeleton, bones, pose);
        entry.pose.state =
            filled ? AnimationPoseCaptureState::Captured : AnimationPoseCaptureState::NotEvaluated;
        if (!filled && !hasWarned_) {
            hasWarned_ = true;
            Log::Warning(LogPoseCaptures, "A watched pose could not be kept ({Error})",
                         ErrorCodeName(filled.Error()));
        }

        return;
    }
}

void AnimationPoseCaptures::End(bool succeeded) noexcept {
    isCapturing_ = false;
    if (succeeded) {
        return;
    }

    for (Entry& entry : entries_) {
        entry.pose.state = AnimationPoseCaptureState::NotEvaluated;
    }
}

Result<void> AnimationPoseCaptures::Fill(AnimationCapturedPose& out, AnimationPoseSpace space,
                                         const PoseSkeleton& skeleton, Span<const uint16> bones,
                                         const AnimationPoseBuffer& pose) noexcept {
    out.evaluation = evaluation_;
    const uint32 count = skeleton.BoneCount();
    if (auto sized = local_.TryResize(count); !sized) {
        return sized;
    }

    if (auto sized = out.component.TryResize(count); !sized) {
        return sized;
    }

    out.bones.Clear();
    if (auto copied = out.bones.TryAppend(bones); !copied) {
        return copied;
    }

    if (auto copied = OverrideCurves(out.curves, pose.Channels().curves); !copied) {
        return copied;
    }

    const Span<Transform3f> local = local_.View();
    if (space == AnimationPoseSpace::Pose) {
        for (const uint16 bone : bones) {
            local[bone] = pose.Local()[bone];
        }

        NormalizePoseRotations(bones, local);
    } else {
        // 차이값만으로는 모든 본이 원점에 모인다.
        ResetToReferencePose(skeleton, bones, local);
        const AdditiveType type = space == AnimationPoseSpace::MeshAdditive
                                      ? AdditiveType::MeshSpaceRotation
                                      : AdditiveType::LocalSpace;
        AccumulateAdditive(skeleton, local, pose.Local(), 1.0f, type, bones);
    }

    FillComponentSpace(skeleton, local, bones, out.component.View());
    return Result<void>::Success();
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
