#include "GoalSettingValues.h"
#include "WeaponGoalStep.h"

#include <Base/InitializerList.h>
#include <Core/Algorithms.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <IkRig/IkMath.h>
#include <PoseRetarget/RetargetDrivenCopy.h>
#include <PoseRetarget/WeaponGoalStepSettings.generated.h>

namespace rocks {

namespace {

constexpr float MinimumWeaponScale = 0.01f;

using WeaponDriven = RetargetDrivenCopy<WeaponGoalStepSettings>;

bool PrepareWeapon(WeaponGoalStepSettings& settings) noexcept {
    return goal_settings::ClampAlphas({&settings.alpha, &settings.gunHandAlpha,
                                       &settings.leftHandAlpha, &settings.rightHandAlpha}) &&
           goal_settings::ClampToFloor({&settings.weaponScale}, MinimumWeaponScale);
}

} // namespace

Result<UniquePtr<RetargetGoalStep>>
WeaponGoalStep::CloneUnbound(Allocator& allocator) const noexcept {
    using Made = Result<UniquePtr<RetargetGoalStep>>;
    auto made = UniquePtr<WeaponGoalStep>::TryMake(allocator, settings_, allocator);
    return made ? Made::Success(Move(made.Value())) : Made::Failure(made.Error());
}

Result<bool> WeaponGoalStep::Bind(RetargetGoalBindContext& context) noexcept {
    if (!PrepareWeapon(settings_)) {
        context.Report(RetargetBindIssue::Kind::InvalidSetting);
        return Result<bool>::Success(false);
    }

    if (settings_.alpha <= 0.0f && !context.IsDriven()) {
        return Result<bool>::Success(false);
    }

    const bool reports = settings_.reportsMissingBones;
    const auto findBone = [&](Name name) noexcept {
        return name == Name{} ? -1 : context.FindBone(name, reports);
    };
    const int32 gun =
        settings_.scalesWeapon || settings_.snapsIkHandGun ? findBone(settings_.ikHandGunBone) : -1;
    if (settings_.scalesWeapon) {
        if (auto bound = BindScaledBones(context, gun); !bound) {
            return Result<bool>::Failure(bound.Error());
        }
    }

    const struct {
        Name bone;
        Name ikBone;
        // 이 손을 섞는 프레임이 있는지다.
        bool isUsed;
    } sides[] = {
        {settings_.leftHandBone, settings_.leftIkHandBone,
         settings_.leftHandAlpha > 0.0f || context.IsDriven({}, "settings.leftHandAlpha")},
        {settings_.rightHandBone, settings_.rightIkHandBone,
         settings_.rightHandAlpha > 0.0f || context.IsDriven({}, "settings.rightHandAlpha")},
    };
    const bool snaps = settings_.snapsIkHandGun && gun >= 0;
    int32 found[2] = {-1, -1};
    for (usize side = 0; side < 2; ++side) {
        const bool blends = sides[side].ikBone != Name{} && sides[side].isUsed;
        if (!snaps && !blends) {
            continue;
        }

        found[side] = findBone(sides[side].bone);
        if (found[side] >= 0 && blends) {
            hands_[side] =
                BindHand(context, static_cast<uint32>(found[side]), findBone(sides[side].ikBone));
        }
    }

    if (snaps && found[0] >= 0 && found[1] >= 0) {
        gunBone_ = gun;
        leftHand_ = static_cast<uint32>(found[0]);
        rightHand_ = static_cast<uint32>(found[1]);
    }

    return Result<bool>::Success(!scaledBones_.IsEmpty() || SnapsGun() || hands_[0].ikBone >= 0 ||
                                 hands_[1].ikBone >= 0);
}

Result<void> WeaponGoalStep::BindScaledBones(RetargetGoalBindContext& context, int32 gun) noexcept {
    const auto add = [&](int32 bone) noexcept {
        for (const ScaledBone& before : scaledBones_) {
            if (static_cast<int32>(before.bone) == bone) {
                return Result<void>::Success();
            }
        }

        if (bone < 0) {
            return Result<void>::Success();
        }

        const uint32 index = static_cast<uint32>(bone);
        return scaledBones_.TryPushBack(
            ScaledBone{index, context.Target().PoseComponent(index).scale});
    };

    if (auto added = add(gun); !added) {
        return added;
    }

    for (const Name name : {settings_.leftWeaponBone, settings_.rightWeaponBone,
                            settings_.leftHandAttachBone, settings_.rightHandAttachBone}) {
        if (name == Name{}) {
            continue;
        }

        if (auto added = add(context.FindBone(name, settings_.reportsMissingBones)); !added) {
            return added;
        }
    }

    // 부모는 늘 자식보다 번호가 작다.
    algo::Sort(scaledBones_.View(), [](const ScaledBone& left, const ScaledBone& right) noexcept {
        return left.bone < right.bone;
    });
    return Result<void>::Success();
}

WeaponGoalStep::Hand WeaponGoalStep::BindHand(RetargetGoalBindContext& context, uint32 bone,
                                              int32 ikBone) noexcept {
    const Span<const IkGoalBone> goals = context.GoalBones();
    for (usize index = 0; index < goals.Size(); ++index) {
        if (goals[index].bone == bone) {
            return {static_cast<uint32>(index), ikBone};
        }
    }

    context.Report(RetargetBindIssue::Kind::HandWithoutGoal,
                   context.Target().Hierarchy().BoneName(bone));
    return {};
}

Result<UniquePtr<RetargetDrivenSettings>>
WeaponGoalStep::CreateDrivenSettings(Allocator& allocator) const noexcept {
    return WeaponDriven::Make(settings_, PrepareWeapon, allocator);
}

bool WeaponGoalStep::MoveBones(RetargetFrame& frame, RetargetStepWork& work) const noexcept {
    const WeaponGoalStepSettings& settings = WeaponDriven::StepOf(work, settings_);
    if (settings.alpha <= 0.0f) {
        return true;
    }

    const double factor = 1.0 + (static_cast<double>(settings.weaponScale) - 1.0) *
                                    static_cast<double>(settings.alpha);
    IkPose& pose = frame.target;
    bool isMoved = true;
    for (const ScaledBone& entry : scaledBones_) {
        if (!pose.IsEvaluated(entry.bone)) {
            continue;
        }

        // 앞에서 부모를 키웠으면 이 본도 커져 있다. 크기를 곱하지 않고 정한다.
        Transform3d component = pose.Component(entry.bone);
        const Vec3d scale = entry.scale * factor;
        if (component.scale != scale) {
            component.scale = scale;
            isMoved = pose.MoveBone(entry.bone, component) && isMoved;
        }
    }

    if (!SnapsGun()) {
        return isMoved;
    }

    const uint32 gun = static_cast<uint32>(gunBone_);
    if (!pose.IsEvaluated(gun) || !pose.IsEvaluated(leftHand_) || !pose.IsEvaluated(rightHand_)) {
        return isMoved;
    }

    Transform3d component = pose.Component(gun);
    const Vec3d between =
        Lerp(pose.Component(leftHand_).translation, pose.Component(rightHand_).translation,
             static_cast<double>(settings.gunHandAlpha));
    component.translation =
        Lerp(component.translation, between, static_cast<double>(settings.alpha));
    return pose.MoveBone(gun, component) && isMoved;
}

void WeaponGoalStep::Run(RetargetGoalFrame& frame, RetargetStepWork& work) const noexcept {
    const WeaponGoalStepSettings& settings = WeaponDriven::StepOf(work, settings_);
    const float alphas[] = {settings.leftHandAlpha, settings.rightHandAlpha};
    for (usize side = 0; side < 2; ++side) {
        const Hand& hand = hands_[side];
        const double alpha =
            static_cast<double>(settings.alpha) * static_cast<double>(alphas[side]);
        if (alpha <= 0.0 || hand.ikBone < 0 ||
            !frame.target.IsEvaluated(static_cast<uint32>(hand.ikBone))) {
            continue;
        }

        RetargetGoal& goal = frame.goals[hand.goal];
        if (!goal.isEnabled) {
            continue;
        }

        const Transform3d& wanted = frame.target.Component(static_cast<uint32>(hand.ikBone));
        goal.position = Lerp(goal.position, wanted.translation, alpha);
        goal.rotation = ik_math::BlendRotation(goal.rotation, wanted.rotation, alpha);
    }
}

} // namespace rocks
