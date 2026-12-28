#include "ForwardAxisMath.h"
#include "GoalSettingValues.h"
#include "StrideWarpGoalStep.h"

#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <PoseRetarget/RetargetDrivenCopy.h>
#include <PoseRetarget/StrideWarpGoalSettings.generated.h>
#include <PoseRetarget/StrideWarpGoalStepSettings.generated.h>

namespace rocks {

namespace {

// 가운데 선에서 이만큼 안에 있는 목표는 옆으로 밀지 않는다(cm). 머리와 꼬리다.
constexpr double StrideCenterWidth = 1.0;

using StrideDriven = RetargetDrivenCopy<StrideWarpGoalStepSettings, StrideWarpGoalSettings>;

bool PrepareStride(StrideWarpGoalStepSettings& settings) noexcept {
    return goal_settings::ClampAlphas({&settings.alpha}) &&
           goal_settings::ClampToFloor({&settings.warpForwards, &settings.warpSplay}, 0.0f) &&
           math::IsFinite(settings.sidewaysOffset);
}

bool WarpsGoals(const StrideWarpGoalStepSettings& settings) noexcept {
    return settings.alpha > 0.0f && (settings.warpForwards != 1.0f ||
                                     settings.sidewaysOffset != 0.0f || settings.warpSplay != 1.0f);
}

bool PrepareStrideGoal(StrideWarpGoalSettings& settings) noexcept {
    return goal_settings::ClampAlphas({&settings.alpha});
}

} // namespace

Result<UniquePtr<RetargetGoalStep>>
StrideWarpGoalStep::Make(const StrideWarpGoalStepSettings& settings,
                         Allocator& allocator) noexcept {
    using Made = Result<UniquePtr<RetargetGoalStep>>;
    auto made = UniquePtr<StrideWarpGoalStep>::TryMake(allocator, allocator);
    if (!made) {
        return Made::Failure(made.Error());
    }

    StrideWarpGoalStepSettings& copy = made.Value()->settings_;
    copy.alpha = settings.alpha;
    copy.directionSource = settings.directionSource;
    copy.forwardAxis = settings.forwardAxis;
    copy.directionChain = settings.directionChain;
    copy.warpForwards = settings.warpForwards;
    copy.sidewaysOffset = settings.sidewaysOffset;
    copy.warpSplay = settings.warpSplay;
    if (auto copied = copy.chains.TryAppend(settings.chains.View()); !copied) {
        return Made::Failure(copied.Error());
    }

    return Made::Success(Move(made.Value()));
}

Result<UniquePtr<RetargetGoalStep>>
StrideWarpGoalStep::CloneUnbound(Allocator& allocator) const noexcept {
    return Make(settings_, allocator);
}

Result<bool> StrideWarpGoalStep::Bind(RetargetGoalBindContext& context) noexcept {
    if (!PrepareStride(settings_)) {
        context.Report(RetargetBindIssue::Kind::InvalidSetting);
        return Result<bool>::Success(false);
    }

    if (!WarpsGoals(settings_) && !context.IsDriven()) {
        return Result<bool>::Success(false);
    }

    target_ = &context.Target();
    if (settings_.directionSource == StrideDirectionSource::Chain) {
        const int32 chain = target_->FindChain(settings_.directionChain);
        if (chain < 0) {
            context.Report(RetargetBindIssue::Kind::MissingChain, settings_.directionChain);
            return Result<bool>::Success(false);
        }

        directionChain_ = &target_->Chains()[static_cast<usize>(chain)];
    }

    if (auto bound = BindGoalChains(
            context, settings_.chains, PrepareStrideGoal,
            [](const StrideWarpGoalSettings& settings) noexcept { return settings.isEnabled; },
            chains_);
        !bound) {
        return Result<bool>::Failure(bound.Error());
    }

    const Vec3d side = ground_math::SideOf(ground_math::ForwardOf(settings_.forwardAxis));
    for (const GoalChainBinding<StrideWarpGoalSettings>& entry : chains_) {
        Start start;
        const uint32 bone = context.GoalBones()[entry.chain->GoalIndex()].bone;
        start.position = target_->PoseComponent(bone).translation;
        const double across = Dot(start.position, side);
        if (math::Abs(across) > StrideCenterWidth) {
            start.side = across > 0.0 ? 1.0 : -1.0;
        }

        if (auto added = starts_.TryPushBack(start); !added) {
            return Result<bool>::Failure(added.Error());
        }
    }

    return Result<bool>::Success(!chains_.IsEmpty());
}

Result<UniquePtr<RetargetDrivenSettings>>
StrideWarpGoalStep::CreateDrivenSettings(Allocator& allocator) const noexcept {
    return StrideDriven::Make(settings_, PrepareStride, chains_, PrepareStrideGoal, allocator);
}

bool StrideWarpGoalStep::UsesGoal(const RetargetGoalFrame& frame, const RetargetStepWork& work,
                                  usize index) const noexcept {
    const GoalChainBinding<StrideWarpGoalSettings>& entry = chains_[index];
    return frame.goals[entry.chain->GoalIndex()].isEnabled &&
           StrideDriven::RowOf(work, index, entry.settings).isEnabled;
}

StrideWarpGoalStep::BodyMotion
StrideWarpGoalStep::FindBodyFromGoals(const RetargetGoalFrame& frame,
                                      const RetargetStepWork& work) const noexcept {
    BodyMotion body;
    double count = 0.0;
    for (usize index = 0; index < chains_.Size(); ++index) {
        const RetargetGoal& goal = frame.goals[chains_[index].chain->GoalIndex()];
        if (UsesGoal(frame, work, index)) {
            body.startCenter += ground_math::Flat(starts_[index].position);
            body.center += ground_math::Flat(goal.position);
            count += 1.0;
        }
    }

    if (count == 0.0) {
        return body;
    }

    body.startCenter *= 1.0 / count;
    body.center *= 1.0 / count;
    // 가운데에서 본 방향들이 함께 돈 각이다. 떨어진 두 묶음의 방향을 가장 잘 겹치는 회전이다.
    double across = 0.0;
    double along = 0.0;
    for (usize index = 0; index < chains_.Size(); ++index) {
        const RetargetGoal& goal = frame.goals[chains_[index].chain->GoalIndex()];
        if (!UsesGoal(frame, work, index)) {
            continue;
        }

        const Vec3d from = (ground_math::Flat(starts_[index].position) - body.startCenter)
                               .NormalizedOr(Vec3d::Zero(), ground_math::MinimumDirectionLength);
        const Vec3d to = (ground_math::Flat(goal.position) - body.center)
                             .NormalizedOr(Vec3d::Zero(), ground_math::MinimumDirectionLength);
        across += Cross(from, to).z;
        along += Dot(from, to);
    }

    body.isKnown = true;
    body.turn = ground_math::YawRotation(math::Atan2(across, along));
    return body;
}

StrideWarpGoalStep::BodyMotion StrideWarpGoalStep::FindBodyFromBone(const IkPose& pose,
                                                                    uint32 bone) const noexcept {
    BodyMotion body;
    if (!pose.IsEvaluated(bone)) {
        return body;
    }

    const Transform3d& start = target_->PoseComponent(bone);
    const Transform3d& now = pose.Component(bone);
    const Vec3d forward = ground_math::ForwardOf(settings_.forwardAxis);
    const Quatd turned = now.rotation * start.rotation.Conjugate();
    body.isKnown = true;
    body.startCenter = ground_math::Flat(start.translation);
    body.center = ground_math::Flat(now.translation);
    body.turn =
        ground_math::YawRotation(ground_math::YawBetween(forward, turned.RotateVector(forward)));
    return body;
}

StrideWarpGoalStep::BodyMotion
StrideWarpGoalStep::FindBodyFromChain(const RetargetGoalFrame& frame) const noexcept {
    // LOD는 끝에서부터 본을 뺀다. 남은 본만 양쪽에서 본다.
    const Span<const uint32> bones = directionChain_->Bones();
    usize count = 0;
    while (count < bones.Size() && frame.target.IsEvaluated(bones[count])) {
        ++count;
    }

    if (count == 0) {
        return {};
    }

    if (count == 1) {
        return FindBodyFromBone(frame.target, bones[0]);
    }

    BodyMotion body;
    for (const uint32 bone : bones.Left(count)) {
        body.startCenter += ground_math::Flat(target_->PoseComponent(bone).translation);
        body.center += ground_math::Flat(frame.target.Component(bone).translation);
    }

    const double share = 1.0 / static_cast<double>(count);
    const uint32 first = bones[0];
    const uint32 last = bones[count - 1];
    body.isKnown = true;
    body.startCenter *= share;
    body.center *= share;
    body.turn = ground_math::YawRotation(ground_math::YawBetween(
        target_->PoseComponent(last).translation - target_->PoseComponent(first).translation,
        frame.target.Component(last).translation - frame.target.Component(first).translation));
    return body;
}

StrideWarpGoalStep::BodyMotion
StrideWarpGoalStep::FindBody(const RetargetGoalFrame& frame,
                             const RetargetStepWork& work) const noexcept {
    switch (settings_.directionSource) {
    case StrideDirectionSource::Chain:
        return FindBodyFromChain(frame);
    case StrideDirectionSource::RootBone:
        return FindBodyFromBone(frame.target, 0);
    case StrideDirectionSource::Goals:
    default:
        return FindBodyFromGoals(frame, work);
    }
}

void StrideWarpGoalStep::Run(RetargetGoalFrame& frame, RetargetStepWork& work) const noexcept {
    const StrideWarpGoalStepSettings& step = StrideDriven::StepOf(work, settings_);
    if (!WarpsGoals(step)) {
        return;
    }

    const BodyMotion body = FindBody(frame, work);
    if (!body.isKnown) {
        return;
    }

    const Vec3d forward = body.turn.RotateVector(ground_math::ForwardOf(settings_.forwardAxis));
    const Vec3d side = ground_math::SideOf(forward);
    for (usize index = 0; index < chains_.Size(); ++index) {
        const GoalChainBinding<StrideWarpGoalSettings>& entry = chains_[index];
        RetargetGoal& goal = frame.goals[entry.chain->GoalIndex()];
        if (!UsesGoal(frame, work, index)) {
            continue;
        }

        const Start& start = starts_[index];
        const Vec3d stand = body.center + body.turn.RotateVector(start.position - body.startCenter);
        Vec3d warped = goal.position;
        warped += forward * (Dot(goal.position - stand, forward) *
                             (static_cast<double>(step.warpForwards) - 1.0));
        warped += side * (static_cast<double>(step.sidewaysOffset) * start.side);
        warped +=
            ground_math::Flat(warped - body.center) * (static_cast<double>(step.warpSplay) - 1.0);
        goal.position =
            Lerp(goal.position, warped,
                 static_cast<double>(step.alpha) *
                     static_cast<double>(StrideDriven::RowOf(work, index, entry.settings).alpha));
    }
}

} // namespace rocks
