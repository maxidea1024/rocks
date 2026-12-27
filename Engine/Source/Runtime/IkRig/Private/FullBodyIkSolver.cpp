#include "FullBodyIkSolver.h"

#include "FullBodyIkRun.h"
#include "FullBodyIkWork.h"
#include "IkBinding.h"
#include "IkMath.h"

#include <Base/InitializerList.h>
#include <Core/Algorithms.h>
#include <Core/Assert.h>
#include <Core/Math/MathUtility.h>

namespace rocks {

namespace {

constexpr int32 MaximumFullBodyIterations = 1000;
// 보통 10까지 쓴다. 이보다 크면 1 m 길이의 막대도 움직일 수 없는 것이 된다.
constexpr float MaximumMassMultiplier = 100.0f;
constexpr float MaximumTurnPerStep = 45.0f;
constexpr float MaximumOverRelaxation = 2.0f;
constexpr float MaximumLimitAngle = 180.0f;
// 범위의 폭이 이보다 좁으면 막힌 축으로 본다(도).
constexpr float NarrowestLimit = 2.0f;
// 무게가 0인 막대가 없게 하는 바닥값과, 뼈의 길이(cm)를 무게로 바꾸는 비율이다. UE와 같다.
constexpr double MinimumBodyMass = 0.5;
constexpr double BodyMassPerLength = 100.0;

bool IsFiniteLimit(const FullBodyIkLimit& limit) noexcept {
    return math::IsFinite(limit.minimum) && math::IsFinite(limit.maximum);
}

bool IsFiniteBone(const FullBodyIkBone& bone) noexcept {
    return math::IsFinite(bone.rotationStiffness) && math::IsFinite(bone.positionStiffness) &&
           IsFiniteLimit(bone.limitX) && IsFiniteLimit(bone.limitY) && IsFiniteLimit(bone.limitZ) &&
           bone.preferredAngles.IsFinite();
}

FullBodyIkAxis BoundAxis(const FullBodyIkLimit& limit) noexcept {
    const float minimum = math::Clamp(limit.minimum, -MaximumLimitAngle, 0.0f);
    const float maximum = math::Clamp(limit.maximum, 0.0f, MaximumLimitAngle);
    FullBodyIkAxis axis;
    axis.isLocked =
        limit.mode == FullBodyIkLimitMode::Locked ||
        (limit.mode == FullBodyIkLimitMode::Limited && maximum - minimum < NarrowestLimit);
    axis.isLimited = limit.mode == FullBodyIkLimitMode::Limited && !axis.isLocked;
    axis.minimum = math::DegreesToRadians(static_cast<double>(minimum));
    axis.maximum = math::DegreesToRadians(static_cast<double>(maximum));
    return axis;
}

// 막힌 축이 하나뿐이면 그 축의 범위를 0으로 한다. 경첩과 고정은 막힌 축이 둘 이상일 때다.
void LimitLoneLock(FullBodyIkJoint& joint) noexcept {
    FullBodyIkAxis* locked = nullptr;
    for (FullBodyIkAxis* axis : {&joint.x, &joint.y, &joint.z}) {
        if (!axis->isLocked) {
            continue;
        }

        if (locked != nullptr) {
            return;
        }

        locked = axis;
    }

    if (locked != nullptr) {
        *locked = {};
        locked->isLimited = true;
    }
}

float ClampUnit(float value) noexcept {
    return math::Clamp(value, 0.0f, 1.0f);
}

Vec3 ClampUnit(const Vec3& value) noexcept {
    return Vec3(ClampUnit(value.x), ClampUnit(value.y), ClampUnit(value.z));
}

// 전신 솔버가 움직일 수 있는 본인지 본다. 아니면 부모를 따라간다.
bool CanHaveBody(const IkBindContext& context, uint32 bone) noexcept {
    return !context.hierarchy.IsVirtual(bone) &&
           (context.excluded.IsEmpty() || !context.excluded[bone]);
}

// 풀지 않는 본을 건너뛴 부모다. bone은 root의 자손이어야 한다.
uint32 SolvedParent(const IkBindContext& context, uint32 root, uint32 bone) noexcept {
    do {
        bone = static_cast<uint32>(context.hierarchy.ParentIndex(bone));
    } while (bone != root && !CanHaveBody(context, bone));

    return bone;
}

} // namespace

bool FullBodyIkSolver::ClampSettings() noexcept {
    FullBodyIkRootPrePull& pull = settings_.rootPrePull;
    if (!math::IsFinite(settings_.massMultiplier) || !math::IsFinite(settings_.pullChainAlpha) ||
        !math::IsFinite(settings_.maxAngle) || !math::IsFinite(settings_.overRelaxation) ||
        !math::IsFinite(pull.positionAlpha) || !math::IsFinite(pull.rotationAlpha) ||
        !pull.positionAxisAlpha.IsFinite() || !pull.rotationAxisAlpha.IsFinite()) {
        return false;
    }

    settings_.iterations = math::Clamp(settings_.iterations, 0, MaximumFullBodyIterations);
    settings_.subIterations = math::Clamp(settings_.subIterations, 0, MaximumFullBodyIterations);
    settings_.massMultiplier = math::Clamp(settings_.massMultiplier, 0.0f, MaximumMassMultiplier);
    settings_.pullChainAlpha = ClampUnit(settings_.pullChainAlpha);
    settings_.maxAngle = math::Clamp(settings_.maxAngle, 0.0f, MaximumTurnPerStep);
    settings_.overRelaxation = math::Clamp(settings_.overRelaxation, 1.0f, MaximumOverRelaxation);
    pull.positionAlpha = ClampUnit(pull.positionAlpha);
    pull.rotationAlpha = ClampUnit(pull.rotationAlpha);
    pull.positionAxisAlpha = ClampUnit(pull.positionAxisAlpha);
    pull.rotationAxisAlpha = ClampUnit(pull.rotationAxisAlpha);
    return true;
}

Result<bool> FullBodyIkSolver::Bind(const IkBindContext& context, IkBindReport& report) noexcept {
    report = {};
    targets_.Clear();
    if (!ClampSettings()) {
        report = {IkBindIssue::InvalidSetting, {}};
        return Result<bool>::Success(false);
    }

    const int32 root = ik_detail::FindMovableBone(context, settings_.rootBone, report);
    if (root < 0) {
        return Result<bool>::Success(false);
    }

    if (!CanHaveBody(context, static_cast<uint32>(root))) {
        report = {IkBindIssue::ExcludedBone, settings_.rootBone};
        return Result<bool>::Success(false);
    }

    auto bound = BindTargets(context, static_cast<uint32>(root), report);
    if (!bound || !bound.Value()) {
        return bound;
    }

    if (auto joined = BindJoints(context, static_cast<uint32>(root)); !joined) {
        return Result<bool>::Failure(joined.Error());
    }

    BindBoneSettings(context, report);
    return bound;
}

Result<bool> FullBodyIkSolver::BindTargets(const IkBindContext& context, uint32 root,
                                           IkBindReport& report) noexcept {
    for (const FullBodyIkGoal& setting : settings_.goals) {
        if (!math::IsFinite(setting.strengthAlpha) || !math::IsFinite(setting.pullChainAlpha) ||
            !math::IsFinite(setting.pinRotation)) {
            report = {IkBindIssue::InvalidSetting, setting.goal};
            continue;
        }

        const int32 goal = ik_detail::FindGoal(context, setting.goal, report);
        if (goal < 0) {
            continue;
        }

        FullBodyIkTarget target;
        target.goal = static_cast<usize>(goal);
        target.bone = context.goals[target.goal].bone;
        if (!context.hierarchy.IsAncestorOrSelf(root, target.bone)) {
            report = {IkBindIssue::NotAnAncestor, setting.goal};
            continue;
        }

        target.chainDepth = math::Max(setting.chainDepth, 0);
        target.strengthAlpha = static_cast<double>(ClampUnit(setting.strengthAlpha));
        target.pullChainAlpha = static_cast<double>(ClampUnit(setting.pullChainAlpha));
        target.pinRotation = static_cast<double>(ClampUnit(setting.pinRotation));
        if (auto added = targets_.TryPushBack(target); !added) {
            return Result<bool>::Failure(added.Error());
        }
    }

    if (targets_.IsEmpty() && report.issue == IkBindIssue::None) {
        report = {IkBindIssue::MissingGoal, {}};
    }

    return Result<bool>::Success(!targets_.IsEmpty());
}

Result<void> FullBodyIkSolver::BindJoints(const IkBindContext& context, uint32 root) noexcept {
    // 본마다의 막대 번호다. 아직 번호가 없는 풀 본은 Wanted다.
    constexpr int32 None = -1;
    constexpr int32 Wanted = -2;
    const IkHierarchy& hierarchy = context.hierarchy;
    Array<int32> bodyOf(joints_.GetAllocator());
    if (auto sized = bodyOf.TryResize(hierarchy.BoneCount()); !sized) {
        return sized;
    }

    for (int32& body : bodyOf) {
        body = None;
    }

    Array<bool> isTarget(joints_.GetAllocator());
    if (auto sized = isTarget.TryResize(hierarchy.BoneCount()); !sized) {
        return sized;
    }

    bodyOf[root] = Wanted;
    for (const FullBodyIkTarget& target : targets_) {
        isTarget[target.bone] = true;
        for (uint32 bone = target.bone; bone != root;) {
            bone = SolvedParent(context, root, bone);
            bodyOf[bone] = Wanted;
        }
    }

    joints_.Clear();
    order_.Clear();
    outputs_.Clear();
    Array<uint32> depths(joints_.GetAllocator());
    const auto visit = [&](uint32 bone) noexcept -> Result<void> {
        if (bodyOf[bone] == Wanted) {
            FullBodyIkJoint joint;
            joint.bone = bone;
            joint.parent = bone == root ? None : bodyOf[SolvedParent(context, root, bone)];
            const uint32 depth =
                joint.parent < 0 ? 0 : depths[static_cast<usize>(joint.parent)] + 1;
            bodyOf[bone] = static_cast<int32>(joints_.Size());
            if (auto added = depths.TryPushBack(depth); !added) {
                return added;
            }

            if (auto added = joints_.TryPushBack(joint); !added) {
                return added;
            }

            if (bone != root) {
                if (auto added = order_.TryPushBack(static_cast<uint32>(bodyOf[bone])); !added) {
                    return added;
                }
            }
        }

        return bodyOf[bone] >= 0 || isTarget[bone] ? outputs_.TryPushBack({bone, bodyOf[bone]})
                                                   : Result<void>::Success();
    };
    if (auto visited = visit(root); !visited) {
        return visited;
    }

    for (const uint32 bone : hierarchy.Descendants(root)) {
        if (auto visited = visit(bone); !visited) {
            return visited;
        }
    }

    algo::Sort(order_.View(), [&](uint32 left, uint32 right) noexcept {
        return depths[left] != depths[right] ? depths[left] > depths[right] : left < right;
    });
    for (FullBodyIkTarget& target : targets_) {
        target.ownBody = bodyOf[target.bone];
        target.body = static_cast<usize>(
            target.bone == root ? bodyOf[root] : bodyOf[SolvedParent(context, root, target.bone)]);
    }

    return Result<void>::Success();
}

void FullBodyIkSolver::BindBoneSettings(const IkBindContext& context,
                                        IkBindReport& report) noexcept {
    for (const FullBodyIkBone& setting : settings_.bones) {
        const int32 bone = context.hierarchy.FindBone(setting.bone);
        if (bone < 0 || !IsFiniteBone(setting)) {
            report = {bone < 0 ? IkBindIssue::MissingBone : IkBindIssue::InvalidSetting,
                      setting.bone};
            continue;
        }

        bool isFound = false;
        for (FullBodyIkJoint& joint : joints_) {
            if (joint.bone != static_cast<uint32>(bone)) {
                continue;
            }

            joint.rotationStiffness = static_cast<double>(ClampUnit(setting.rotationStiffness));
            joint.positionStiffness = static_cast<double>(ClampUnit(setting.positionStiffness));
            joint.x = BoundAxis(setting.limitX);
            joint.y = BoundAxis(setting.limitY);
            joint.z = BoundAxis(setting.limitZ);
            LimitLoneLock(joint);
            joint.usesPreferredAngles = setting.usesPreferredAngles;
            joint.preferredAngles = Rotator<double>(static_cast<double>(setting.preferredAngles.y),
                                                    static_cast<double>(setting.preferredAngles.z),
                                                    static_cast<double>(setting.preferredAngles.x));
            isFound = true;
        }

        if (!isFound) {
            report = {IkBindIssue::BoneNotInChain, setting.bone};
        }
    }
}

Result<UniquePtr<IkSolverWork>> FullBodyIkSolver::CreateWork(Allocator& allocator) const noexcept {
    auto work = UniquePtr<FullBodyIkWork>::TryMake(allocator, allocator);
    if (!work) {
        return Result<UniquePtr<IkSolverWork>>::Failure(work.Error());
    }

    if (auto reserved = work.Value()->Reserve(joints_.Size(), targets_.Size(), outputs_.Size());
        !reserved) {
        return Result<UniquePtr<IkSolverWork>>::Failure(reserved.Error());
    }

    return Result<UniquePtr<IkSolverWork>>::Success(Move(work.Value()));
}

IkSolveOutcome FullBodyIkSolver::Solve(const IkSolveInput& input, IkPose& pose,
                                       IkSolverWork& work) const noexcept {
    FullBodyIkWork& body = static_cast<FullBodyIkWork&>(work);
    // 이 솔버가 지금 연결된 메시로 만든 작업 메모리여야 한다.
    ROCKS_ASSERT(body.bodies.Size() == joints_.Size() && body.pins.Size() == targets_.Size() &&
                 body.bones.Size() == outputs_.Size());
    if (!ReadGoals(input, pose, body)) {
        return IkSolveOutcome::Rejected;
    }

    if (IsAtRest(pose, body)) {
        return IkSolveOutcome::Unchanged;
    }

    ReadPose(pose, body);
    FindChains(body);
    ClampTargets(body);
    FullBodyIkRun(settings_, joints_.View(), order_.View(), targets_.View(), body.bodies.View(),
                  body.pins.View())
        .Solve(body.points.View(), body.movedPoints.View());
    return Write(pose, body);
}

bool FullBodyIkSolver::ReadGoals(const IkSolveInput& input, const IkPose& pose,
                                 FullBodyIkWork& work) const noexcept {
    for (usize index = 0; index < targets_.Size(); ++index) {
        const FullBodyIkTarget& target = targets_[index];
        const IkResolvedGoal& goal = input.goals[target.goal];
        FullBodyIkPin& pin = work.pins[index];
        pin = {};
        if (!goal.isEnabled) {
            continue;
        }

        if (!goal.IsUsable()) {
            return false;
        }

        pin.isActive = true;
        pin.inputPosition = pose.Component(target.bone).translation;
        pin.target = goal.position;
        pin.targetRotation = goal.rotation;
    }

    return true;
}

bool FullBodyIkSolver::IsAtRest(const IkPose& pose, const FullBodyIkWork& work) const noexcept {
    for (usize index = 0; index < targets_.Size(); ++index) {
        const FullBodyIkPin& pin = work.pins[index];
        if (pin.isActive &&
            (pin.target != pin.inputPosition ||
             (targets_[index].pinRotation > 0.0 &&
              pin.targetRotation != pose.Component(targets_[index].bone).rotation))) {
            return false;
        }
    }

    return true;
}

void FullBodyIkSolver::ReadPose(const IkPose& pose, FullBodyIkWork& work) const noexcept {
    for (FullBodyIkBody& body : work.bodies) {
        body = {};
    }

    // 켜진 목표에서 맨 위 본까지의 막대만 쓴다.
    work.bodies[0].isUsed = true;
    work.bodies[0].endsChain = true;
    for (usize index = 0; index < targets_.Size(); ++index) {
        const FullBodyIkTarget& target = targets_[index];
        for (int32 link = work.pins[index].isActive ? static_cast<int32>(target.body) : 0; link > 0;
             link = joints_[static_cast<usize>(link)].parent) {
            work.bodies[static_cast<usize>(link)].isUsed = true;
        }
    }

    // 막대는 본과 풀 자식들의 가운데에 있고 무게는 자식까지의 길이의 합이다. 자식의 수와 합을
    // position과 inverseMass, chain 표시에 모은 뒤 고친다.
    const auto addChild = [&](usize parent, const Vec3d& position, double length) noexcept {
        FullBodyIkBody& body = work.bodies[parent];
        body.endsChain = body.endsChain || body.childCount > 0;
        ++body.childCount;
        body.position += position;
        body.inverseMass += length;
    };
    for (usize index = 0; index < joints_.Size(); ++index) {
        FullBodyIkBody& body = work.bodies[index];
        if (!body.isUsed) {
            continue;
        }

        const Transform3d& bone = pose.Component(joints_[index].bone);
        body.inputRotation = ik_detail::Renormalize(bone.rotation);
        body.rotation = body.inputRotation;
        body.inputBonePosition = bone.translation;
        body.position += bone.translation;
        if (index > 0) {
            const usize parent = static_cast<usize>(joints_[index].parent);
            body.length = Distance(bone.translation, work.bodies[parent].inputBonePosition);
            addChild(parent, bone.translation, body.length);
        }
    }

    for (usize index = 0; index < targets_.Size(); ++index) {
        const FullBodyIkTarget& target = targets_[index];
        FullBodyIkPin& pin = work.pins[index];
        if (!pin.isActive) {
            continue;
        }

        const bool hasOwnBody =
            target.ownBody >= 0 && work.bodies[static_cast<usize>(target.ownBody)].isUsed;
        if (hasOwnBody) {
            work.bodies[static_cast<usize>(target.ownBody)].endsChain = true;
        }

        if (target.ownBody == 0) {
            continue;
        }

        pin.length = Distance(pin.inputPosition, work.bodies[target.body].inputBonePosition);
        // 같은 본의 목표가 둘이어도 자식은 하나다.
        bool isCounted = hasOwnBody;
        for (usize other = 0; other < index && !isCounted; ++other) {
            isCounted = work.pins[other].isActive && targets_[other].bone == target.bone;
        }

        if (!isCounted) {
            addChild(target.body, pin.inputPosition, pin.length);
        }
    }

    for (usize index = 0; index < joints_.Size(); ++index) {
        FullBodyIkBody& body = work.bodies[index];
        if (!body.isUsed) {
            continue;
        }

        body.position /= static_cast<double>(body.childCount) + 1.0;
        body.boneOffset = body.inputRotation.UnrotateVector(body.inputBonePosition - body.position);
        body.inverseMass =
            1.0 / math::Max(MinimumBodyMass, body.inverseMass *
                                                 static_cast<double>(settings_.massMultiplier) *
                                                 BodyMassPerLength);
        if (index > 0) {
            const FullBodyIkBody& parent = work.bodies[static_cast<usize>(joints_[index].parent)];
            body.offsetInParent =
                parent.inputRotation.UnrotateVector(body.inputBonePosition - parent.position);
        }
    }

    for (usize index = 0; index < targets_.Size(); ++index) {
        const FullBodyIkBody& body = work.bodies[targets_[index].body];
        work.pins[index].offset =
            body.inputRotation.UnrotateVector(work.pins[index].inputPosition - body.position);
    }

    if (settings_.rootBehavior == FullBodyIkRootBehavior::PinToInput) {
        work.bodies[0].inverseMass = 0.0;
    }
}

void FullBodyIkSolver::FindChains(FullBodyIkWork& work) const noexcept {
    for (usize index = 0; index < targets_.Size(); ++index) {
        const FullBodyIkTarget& target = targets_[index];
        FullBodyIkPin& pin = work.pins[index];
        if (!pin.isActive) {
            continue;
        }

        double length = pin.length;
        int32 depth = 0;
        for (int32 link = static_cast<int32>(target.body);
             !work.bodies[static_cast<usize>(link)].endsChain &&
             (target.chainDepth == 0 || depth < target.chainDepth);
             link = joints_[static_cast<usize>(link)].parent) {
            FullBodyIkBody& body = work.bodies[static_cast<usize>(link)];
            body.isInChain = true;
            pin.chainRoot = link;
            pin.chainReach += length;
            length = body.length;
            ++depth;
        }

        if (pin.chainRoot >= 0) {
            pin.chainLength = Distance(work.bodies[static_cast<usize>(pin.chainRoot)].position,
                                       pin.inputPosition);
        }
    }
}

void FullBodyIkSolver::ClampTargets(FullBodyIkWork& work) const noexcept {
    if (settings_.rootBehavior != FullBodyIkRootBehavior::PinToInput || settings_.allowsStretch) {
        return;
    }

    const Vec3d root = work.bodies[0].inputBonePosition;
    for (usize index = 0; index < targets_.Size(); ++index) {
        FullBodyIkPin& pin = work.pins[index];
        double reach = pin.length;
        for (int32 link = static_cast<int32>(targets_[index].body); link > 0;
             link = joints_[static_cast<usize>(link)].parent) {
            reach += work.bodies[static_cast<usize>(link)].length;
        }

        const Vec3d offset = pin.target - root;
        const double distance = offset.Length();
        if (distance > reach) {
            pin.target = root + offset * (reach / distance);
        }
    }
}

IkSolveOutcome FullBodyIkSolver::Write(IkPose& pose, FullBodyIkWork& work) const noexcept {
    usize count = 0;
    for (const Output& output : outputs_) {
        // 같은 본의 목표가 여럿이면 마지막 것의 회전을 쓴다.
        int32 goal = -1;
        for (usize index = 0; index < targets_.Size(); ++index) {
            if (work.pins[index].isActive && targets_[index].bone == output.bone) {
                goal = static_cast<int32>(index);
            }
        }

        const bool hasBody =
            output.body >= 0 && work.bodies[static_cast<usize>(output.body)].isUsed;
        if (!hasBody && goal < 0) {
            continue;
        }

        Vec3d position;
        Quatd rotation;
        if (hasBody) {
            const FullBodyIkBody& body = work.bodies[static_cast<usize>(output.body)];
            position = body.position + body.rotation.RotateVector(body.boneOffset);
            rotation = body.rotation;
        } else {
            // 막대가 없는 목표의 본은 부모 막대를 따라간다. 핀의 자리가 곧 본의 자리다.
            const FullBodyIkTarget& target = targets_[static_cast<usize>(goal)];
            const FullBodyIkBody& body = work.bodies[target.body];
            position = body.position +
                       body.rotation.RotateVector(work.pins[static_cast<usize>(goal)].offset);
            rotation = body.rotation * body.inputRotation.Conjugate() *
                       ik_detail::Renormalize(pose.Component(output.bone).rotation);
        }

        // 붙들어 둔 맨 위 본은 자기 목표의 회전도 따르지 않는다.
        const bool isPinnedRoot =
            output.body == 0 && settings_.rootBehavior == FullBodyIkRootBehavior::PinToInput;
        if (goal >= 0 && !isPinnedRoot) {
            rotation = ik_detail::BlendRotation(rotation,
                                                work.pins[static_cast<usize>(goal)].targetRotation,
                                                targets_[static_cast<usize>(goal)].pinRotation);
        }

        work.bones[count] = output.bone;
        work.positions[count] = position;
        work.rotations[count] = rotation;
        ++count;
    }

    return pose.MoveBones(work.bones.View().Left(count), work.positions.View().Left(count),
                          work.rotations.View().Left(count))
               ? IkSolveOutcome::Changed
               : IkSolveOutcome::Rejected;
}

} // namespace rocks
