#include "IkTestRig.h"

#include <Core/Math/MathUtility.h>

namespace rocks::ik_test {

TestRig::TestRig() noexcept
    : names(allocator), boneNames(allocator), parents(allocator), local(allocator),
      evaluated(allocator), goalBones(allocator), goals(allocator), evaluatedBones(allocator),
      hierarchy(allocator), pose(allocator) {
    ready = names.Initialize(NamePoolConfig{}).IsOk();
}

Name TestRig::Intern(StringView text) noexcept {
    auto name = names.TryIntern(text);
    ready = ready && name.IsOk();
    return name ? name.Value() : Name{};
}

uint32 TestRig::Add(StringView name, int32 parent, const Vec3& translation, const Quat& rotation,
                    const Vec3& scale) noexcept {
    ready = ready && boneNames.TryPushBack(Intern(name)).IsOk() &&
            parents.TryPushBack(parent).IsOk() &&
            local.TryPushBack(Transform3f(rotation, translation, scale)).IsOk() &&
            evaluated.TryPushBack(true).IsOk();
    rawBoneCount = static_cast<uint32>(parents.Size());
    return rawBoneCount - 1;
}

usize TestRig::AddGoal(StringView name, uint32 bone) noexcept {
    ready = ready && goalBones.TryPushBack(IkGoalBone{Intern(name), bone}).IsOk() &&
            goals.TryPushBack(IkResolvedGoal{}).IsOk();
    return goals.Size() - 1;
}

bool TestRig::Finish() noexcept {
    IkHierarchyInput input;
    input.names = boneNames.View();
    input.parents = parents.View();
    input.referenceLocal = local.View();
    input.rawBoneCount = rawBoneCount;
    ready = ready && hierarchy.Build(input).IsOk() && pose.Prepare(hierarchy).IsOk();
    if (ready) {
        Reload();
    }

    return ready;
}

void TestRig::Reload() noexcept {
    evaluatedBones.Clear();
    for (usize bone = 0; bone < evaluated.Size(); ++bone) {
        ready = ready &&
                (!evaluated[bone] || evaluatedBones.TryPushBack(static_cast<uint16>(bone)).IsOk());
    }

    pose.Load(local.View(), evaluatedBones.View());
    ResetGoals();
}

void TestRig::ResetGoals() noexcept {
    for (usize goal = 0; goal < goals.Size(); ++goal) {
        goals[goal] = {};
        if (!pose.IsEvaluated(goalBones[goal].bone)) {
            continue;
        }

        const Transform3d& bone = pose.Component(goalBones[goal].bone);
        goals[goal] = {bone.translation, bone.rotation, true};
    }
}

bool TestRig::Bind(IkSolver& solver) noexcept {
    report = {};
    auto bound = solver.Bind(Context(), report);
    return bound && bound.Value();
}

IkSolveOutcome TestRig::Run(IkSolver& solver) noexcept {
    if (!Bind(solver)) {
        ready = false;
        return IkSolveOutcome::Unchanged;
    }

    auto work = solver.CreateWork(allocator);
    if (!work) {
        ready = false;
        return IkSolveOutcome::Unchanged;
    }

    return solver.Solve({goals.View()}, pose, *work.Value());
}

bool TestRig::IsConsistent(double tolerance) const noexcept {
    for (uint32 bone = 0; bone < hierarchy.BoneCount(); ++bone) {
        if (!pose.IsEvaluated(bone)) {
            continue;
        }

        const int32 parent = hierarchy.ParentIndex(bone);
        const Transform3d expected =
            parent < 0 ? pose.Local(bone)
                       : Transform3d::MultiplyDiscardShear(
                             pose.Local(bone), pose.Component(static_cast<uint32>(parent)));
        const Transform3d& actual = pose.Component(bone);
        if (!NearPoint(expected.translation, actual.translation, tolerance) ||
            !NearRotation(expected.rotation, actual.rotation, tolerance) ||
            !expected.scale.Equals(actual.scale, tolerance)) {
            return false;
        }
    }

    return true;
}

ChainRig::ChainRig(RandomStream& random, usize count) noexcept : count(count) {
    static constexpr const char* BoneNames[] = {"b0", "b1", "b2", "b3", "b4", "b5", "b6", "b7"};
    for (usize joint = 0; joint < count; ++joint) {
        const Vec3d step = joint == 0 ? RandomVector(random, 50.0)
                                      : RandomVector(random, 1.0).NormalizedOr(Vec3d::UnitX()) *
                                            (10.0 + random.NextDouble01() * 30.0);
        Add(BoneNames[joint], static_cast<int32>(joint) - 1, Vec3(step),
            Quat(RandomRotation(random)));
    }

    side = Add("side", 1, Vec3(3.0f, 4.0f, 5.0f));
    toe = Add("toe", static_cast<int32>(count) - 1, Vec3(5.0f, 0.0f, 0.0f));
    AddGoal("goal", Last());
    start = Intern("b0");
    end = Intern(BoneNames[count - 1]);
    goal = Intern("goal");
    Finish();
}

double ChainRig::Length(usize joint) const noexcept {
    return Distance(Position(static_cast<uint32>(joint)), Position(static_cast<uint32>(joint) - 1));
}

double ChainRig::Reach() const noexcept {
    double total = 0.0;
    for (usize joint = 1; joint < count; ++joint) {
        total += Length(joint);
    }

    return total;
}

Vec3d RandomVector(RandomStream& random, double range) noexcept {
    const double x = random.NextDouble01() * 2.0 - 1.0;
    const double y = random.NextDouble01() * 2.0 - 1.0;
    const double z = random.NextDouble01() * 2.0 - 1.0;
    return Vec3d(x, y, z) * range;
}

Quatd RandomRotation(RandomStream& random) noexcept {
    const Vec3d axis = RandomVector(random, 1.0).NormalizedOr(Vec3d::UnitX());
    return Quatd::FromUnitAxisAngle(axis, random.NextDouble01() * math::TwoPi<double>);
}

bool NearPoint(const Vec3d& left, const Vec3d& right, double tolerance) noexcept {
    return left.Equals(right, tolerance);
}

bool NearRotation(const Quatd& left, const Quatd& right, double tolerance) noexcept {
    return left.IsFinite() && right.IsFinite() && AngularDistance(left, right) <= tolerance;
}

} // namespace rocks::ik_test
