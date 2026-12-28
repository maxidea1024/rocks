#include "AlignPoleStep.h"
#include "ChainMoveWork.h"
#include "GoalSettingValues.h"

#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Quaternion.h>
#include <Core/Move.h>
#include <IkRig/IkMath.h>
#include <PoseRetarget/AlignPoleSettings.generated.h>
#include <PoseRetarget/AlignPoleStepSettings.generated.h>
#include <PoseRetarget/RetargetDrivenCopy.h>

namespace rocks {

namespace {

// 사슬 축에 수직인 면에 내린 극이 이보다 짧으면 방향을 잴 수 없다.
constexpr double MinimumPoleLength = 1.0e-4;
// 사슬이 이보다 덜 굽었으면(본이 사슬 축에서 벗어난 거리를 사슬의 폭으로 나눈 것) 굽는 축을 믿을 수
// 없다.
constexpr double MinimumBend = 0.01;

using AlignPoleDriven = RetargetDrivenCopy<AlignPoleStepSettings, AlignPoleSettings>;

bool PrepareAlignPole(AlignPoleStepSettings& settings) noexcept {
    return goal_settings::ClampAlphas({&settings.alpha});
}

bool PrepareAlignPoleChain(AlignPoleSettings& settings) noexcept {
    return goal_settings::ClampAlphas({&settings.alpha}) && math::IsFinite(settings.angleOffset);
}

bool AlignsPole(const AlignPoleSettings& settings) noexcept {
    return settings.isEnabled && (settings.alpha > 0.0f || settings.angleOffset != 0.0f);
}

// direction에서 axis(단위) 쪽의 성분을 뺀 것이다.
Vec3d AcrossAxis(const Vec3d& direction, const Vec3d& axis) noexcept {
    return direction - axis * Dot(direction, axis);
}

} // namespace

Result<UniquePtr<RetargetStep>> AlignPoleStep::Make(const AlignPoleStepSettings& settings,
                                                    Allocator& allocator) noexcept {
    using Made = Result<UniquePtr<RetargetStep>>;
    auto made = UniquePtr<AlignPoleStep>::TryMake(allocator, allocator);
    if (!made) {
        return Made::Failure(made.Error());
    }

    made.Value()->settings_.alpha = settings.alpha;
    if (auto copied = made.Value()->settings_.chains.TryAppend(settings.chains.View()); !copied) {
        return Made::Failure(copied.Error());
    }

    return Made::Success(Move(made.Value()));
}

Result<UniquePtr<RetargetStep>> AlignPoleStep::CloneUnbound(Allocator& allocator) const noexcept {
    return Make(settings_, allocator);
}

Optional<double> AlignPoleStep::AngleBetween(const Line& source, const Line& target,
                                             const Pole& pole) noexcept {
    const Vec3d axis = ik_math::SafeNormal(target.span);
    if (axis == Vec3d::Zero() || ik_math::SafeNormal(source.span) == Vec3d::Zero()) {
        return {};
    }

    // 두 사슬이 다른 쪽으로 뻗어 있어도 견줄 수 있게, 원본의 축을 대상의 축으로 돌린다.
    const Quatd carry = ik_math::RotationBetween(source.span, target.span);
    const Vec3d from = target.rotation.RotateVector(pole.target);
    const Vec3d to = carry.RotateVector(source.rotation.RotateVector(pole.source));
    if (AcrossAxis(from, axis).Length() <= MinimumPoleLength ||
        AcrossAxis(to, axis).Length() <= MinimumPoleLength) {
        return {};
    }

    return ik_math::AngleAround(axis, from, to);
}

Vec3d AlignPoleStep::BendOf(const RetargetSkeleton& skeleton, const RetargetChain& chain) noexcept {
    const Span<const uint32> bones = chain.Bones();
    const Vec3d start = skeleton.PoseComponent(bones[0]).translation;
    const Vec3d span = skeleton.PoseComponent(bones.Last()).translation - start;
    const Vec3d axis = ik_math::SafeNormal(span);
    if (axis == Vec3d::Zero()) {
        return Vec3d::Zero();
    }

    Vec3d bend = Vec3d::Zero();
    for (usize link = 1; link + 1 < bones.Size(); ++link) {
        bend += Cross(skeleton.PoseComponent(bones[link]).translation - start, axis);
    }

    return bend / span.Length();
}

Optional<AlignPoleStep::Pole> AlignPoleStep::ChoosePole(const Line& source, const Vec3d& sourceBend,
                                                        const Line& target,
                                                        const Vec3d& targetBend) noexcept {
    const Vec3d axis = ik_math::SafeNormal(target.span);
    if (axis == Vec3d::Zero() || ik_math::SafeNormal(source.span) == Vec3d::Zero()) {
        return {};
    }

    const Vec3d units[] = {Vec3d::UnitX(), Vec3d::UnitY(), Vec3d::UnitZ()};
    Vec3d targetAxis = Vec3d::Zero();
    double smallest = 2.0;
    for (const Vec3d& unit : units) {
        const Vec3d direction = target.rotation.RotateVector(unit);
        const double along = math::Abs(Dot(direction, axis));
        if (along < smallest) {
            smallest = along;
            targetAxis = direction;
        }
    }

    // 원본의 축을 짓는 법이 달라도, 대상의 축과 가장 비슷한 쪽을 가리키는 축을 고른다.
    const Vec3d wanted = AcrossAxis(targetAxis, axis);
    const Quatd carry = ik_math::RotationBetween(source.span, target.span);
    Vec3d sourceAxis = Vec3d::Zero();
    double nearest = -2.0;
    for (const Vec3d& unit : units) {
        for (const Vec3d& signedUnit : {unit, -unit}) {
            const Vec3d direction = carry.RotateVector(source.rotation.RotateVector(signedUnit));
            const double match = Dot(direction, wanted);
            if (match > nearest) {
                nearest = match;
                sourceAxis = direction;
            }
        }
    }

    // 곧은 사슬은 굽는 축을 알 수 없으므로 본의 축을 쓴다.
    Vec3d bend = wanted;
    if (math::Max(sourceBend.Length(), targetBend.Length()) > MinimumBend) {
        bend =
            sourceBend.Length() > targetBend.Length() ? carry.RotateVector(sourceBend) : targetBend;
    }

    const Vec3d direction = ik_math::SafeNormal(bend);
    Pole pole;
    pole.target = target.rotation.UnrotateVector(direction);
    pole.source = source.rotation.UnrotateVector(carry.UnrotateVector(direction));
    pole.restAngle = ik_math::AngleAround(axis, targetAxis, sourceAxis);
    return pole;
}

Result<bool> AlignPoleStep::Bind(RetargetBindContext& context) noexcept {
    if (!PrepareAlignPole(settings_)) {
        context.Report(RetargetBindIssue::Kind::InvalidSetting);
        return Result<bool>::Success(false);
    }

    if (settings_.alpha <= 0.0f && !context.IsDriven()) {
        return Result<bool>::Success(false);
    }

    Array<StepChainBinding<AlignPoleSettings>> found(chains_.GetAllocator());
    if (auto bound = BindStepChains(
            context, settings_.chains, PrepareAlignPoleChain,
            [](const AlignPoleSettings&) noexcept { return true; }, found);
        !bound) {
        return Result<bool>::Failure(bound.Error());
    }

    for (const StepChainBinding<AlignPoleSettings>& entry : found) {
        const auto lineOf = [](const RetargetSkeleton& skeleton,
                               const RetargetChain& chain) noexcept {
            return Line(skeleton.PoseComponent(chain.Bones()[0]),
                        skeleton.PoseComponent(chain.Bones().Last()));
        };
        const Optional<Pole> pole = ChoosePole(
            lineOf(context.Source(), *entry.source), BendOf(context.Source(), *entry.source),
            lineOf(context.Target(), *entry.target), BendOf(context.Target(), *entry.target));
        if (!pole.HasValue()) {
            context.Report(RetargetBindIssue::Kind::ChainTooShort, entry.settings.chain);
            continue;
        }

        if (!AlignsPole(entry.settings) && !context.IsRowDriven(entry.settings.chain)) {
            continue;
        }

        if (auto added = chains_.TryPushBack(entry); !added) {
            return Result<bool>::Failure(added.Error());
        }

        if (auto added = poles_.TryPushBack(pole.Value()); !added) {
            return Result<bool>::Failure(added.Error());
        }
    }

    return Result<bool>::Success(!chains_.IsEmpty());
}

Result<UniquePtr<RetargetStepWork>> AlignPoleStep::CreateWork(Allocator& allocator) const noexcept {
    return ChainMoveWork::Make(LongestStepChain(chains_), allocator);
}

Result<UniquePtr<RetargetDrivenSettings>>
AlignPoleStep::CreateDrivenSettings(Allocator& allocator) const noexcept {
    return AlignPoleDriven::Make(settings_, PrepareAlignPole, chains_, PrepareAlignPoleChain,
                                 allocator);
}

bool AlignPoleStep::Run(RetargetFrame& frame, RetargetStepWork& work) const noexcept {
    ChainMoveWork& own = static_cast<ChainMoveWork&>(work);
    const AlignPoleStepSettings& step = AlignPoleDriven::StepOf(work, settings_);
    if (step.alpha <= 0.0f) {
        return true;
    }

    IkPose& pose = frame.target;
    bool isMoved = true;
    for (usize index = 0; index < chains_.Size(); ++index) {
        const StepChainBinding<AlignPoleSettings>& entry = chains_[index];
        const AlignPoleSettings& settings = AlignPoleDriven::RowOf(work, index, entry.settings);
        if (!AlignsPole(settings)) {
            continue;
        }

        const Span<const uint32> bones = entry.target->Bones();
        const Span<const uint32> sourceBones = entry.source->Bones();
        if (!pose.IsEvaluated(bones.Last())) {
            continue;
        }

        const Vec3d start = pose.Component(bones[0]).translation;
        const Line target(pose.Component(bones[0]), pose.Component(bones.Last()));
        const Optional<double> angle =
            AngleBetween(Line(frame.source[sourceBones[0]], frame.source[sourceBones.Last()]),
                         target, poles_[index]);
        if (!angle.HasValue()) {
            continue;
        }

        const double wanted = math::UnwindRadians(
            angle.Value() + (settings.keepsOffset ? 0.0 : poles_[index].restAngle));
        const double offset = math::DegreesToRadians(static_cast<double>(settings.angleOffset));
        const Quatd turn =
            Quatd::FromUnitAxisAngle(ik_math::SafeNormal(target.span),
                                     (wanted * static_cast<double>(settings.alpha) + offset) *
                                         static_cast<double>(step.alpha));
        // 끝 본은 축 위에 있다. 회전까지 그대로 두어 손과 발이 제자리에 남게 한다.
        const usize last = bones.Size() - 1;
        for (usize link = 0; link <= last; ++link) {
            const Transform3d& bone = pose.Component(bones[link]);
            own.positions[link] = link == last
                                      ? bone.translation
                                      : start + turn.RotateVector(bone.translation - start);
            own.rotations[link] =
                link == last ? bone.rotation : ik_math::Renormalize(turn * bone.rotation);
        }

        isMoved = pose.MoveBones(bones, own.positions.View().Left(bones.Size()),
                                 own.rotations.View().Left(bones.Size())) &&
                  isMoved;
    }

    return isMoved;
}

} // namespace rocks
