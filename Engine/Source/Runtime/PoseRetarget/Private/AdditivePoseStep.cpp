#include "AdditivePoseStep.h"
#include "GoalSettingValues.h"

#include <Base/InitializerList.h>
#include <Core/Algorithms.h>
#include <Core/Move.h>
#include <IkRig/IkMath.h>
#include <PoseRetarget/AdditivePoseSettings.generated.h>
#include <PoseRetarget/RetargetDrivenCopy.h>

namespace rocks {

namespace {

using AdditiveDriven = RetargetDrivenCopy<AdditivePoseSettings>;

bool PrepareAdditivePose(AdditivePoseSettings& settings) noexcept {
    return goal_settings::ClampAlphas({&settings.alpha});
}

} // namespace

Result<UniquePtr<RetargetStep>> AdditivePoseStep::Make(const AdditivePoseSettings& settings,
                                                       const RetargetPose& pose,
                                                       Allocator& allocator) noexcept {
    using Made = Result<UniquePtr<RetargetStep>>;
    auto made = UniquePtr<AdditivePoseStep>::TryMake(allocator, allocator);
    if (!made) {
        return Made::Failure(made.Error());
    }

    AdditivePoseStep& step = *made.Value();
    step.settings_ = settings;
    step.pose_.name = pose.name;
    step.pose_.pelvisOffset = pose.pelvisOffset;
    if (auto copied = step.pose_.rotations.TryAppend(pose.rotations.View()); !copied) {
        return Made::Failure(copied.Error());
    }

    return Made::Success(Move(made.Value()));
}

Result<UniquePtr<RetargetStep>>
AdditivePoseStep::CloneUnbound(Allocator& allocator) const noexcept {
    return Make(settings_, pose_, allocator);
}

Result<bool> AdditivePoseStep::Bind(RetargetBindContext& context) noexcept {
    using Issue = RetargetBindIssue::Kind;
    if (!PrepareAdditivePose(settings_)) {
        context.Report(Issue::InvalidSetting);
        return Result<bool>::Success(false);
    }

    if (settings_.alpha <= 0.0f && !context.IsDriven()) {
        return Result<bool>::Success(false);
    }

    if (!pose_.pelvisOffset.IsFinite()) {
        context.Report(Issue::InvalidSetting, context.Target().PelvisBone());
    } else if (pose_.pelvisOffset != Vec3::Zero()) {
        pelvis_ = context.FindBone(context.Target().PelvisBone(), RetargetSide::Target);
    }

    for (const RetargetBoneRotation& turned : pose_.rotations) {
        // 본이 더 많은 메시에서 만든 pose를 함께 쓰므로, 없는 본은 알리지 않는다.
        const int32 bone = context.Target().Hierarchy().FindBone(turned.bone);
        if (bone < 0 || context.Target().Hierarchy().IsVirtual(static_cast<uint32>(bone))) {
            continue;
        }

        Bone made{static_cast<uint32>(bone), turned.rotation};
        if (!goal_settings::Normalize(made.rotation)) {
            context.Report(Issue::InvalidSetting, turned.bone);
            continue;
        }

        bool isListed = false;
        for (Bone& before : bones_) {
            if (before.bone == made.bone) {
                // 같은 본을 두 번 적으면 뒤의 것이다(2.2절).
                before.rotation = made.rotation;
                isListed = true;
            }
        }

        if (isListed) {
            continue;
        }

        if (auto added = bones_.TryPushBack(made); !added) {
            return Result<bool>::Failure(added.Error());
        }
    }

    algo::Sort(bones_.View(),
               [](const Bone& left, const Bone& right) noexcept { return left.bone < right.bone; });
    return Result<bool>::Success(pelvis_ >= 0 || !bones_.IsEmpty());
}

Result<UniquePtr<RetargetDrivenSettings>>
AdditivePoseStep::CreateDrivenSettings(Allocator& allocator) const noexcept {
    return AdditiveDriven::Make(settings_, PrepareAdditivePose, allocator);
}

bool AdditivePoseStep::Run(RetargetFrame& frame, RetargetStepWork& work) const noexcept {
    const double alpha = static_cast<double>(AdditiveDriven::StepOf(work, settings_).alpha);
    if (alpha <= 0.0) {
        return true;
    }

    IkPose& pose = frame.target;
    bool isMoved = true;
    if (pelvis_ >= 0 && pose.IsEvaluated(static_cast<uint32>(pelvis_))) {
        const uint32 pelvis = static_cast<uint32>(pelvis_);
        Transform3d component = pose.Component(pelvis);
        component.translation += Vec3d(pose_.pelvisOffset) * alpha;
        isMoved = pose.MoveBone(pelvis, component);
    }

    for (const Bone& turned : bones_) {
        if (!pose.IsEvaluated(turned.bone)) {
            continue;
        }

        Transform3d component = pose.Component(turned.bone);
        const Quatd added = ik_math::BlendRotation(Quatd::Identity(), turned.rotation, alpha);
        component.rotation = ik_math::Renormalize(component.rotation * added);
        isMoved = pose.MoveBone(turned.bone, component) && isMoved;
    }

    return isMoved;
}

} // namespace rocks
