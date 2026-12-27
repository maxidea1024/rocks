#include "FloorGoalStep.h"
#include "FloorGoalWork.h"
#include "ForwardAxisMath.h"
#include "GoalSettingValues.h"

#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <IkRig/IkMath.h>

namespace rocks {

namespace {

// 끝이 이만큼 아래여도 바닥 위로 본다(cm). 바닥에 꼭 놓인 끝이 반올림으로 조금 내려가면 0에
// 가까운 답이 음수가 되어, 발가락이 반대쪽 답으로 뒤집힌다.
constexpr double FloorTolerance = 1.0e-4;
// 끝이 도는 원의 높이가 이보다 작으면 굽혀도 올라가지 않는 것으로 본다(cm). 옆으로 누운 발에서
// 축이 서면 반올림한 높이만 남아, 뜻 없는 각이 나온다.
constexpr double MinimumToeRise = 1.0e-3;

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

// start 둘레에서 axis로 돌릴 때 end의 높이가 0이 되는 가장 작은 양의 각이다(라디안). end가 이미
// 바닥 위에 있거나 위로 돌려서는 닿지 않으면 0이다. 축이 서 있어 높이가 변하지 않아도 0이다.
//
// end는 축 둘레의 원을 돈다. r = end − start일 때 높이는 로드리게스 공식의 z 성분이다:
//   start.z + r.z cosθ + (axis × r).z sinθ + axis.z (axis · r) (1 − cosθ)
//   = a cosθ + b sinθ + c = |(a, b)| cos(θ − atan2(b, a)) + c
double ToeLiftAngle(const Vec3d& start, const Vec3d& end, const Vec3d& axis) noexcept {
    if (end.z >= -FloorTolerance) {
        return 0.0;
    }

    const Vec3d toe = end - start;
    const double fixed = axis.z * Dot(axis, toe);
    const double a = toe.z - fixed;
    const double b = Cross(axis, toe).z;
    const double c = start.z + fixed;
    const double radius = math::Sqrt(a * a + b * b);
    if (radius < MinimumToeRise) {
        return 0.0;
    }

    // 바닥에 닿지 않으면 가장 높이 올라가는 각이다.
    const double phase = math::Atan2(b, a);
    const double spread = math::Acos(math::Clamp(-c / radius, -1.0, 1.0));
    const double first = math::UnwindRadians(phase + spread);
    const double second = math::UnwindRadians(phase - spread);
    if (first < 0.0 || second < 0.0) {
        return math::Max(math::Max(first, second), 0.0);
    }

    return math::Min(first, second);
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
    if (!goal_settings::ClampAlphas({&settings_.alpha}) ||
        !goal_settings::ClampToFloor(
            {&settings_.heightFalloffOffset, &settings_.heightFalloffDistance}, 0.0f)) {
        context.Report(RetargetBindIssue::Kind::InvalidSetting);
        return Result<bool>::Success(false);
    }

    if (settings_.alpha <= 0.0f) {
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
    for (const FloorToeSettings& settings : settings_.toes) {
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
        if (chain == chains_.Size() || chains_[chain].settings.toeAlpha <= 0.0f) {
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

double FloorGoalStep::WeightAt(double sourceHeight) const noexcept {
    const double above = sourceHeight - static_cast<double>(settings_.heightFalloffOffset);
    if (above <= 0.0) {
        return 1.0;
    }

    const double distance = static_cast<double>(settings_.heightFalloffDistance);
    return above < distance ? 1.0 - above / distance : 0.0;
}

void FloorGoalStep::Run(RetargetGoalFrame& frame, RetargetStepWork&) const noexcept {
    for (usize index = 0; index < chains_.Size(); ++index) {
        const GoalChainBinding<FloorGoalSettings>& entry = chains_[index];
        RetargetGoal& goal = frame.goals[entry.chain->GoalIndex()];
        if (!goal.isEnabled) {
            continue;
        }

        const Foot& foot = feet_[index];
        const double alpha =
            static_cast<double>(settings_.alpha) * static_cast<double>(entry.settings.alpha);
        // 바닥 아래로 내려간 원본의 발은 바닥에 있는 것으로 본다.
        const double height = math::Max(entry.chain->SourceEnd(frame).translation.z, 0.0);
        const double wanted =
            height + foot.heightOffset * static_cast<double>(entry.settings.maintainHeightOffset);
        goal.position.z += (wanted - goal.position.z) * (WeightAt(height) * alpha);
        if (!entry.settings.usesFoot) {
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
    Array<OneEuroFilter>& angles = static_cast<FloorGoalWork&>(work).toeAngles;
    IkPose& pose = frame.target;
    bool isMoved = true;
    for (usize index = 0; index < toes_.Size(); ++index) {
        const Toe& toe = toes_[index];
        const GoalChainBinding<FloorGoalSettings>& entry = chains_[toe.chain];
        if (!goals[entry.chain->GoalIndex()].isEnabled || !pose.IsEvaluated(toe.bone)) {
            angles[index].Forget();
            continue;
        }

        Transform3d component = pose.Component(toe.bone);
        const Vec3d axis = component.rotation.RotateVector(toe.axis);
        const double lift =
            ToeLiftAngle(component.translation,
                         component.translation + component.rotation.RotateVector(toe.end), axis);
        const FloorGoalSettings& settings = entry.settings;
        const OneEuroSettings filter{
            .cutoffFrequency = static_cast<double>(settings.toeCutoffFrequency),
            .responsiveness = static_cast<double>(settings.toeResponsiveness),
            .velocityCutoffFrequency = static_cast<double>(settings.toeVelocityCutoffFrequency)};
        const double angle = angles[index].Update(lift, frame.deltaSeconds, filter) *
                             static_cast<double>(settings_.alpha) *
                             static_cast<double>(settings.alpha) *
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

} // namespace rocks
