#include "FloorGoalStep.h"
#include "FloorGoalWork.h"
#include "ForwardAxisMath.h"
#include "GoalSettingValues.h"
#include "ToeLift.h"

#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <IkRig/IkMath.h>
#include <Object/Object.h>
#include <PoseRetarget/FloorFootSettings.generated.h>
#include <PoseRetarget/FloorGoalSettings.generated.h>
#include <PoseRetarget/FloorGoalStepSettings.generated.h>
#include <PoseRetarget/FloorToeSettings.generated.h>
#include <PoseRetarget/RetargetDrivenCopy.h>

namespace rocks {

namespace {

using FloorDriven = RetargetDrivenCopy<FloorGoalStepSettings, FloorGoalSettings>;

bool PrepareFloor(FloorGoalStepSettings& settings) noexcept {
    return goal_settings::ClampAlphas({&settings.alpha}) &&
           goal_settings::ClampToFloor(
               {&settings.heightFalloffOffset, &settings.heightFalloffDistance}, 0.0f);
}

// 원본의 발이 바닥에서 sourceHeight만큼 높을 때 높이를 맞추는 정도다.
double FloorWeightAt(const FloorGoalStepSettings& settings, double sourceHeight) noexcept {
    const double above = sourceHeight - static_cast<double>(settings.heightFalloffOffset);
    if (above <= 0.0) {
        return 1.0;
    }

    const double distance = static_cast<double>(settings.heightFalloffDistance);
    return above < distance ? 1.0 - above / distance : 0.0;
}

bool PrepareFloorGoal(FloorGoalSettings& settings) noexcept {
    FloorFootSettings& foot = settings.foot;
    return goal_settings::ClampAlphas(
               {&settings.alpha, &settings.maintainHeightOffset, &settings.toeAlpha}) &&
           goal_settings::ClampToFloor({&foot.medial, &foot.lateral, &foot.heel, &foot.toe,
                                        &settings.toeCutoffFrequency, &settings.toeResponsiveness,
                                        &settings.toeVelocityCutoffFrequency},
                                       0.0f) &&
           math::IsFinite(foot.vertical);
}

} // namespace

Result<UniquePtr<RetargetGoalStep>> FloorGoalStep::Make(const FloorGoalStepSettings& settings,
                                                        Allocator& allocator) noexcept {
    using Made = Result<UniquePtr<RetargetGoalStep>>;
    auto made = UniquePtr<FloorGoalStep>::TryMake(allocator, allocator);
    if (!made) {
        return Made::Failure(made.Error());
    }

    FloorGoalStepSettings& copy = made.Value()->settings_;
    copy.alpha = settings.alpha;
    copy.forwardAxis = settings.forwardAxis;
    copy.heightFalloffOffset = settings.heightFalloffOffset;
    copy.heightFalloffDistance = settings.heightFalloffDistance;
    if (auto copied = copy.chains.TryAppend(settings.chains.View()); !copied) {
        return Made::Failure(copied.Error());
    }

    if (auto copied = copy.toes.TryAppend(settings.toes.View()); !copied) {
        return Made::Failure(copied.Error());
    }

    return Made::Success(Move(made.Value()));
}

Result<UniquePtr<RetargetGoalStep>>
FloorGoalStep::CloneUnbound(Allocator& allocator) const noexcept {
    return Make(settings_, allocator);
}

Result<bool> FloorGoalStep::Bind(RetargetGoalBindContext& context) noexcept {
    if (!PrepareFloor(settings_)) {
        context.Report(RetargetBindIssue::Kind::InvalidSetting);
        return Result<bool>::Success(false);
    }

    if (settings_.alpha <= 0.0f && !context.IsDriven()) {
        return Result<bool>::Success(false);
    }

    if (auto bound = BindGoalChains(
            context, settings_.chains, PrepareFloorGoal,
            [](const FloorGoalSettings& settings) noexcept {
                return settings.isEnabled && settings.alpha > 0.0f;
            },
            chains_);
        !bound) {
        return Result<bool>::Failure(bound.Error());
    }

    for (const GoalChainBinding<FloorGoalSettings>& entry : chains_) {
        if (auto added = feet_.TryPushBack(MeasureFoot(context, entry)); !added) {
            return Result<bool>::Failure(added.Error());
        }
    }

    if (auto bound = BindToes(context); !bound) {
        return Result<bool>::Failure(bound.Error());
    }

    return Result<bool>::Success(!chains_.IsEmpty());
}

FloorGoalStep::Foot
FloorGoalStep::MeasureFoot(const RetargetGoalBindContext& context,
                           const GoalChainBinding<FloorGoalSettings>& entry) const noexcept {
    const Transform3d& ankle =
        context.Target().PoseComponent(context.GoalBones()[entry.chain->GoalIndex()].bone);
    const uint32 sourceEnd = entry.chain->Source().Bones().Last();
    Foot foot;
    foot.heightOffset =
        ankle.translation.z - context.Source().PoseComponent(sourceEnd).translation.z;

    const FloorFootSettings& shape = entry.settings.foot;
    const Vec3d forward = ground_math::ForwardOf(settings_.forwardAxis);
    const Vec3d side = ground_math::SideOf(forward);
    const Vec3d inward = Dot(ankle.translation, side) > 0.0 ? -side : side;
    const Vec3d under =
        ground_math::Flat(ankle.translation) + Vec3d::UnitZ() * static_cast<double>(shape.vertical);
    usize corner = 0;
    for (const Vec3d& along :
         {forward * static_cast<double>(shape.toe), forward * -static_cast<double>(shape.heel)}) {
        for (const Vec3d& across : {inward * static_cast<double>(shape.medial),
                                    inward * -static_cast<double>(shape.lateral)}) {
            foot.corners[corner] =
                ankle.rotation.UnrotateVector(under + along + across - ankle.translation);
            ++corner;
        }
    }

    return foot;
}

Result<void> FloorGoalStep::BindToes(RetargetGoalBindContext& context) noexcept {
    for (usize entry = 0; entry < settings_.toes.Size(); ++entry) {
        const FloorToeSettings& settings = settings_.toes[entry];
        bool drivesGoal = false;
        for (const RetargetGoalChain& chain : context.Chains()) {
            drivesGoal = drivesGoal || chain.Target().ChainName() == settings.chain;
        }

        if (!drivesGoal) {
            context.Report(RetargetBindIssue::Kind::ChainWithoutGoal, settings.chain);
            continue;
        }

        usize chain = 0;
        while (chain < chains_.Size() &&
               chains_[chain].chain->Target().ChainName() != settings.chain) {
            ++chain;
        }

        if (FindChainSettings(settings_.chains, settings.chain) == nullptr) {
            context.Report(RetargetBindIssue::Kind::ToeWithoutChain, settings.chain);
            continue;
        }

        // 꺼 둔 사슬의 발가락이다.
        if (chain == chains_.Size() ||
            (chains_[chain].settings.toeAlpha <= 0.0f && !context.IsRowDriven(settings.chain))) {
            continue;
        }

        if (!math::IsFinite(settings.length) || !math::IsFinite(settings.yawOffset) ||
            !math::IsFinite(settings.vertical)) {
            context.Report(RetargetBindIssue::Kind::InvalidSetting, settings.bone);
            continue;
        }

        const int32 bone = context.FindBone(settings.bone, true);
        if (bone < 0) {
            continue;
        }

        Toe toe;
        toe.entry = static_cast<uint32>(entry);
        toe.bone = static_cast<uint32>(bone);
        toe.chain = static_cast<uint32>(chain);
        const Transform3d& start = context.Target().PoseComponent(toe.bone);
        const Vec3d forward = ground_math::ForwardOf(settings_.forwardAxis);
        const Quatd yaw = ground_math::YawRotation(
            math::DegreesToRadians(static_cast<double>(settings.yawOffset)));
        Vec3d end = start.translation + yaw.RotateVector(forward) *
                                            math::Max(static_cast<double>(settings.length), 0.0);
        end.z = static_cast<double>(settings.vertical);
        toe.end = start.rotation.UnrotateVector(end - start.translation);
        toe.axis = start.rotation.UnrotateVector(yaw.RotateVector(ground_math::SideOf(forward)));
        if (auto added = toes_.TryPushBack(toe); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<UniquePtr<RetargetStepWork>> FloorGoalStep::CreateWork(Allocator& allocator) const noexcept {
    using Made = Result<UniquePtr<RetargetStepWork>>;
    auto made = UniquePtr<FloorGoalWork>::TryMake(allocator, allocator);
    if (!made) {
        return Made::Failure(made.Error());
    }

    if (auto sized = made.Value()->toeAngles.TryResize(toes_.Size()); !sized) {
        return Made::Failure(sized.Error());
    }

    return Made::Success(Move(made.Value()));
}

Result<UniquePtr<RetargetDrivenSettings>>
FloorGoalStep::CreateDrivenSettings(Allocator& allocator) const noexcept {
    return FloorDriven::Make(settings_, PrepareFloor, chains_, PrepareFloorGoal, allocator);
}

void FloorGoalStep::Run(RetargetGoalFrame& frame, RetargetStepWork& work) const noexcept {
    const FloorGoalStepSettings& step = FloorDriven::StepOf(work, settings_);
    for (usize index = 0; index < chains_.Size(); ++index) {
        const GoalChainBinding<FloorGoalSettings>& entry = chains_[index];
        const FloorGoalSettings& settings = FloorDriven::RowOf(work, index, entry.settings);
        RetargetGoal& goal = frame.goals[entry.chain->GoalIndex()];
        if (!goal.isEnabled || !settings.isEnabled) {
            continue;
        }

        const Foot& foot = feet_[index];
        const double alpha = static_cast<double>(step.alpha) * static_cast<double>(settings.alpha);
        if (alpha <= 0.0) {
            continue;
        }

        // 바닥 아래로 내려간 원본의 발은 바닥에 있는 것으로 본다.
        const double height = math::Max(entry.chain->SourceEnd(frame).translation.z, 0.0);
        const double wanted =
            height + foot.heightOffset * static_cast<double>(settings.maintainHeightOffset);
        goal.position.z += (wanted - goal.position.z) * (FloorWeightAt(step, height) * alpha);
        if (!settings.usesFoot) {
            continue;
        }

        double lowest = 0.0;
        for (const Vec3d& corner : foot.corners) {
            lowest = math::Min(lowest, goal.position.z + goal.rotation.RotateVector(corner).z);
        }

        goal.position.z -= lowest * alpha;
    }
}

bool FloorGoalStep::Finish(RetargetFrame& frame, Span<const RetargetGoal> goals,
                           RetargetStepWork& work) const noexcept {
    const FloorGoalStepSettings& step = FloorDriven::StepOf(work, settings_);
    Array<OneEuroFilter>& angles = static_cast<FloorGoalWork&>(work).toeAngles;
    IkPose& pose = frame.target;
    bool isMoved = true;
    for (usize index = 0; index < toes_.Size(); ++index) {
        const Toe& toe = toes_[index];
        const GoalChainBinding<FloorGoalSettings>& entry = chains_[toe.chain];
        const FloorGoalSettings& settings = FloorDriven::RowOf(work, toe.chain, entry.settings);
        if (!settings.isEnabled || !goals[entry.chain->GoalIndex()].isEnabled ||
            !pose.IsEvaluated(toe.bone)) {
            if (frame.deltaSeconds > 0.0) {
                angles[index].Forget();
            }

            continue;
        }

        Transform3d component = pose.Component(toe.bone);
        const Vec3d axis = component.rotation.RotateVector(toe.axis);
        const double lift = floor_math::ToeLiftAngle(
            component.translation, component.translation + component.rotation.RotateVector(toe.end),
            axis);
        const OneEuroSettings filter{
            .cutoffFrequency = static_cast<double>(settings.toeCutoffFrequency),
            .responsiveness = static_cast<double>(settings.toeResponsiveness),
            .velocityCutoffFrequency = static_cast<double>(settings.toeVelocityCutoffFrequency)};
        const double angle = angles[index].Update(lift, frame.deltaSeconds, filter) *
                             static_cast<double>(step.alpha) * static_cast<double>(settings.alpha) *
                             static_cast<double>(settings.toeAlpha);
        if (angle == 0.0) {
            continue;
        }

        component.rotation =
            ik_math::Renormalize(Quatd::FromUnitAxisAngle(axis, angle) * component.rotation);
        isMoved = pose.MoveBone(toe.bone, component) && isMoved;
    }

    return isMoved;
}

const void* FloorGoalStep::MemoryKind() const noexcept {
    return NativeTypeKey<FloorGoalStep>();
}

void FloorGoalStep::CarryMemory(const RetargetGoalStep& before, RetargetStepWork& beforeWork,
                                RetargetStepWork& work) const noexcept {
    const Array<Toe>& oldToes = static_cast<const FloorGoalStep&>(before).toes_;
    const Array<OneEuroFilter>& oldAngles = static_cast<const FloorGoalWork&>(beforeWork).toeAngles;
    Array<OneEuroFilter>& angles = static_cast<FloorGoalWork&>(work).toeAngles;
    for (usize index = 0; index < toes_.Size(); ++index) {
        for (usize old = 0; old < oldToes.Size(); ++old) {
            if (oldToes[old].entry == toes_[index].entry &&
                oldToes[old].bone == toes_[index].bone) {
                angles[index] = oldAngles[old];
            }
        }
    }
}

} // namespace rocks
