#include "RigElementWriter.h"

#include "../RigControlTransform.h"
#include "RigElementAccess.h"

namespace rocks::rig_nodes {

namespace {

constexpr RigPoseKind BothPoses[] = {RigPoseKind::Initial, RigPoseKind::Current};

} // namespace

RigElementWriter::RigElementWriter(RigExecutionContext& context, RigSpace space, RigPoseKind pose,
                                   RigChildMotion children) noexcept
    : context_(context), space_(space), pose_(pose), children_(children) {
}

Transform3d RigElementWriter::Read(uint32 element) const noexcept {
    return ReadElement(context_.Hierarchy(), element, space_, pose_);
}

Span<const RigPoseKind> RigElementWriter::Poses() const noexcept {
    const bool isBoth = pose_ == RigPoseKind::Initial && context_.Event() == RigEvent::Construction;
    return isBoth ? Span<const RigPoseKind>(BothPoses) : Span<const RigPoseKind>(&pose_, 1);
}

void RigElementWriter::Write(uint32 element, const Transform3d& target,
                             RigPoseKind pose) const noexcept {
    RigHierarchy& hierarchy = context_.Hierarchy();
    // 앞의 값이 넘쳐 있으면 섞은 것도 넘친다. 컨트롤의 값을 되돌리기 전에 본다.
    if (!target.rotation.IsFinite() || !target.translation.IsFinite() || !target.scale.IsFinite()) {
        context_.Fail(RigNodeError::NotFinite, hierarchy.Key(element));
        return;
    }

    bool isWritten = false;
    if (pose_ == RigPoseKind::Initial && hierarchy.Kind(element) == RigElementKind::Control) {
        if (context_.Event() == RigEvent::Construction) {
            // 놓은 자리에서 값이 처음 값이게 한다.
            const RigControlValue start = RigControlFromTransform(
                hierarchy.ControlSettings(element), Transform3d(), Rotator<double>());
            (void)hierarchy.SetControlValue(element, start, pose, children_);
        }

        isWritten = hierarchy.PlaceControl(element, target, space_, pose, children_);
    } else {
        isWritten = hierarchy.SetTransform(element, target, space_, pose, children_);
    }

    if (!isWritten) {
        context_.Fail(RigNodeError::NotFinite, hierarchy.Key(element));
    }
}

void RigElementWriter::WriteCurrent(uint32 element, const Transform3d& target,
                                    const Rotator<double>& angles) const noexcept {
    RigHierarchy& hierarchy = context_.Hierarchy();
    if (hierarchy.Kind(element) != RigElementKind::Control) {
        Write(element, target, RigPoseKind::Current);
        return;
    }

    if (!hierarchy.SetControlTransform(element, target, space_, angles, RigPoseKind::Current,
                                       children_)) {
        context_.Fail(RigNodeError::NotFinite, hierarchy.Key(element));
    }
}

void RigElementWriter::WriteBlended(uint32 element, Transform3d target,
                                    double weight) const noexcept {
    if (!NormalizeTarget(context_, element, target)) {
        return;
    }

    if (weight < 1.0) {
        target = BlendTransforms(Read(element), target, weight);
    }

    for (const RigPoseKind pose : Poses()) {
        Write(element, target, pose);
    }
}

} // namespace rocks::rig_nodes
