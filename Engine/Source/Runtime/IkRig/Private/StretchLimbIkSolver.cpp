#include "StretchLimbIkSolver.h"

#include "IkBinding.h"
#include "IkChainBend.h"
#include "IkChainWork.h"
#include "IkMath.h"
#include "IkSettings.h"
#include "IkSettingValues.h"

#include <Core/Math/MathUtility.h>

namespace rocks {

// 늘이기 솔버의 작업 메모리다.
class StretchLimbIkWork final : public IkChainWork {
public:
    explicit StretchLimbIkWork(Allocator& allocator) noexcept
        : IkChainWork(allocator), before(allocator), lengths(allocator) {
    }

    // 본의 자리를 옮기기 전이다. 회전을 맞출 때 견준다.
    Array<Vec3d> before;
    // 입력 pose에서 앞 본까지의 길이다(0번은 0).
    Array<double> lengths;
};

namespace {

constexpr usize MinimumStretchBones = 2;
constexpr float MinimumStretchStart = 0.1f;
constexpr int32 MaximumStretchIterations = 100;
// 기준 pose에서 처음과 끝이 이보다 가까우면 선 위의 자리를 정할 수 없다(제곱).
constexpr double MinimumReferenceLengthSquared = 1.0e-4;
// 완전히 접은 사슬의 길이로 보는 최솟값이다(제곱).
constexpr double MinimumSquashLengthSquared = 1.0e-2;

// vector를 maximum보다 길지 않게 줄인다.
Vec3d ClampStretchLength(const Vec3d& vector, double maximum) noexcept {
    const double length = vector.Length();
    return length > maximum ? vector * (maximum / length) : vector;
}

double StretchSquashShape(StretchLimbSquashMode mode, double along) noexcept {
    if (mode == StretchLimbSquashMode::Bulge) {
        const double inside = math::Clamp(along, 0.0, 1.0);
        return 2.0 * math::Sqrt(inside * (1.0 - inside));
    }

    return 1.0;
}

// joint를 anchor에서 length만큼 떨어뜨린다. 거의 겹쳐 있으면 방향을 몰라 그대로 둔다.
void HoldStretchLength(Vec3d& joint, const Vec3d& anchor, double length) noexcept {
    const Vec3d offset = joint - anchor;
    const double current = offset.Length();
    if (current >= math::KindaSmallNumber<double>) {
        joint = anchor + offset * (length / current);
    }
}

} // namespace

Result<bool> StretchLimbIkSolver::Bind(const IkBindContext& context,
                                       IkBindReport& report) noexcept {
    report = {};
    if (!ik_detail::IsFiniteSetting(settings_)) {
        report = {IkBindIssue::InvalidSetting, {}};
        return Result<bool>::Success(false);
    }

    settings_.stretchStartPercent =
        math::Clamp(settings_.stretchStartPercent, MinimumStretchStart, 1.0f);
    settings_.endRotationAlpha = math::Clamp(settings_.endRotationAlpha, 0.0f, 1.0f);
    settings_.iterations = math::Clamp(settings_.iterations, 0, MaximumStretchIterations);
    const int32 goal = ik_detail::FindGoal(context, settings_.goal, report);
    if (goal < 0) {
        return Result<bool>::Success(false);
    }

    goal_ = static_cast<usize>(goal);
    auto gathered = ik_detail::GatherChain(context, settings_.startBone, settings_.endBone,
                                           MinimumStretchBones, chain_, report);
    if (!gathered || !gathered.Value()) {
        return gathered;
    }

    if (auto sized = alongChain_.TryResize(chain_.Size()); !sized) {
        return Result<bool>::Failure(sized.Error());
    }

    squash_.Clear();
    if (auto sized = squash_.TryResize(chain_.Size()); !sized) {
        return Result<bool>::Failure(sized.Error());
    }

    const IkHierarchy& hierarchy = context.hierarchy;
    const Vec3d start = hierarchy.ReferenceComponent(chain_[0]).translation;
    const Vec3d pole = hierarchy.ReferenceComponent(chain_.View().Last()).translation - start;
    referenceLengthSquared_ = pole.LengthSquared();
    const bool hasPole = referenceLengthSquared_ >= MinimumReferenceLengthSquared;
    referenceReach_ = 0.0;
    for (usize link = 0; link < chain_.Size(); ++link) {
        referenceReach_ +=
            link == 0 ? 0.0
                      : Distance(hierarchy.ReferenceComponent(chain_[link]).translation,
                                 hierarchy.ReferenceComponent(chain_[link - 1]).translation);
        // 처음과 끝이 겹친 사슬은 본의 차례로 고르게 나눈다.
        const Vec3d offset = hierarchy.ReferenceComponent(chain_[link]).translation - start;
        alongChain_[link] =
            hasPole ? Dot(offset, pole) / referenceLengthSquared_
                    : static_cast<double>(link) / static_cast<double>(chain_.Size() - 1);
    }

    for (const StretchLimbIkBone& setting : settings_.bones) {
        const int32 bone = hierarchy.FindBone(setting.bone);
        if (bone < 0 || !setting.squashDirection.IsFinite()) {
            report = {bone < 0 ? IkBindIssue::MissingBone : IkBindIssue::InvalidSetting,
                      setting.bone};
            continue;
        }

        bool isFound = false;
        for (usize link = 0; link < chain_.Size(); ++link) {
            if (static_cast<int32>(chain_[link]) == bone) {
                squash_[link] = {Vec3d(setting.squashDirection), true};
                isFound = true;
            }
        }

        if (!isFound) {
            report = {IkBindIssue::BoneNotInChain, setting.bone};
        }
    }

    return Result<bool>::Success(true);
}

Result<UniquePtr<IkSolverWork>>
StretchLimbIkSolver::CreateWork(Allocator& allocator) const noexcept {
    auto work = UniquePtr<StretchLimbIkWork>::TryMake(allocator, allocator);
    if (!work) {
        return Result<UniquePtr<IkSolverWork>>::Failure(work.Error());
    }

    StretchLimbIkWork& limb = *work.Value();
    auto reserved = limb.Reserve(chain_.Size());
    if (reserved) {
        reserved = limb.before.TryResize(chain_.Size());
    }

    if (reserved) {
        reserved = limb.lengths.TryResize(chain_.Size());
    }

    if (!reserved) {
        return Result<UniquePtr<IkSolverWork>>::Failure(reserved.Error());
    }

    return Result<UniquePtr<IkSolverWork>>::Success(Move(work.Value()));
}

Result<UniquePtr<IkSolver>> StretchLimbIkSolver::CloneUnbound(Allocator& allocator) const noexcept {
    return ik_detail::MakeIkSolver(settings_, allocator);
}

IkSolveOutcome StretchLimbIkSolver::Solve(const IkSolveInput& input, IkPose& pose,
                                          IkSolverWork& work) const noexcept {
    const IkResolvedGoal& goal = input.goals[goal_];
    if (!goal.isEnabled || !pose.IsEvaluated(chain_.View().Last())) {
        return IkSolveOutcome::Unchanged;
    }

    if (!goal.IsUsable()) {
        return IkSolveOutcome::Rejected;
    }

    StretchLimbIkWork& limb = static_cast<StretchLimbIkWork&>(work);
    limb.Read(pose, chain_.View());
    const Vec3d start = limb.positions[0];
    const Vec3d toGoal = goal.position - start;
    if (settings_.orientsToGoal) {
        limb.Rotate(ik_detail::RotationBetween(limb.positions.View().Last() - start, toGoal));
    }

    double restLength = 0.0;
    for (usize link = 0; link < chain_.Size(); ++link) {
        limb.before[link] = limb.positions[link];
        limb.lengths[link] =
            link == 0 ? 0.0 : Distance(limb.positions[link], limb.positions[link - 1]);
        restLength += limb.lengths[link];
    }

    // 늘일 수 있으면 정한 비율까지만 펴고, 남은 거리는 마지막에 늘인다.
    const Vec3d unstretched =
        settings_.allowsStretching
            ? ClampStretchLength(toGoal,
                                 restLength * static_cast<double>(settings_.stretchStartPercent))
            : toGoal;
    ShiftAlong(limb, unstretched);
    Squash(limb, restLength);
    if (!settings_.allowsStretching) {
        BendStraight(limb, toGoal, restLength);
    }

    RestoreLengths(limb, start + unstretched);
    if (settings_.allowsStretching) {
        ShiftAlong(limb,
                   settings_.maxStretchDistance >= 0.0f
                       ? ClampStretchLength(
                             toGoal, restLength + static_cast<double>(settings_.maxStretchDistance))
                       : toGoal);
    }

    for (usize link = 0; link + 1 < chain_.Size(); ++link) {
        limb.rotations[link] =
            ik_detail::RotationBetween(limb.before[link + 1] - limb.before[link],
                                       limb.positions[link + 1] - limb.positions[link]) *
            limb.rotations[link];
    }

    Quatd& endRotation = limb.rotations.View().Last();
    endRotation = ik_detail::BlendRotation(endRotation, goal.rotation,
                                           static_cast<double>(settings_.endRotationAlpha));
    return pose.MoveBones(chain_.View(), limb.positions.View(), limb.rotations.View())
               ? IkSolveOutcome::Changed
               : IkSolveOutcome::Rejected;
}

void StretchLimbIkSolver::ShiftAlong(StretchLimbIkWork& work, const Vec3d& pole) const noexcept {
    const Vec3d change = pole - (work.positions.View().Last() - work.positions[0]);
    for (usize link = 1; link < chain_.Size(); ++link) {
        work.positions[link] += change * alongChain_[link];
    }
}

void StretchLimbIkSolver::Squash(StretchLimbIkWork& work, double restLength) const noexcept {
    const Vec3d start = work.positions[0];
    const Vec3d pole = work.positions.View().Last() - start;
    const double lengthSquared = math::Max(MinimumSquashLengthSquared, pole.LengthSquared());
    // 크기를 바꾼 뼈대에서는 접지 않은 길이도 그만큼 다르다.
    const double fullLengthSquared =
        referenceReach_ > 0.0 ? referenceLengthSquared_ * math::Square(restLength / referenceReach_)
                              : referenceLengthSquared_;
    if (settings_.squashMode == StretchLimbSquashMode::None || lengthSquared >= fullLengthSquared) {
        return;
    }

    const Vec3d direction = ik_detail::SafeNormal(pole);
    const double amount =
        static_cast<double>(settings_.squashStrength) * (1.0 - lengthSquared / fullLengthSquared);
    for (usize link = 1; link + 1 < chain_.Size(); ++link) {
        const Vec3d offset = work.positions[link] - start;
        const Vec3d outward =
            squash_[link].isSet
                ? work.rotations[link].RotateVector(squash_[link].local)
                : ik_detail::SafeNormal(offset - ProjectOntoUnit(offset, direction));
        work.positions[link] +=
            outward * (amount * StretchSquashShape(settings_.squashMode, alongChain_[link]));
    }
}

void StretchLimbIkSolver::BendStraight(StretchLimbIkWork& work, const Vec3d& pole,
                                       double restLength) const noexcept {
    const Vec3d direction = ik_detail::SafeNormal(pole);
    if (direction == Vec3d::Zero() || pole.Length() >= restLength) {
        return;
    }

    double offset = 0.0;
    const Vec3d middle = work.positions[ik_detail::FarthestFromLine(
                             work.positions.View(), work.positions[0] + pole, offset)] -
                         work.positions[0];
    const Vec3d bent = (middle - ProjectOntoUnit(middle, direction))
                           .NormalizedOr(Vec3d::Zero(), ik_detail::MinimumBendOffset);
    ik_detail::BendStraightChain(
        work.positions.View(),
        bent != Vec3d::Zero() ? bent : ik_detail::StraightLimbBend(direction, work.rotations[0]),
        offset, restLength);
}

void StretchLimbIkSolver::RestoreLengths(StretchLimbIkWork& work, const Vec3d& end) const noexcept {
    const usize count = chain_.Size();
    // 늘일 수 없으면 되풀이하지 않아도 앞에서 뒤로 한 번은 잇는다. 그러지 않으면 목표까지 늘어난다.
    if (settings_.allowsStretching && (count == MinimumStretchBones || settings_.iterations == 0)) {
        return;
    }

    const Vec3d start = work.positions[0];
    // 앞에서 뒤로 잇는 것으로 시작하고 끝낸다. 그래서 뼈의 길이가 마지막에 맞는다.
    for (int32 pass = 0; pass <= settings_.iterations; ++pass) {
        work.positions[0] = start;
        for (usize link = 1; link < count; ++link) {
            HoldStretchLength(work.positions[link], work.positions[link - 1], work.lengths[link]);
        }

        if (pass == settings_.iterations) {
            break;
        }

        work.positions[count - 1] = end;
        for (usize link = count - 1; link-- > 0;) {
            HoldStretchLength(work.positions[link], work.positions[link + 1],
                              work.lengths[link + 1]);
        }
    }
}

} // namespace rocks
