#include "GoalSettingValues.h"
#include "WeaponGoalStep.h"

#include <Base/InitializerList.h>
#include <Core/Algorithms.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <IkRig/IkMath.h>

namespace rocks {

namespace {

constexpr float MinimumWeaponScale = 0.01f;

} // namespace

Result<UniquePtr<RetargetGoalStep>>
WeaponGoalStep::CloneUnbound(Allocator& allocator) const noexcept {
    using Made = Result<UniquePtr<RetargetGoalStep>>;
    auto made = UniquePtr<WeaponGoalStep>::TryMake(allocator, settings_, allocator);
    return made ? Made::Success(Move(made.Value())) : Made::Failure(made.Error());
}

Result<bool> WeaponGoalStep::Bind(RetargetGoalBindContext& context) noexcept {
    if (!goal_settings::ClampAlphas({&settings_.alpha, &settings_.gunHandAlpha,
                                     &settings_.leftHandAlpha, &settings_.rightHandAlpha}) ||
        !math::IsFinite(settings_.weaponScale)) {
        context.Report(RetargetBindIssue::Kind::InvalidSetting);
        return Result<bool>::Success(false);
    }

    settings_.weaponScale = math::Max(settings_.weaponScale, MinimumWeaponScale);
    if (settings_.alpha <= 0.0f) {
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

    const double alpha = static_cast<double>(settings_.alpha);
    const struct {
        Name bone;
        Name ikBone;
        double alpha;
    } sides[] = {
        {settings_.leftHandBone, settings_.leftIkHandBone,
         alpha * static_cast<double>(settings_.leftHandAlpha)},
        {settings_.rightHandBone, settings_.rightIkHandBone,
         alpha * static_cast<double>(settings_.rightHandAlpha)},
    };
    const bool snaps = settings_.snapsIkHandGun && gun >= 0;
    int32 found[2] = {-1, -1};
    for (usize side = 0; side < 2; ++side) {
        const bool blends = sides[side].ikBone != Name{} && sides[side].alpha > 0.0;
        if (!snaps && !blends) {
            continue;
        }

        found[side] = findBone(sides[side].bone);
        if (found[side] >= 0 && blends) {
            hands_[side] = BindHand(context, static_cast<uint32>(found[side]),
                                    findBone(sides[side].ikBone), sides[side].alpha);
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
    const double factor = 1.0 + (static_cast<double>(settings_.weaponScale) - 1.0) *
                                    static_cast<double>(settings_.alpha);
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
            ScaledBone{index, context.Target().PoseComponent(index).scale * factor});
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
                                              int32 ikBone, double alpha) noexcept {
    const Span<const IkGoalBone> goals = context.GoalBones();
    for (usize index = 0; index < goals.Size(); ++index) {
        if (goals[index].bone == bone) {
            return {static_cast<uint32>(index), ikBone, alpha};
        }
    }

    context.Report(RetargetBindIssue::Kind::HandWithoutGoal,
                   context.Target().Hierarchy().BoneName(bone));
    return {};
}

bool WeaponGoalStep::MoveBones(RetargetFrame& frame, RetargetStepWork&) const noexcept {
    IkPose& pose = frame.target;
    bool isMoved = true;
    for (const ScaledBone& entry : scaledBones_) {
        if (!pose.IsEvaluated(entry.bone)) {
            continue;
        }

        // 앞에서 부모를 키웠으면 이 본도 커져 있다. 크기를 곱하지 않고 정한다.
        Transform3d component = pose.Component(entry.bone);
        if (component.scale != entry.scale) {
            component.scale = entry.scale;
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
             static_cast<double>(settings_.gunHandAlpha));
    component.translation =
        Lerp(component.translation, between, static_cast<double>(settings_.alpha));
    return pose.MoveBone(gun, component) && isMoved;
}

void WeaponGoalStep::Run(RetargetGoalFrame& frame, RetargetStepWork&) const noexcept {
    for (const Hand& hand : hands_) {
        if (hand.ikBone < 0 || !frame.target.IsEvaluated(static_cast<uint32>(hand.ikBone))) {
            continue;
        }

        RetargetGoal& goal = frame.goals[hand.goal];
        if (!goal.isEnabled) {
            continue;
        }

        const Transform3d& wanted = frame.target.Component(static_cast<uint32>(hand.ikBone));
        goal.position = Lerp(goal.position, wanted.translation, hand.alpha);
        goal.rotation = ik_math::BlendRotation(goal.rotation, wanted.rotation, hand.alpha);
    }
}

} // namespace rocks
