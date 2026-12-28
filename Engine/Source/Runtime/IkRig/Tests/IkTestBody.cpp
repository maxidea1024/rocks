#include "IkTestBody.h"

#include "../Private/FullBodyIkSolver.h"

#include <Core/Assert.h>
#include <Core/Move.h>

namespace rocks::ik_test {

namespace {

struct BodyBoneShape {
    const char* name;
    int32 parent;
    Vec3d position;
};

constexpr BodyBoneShape BodyShape[BodyBone::Count] = {
    {"Root", -1, Vec3d(0.0, 0.0, 0.0)},
    {"Pelvis", BodyBone::Root, Vec3d(0.0, 0.0, 95.0)},
    {"Spine", BodyBone::Pelvis, Vec3d(-2.0, 0.0, 115.0)},
    {"Chest", BodyBone::Spine, Vec3d(-1.0, 0.0, 135.0)},
    {"Head", BodyBone::Chest, Vec3d(3.0, 0.0, 165.0)},
    {"LeftShoulder", BodyBone::Chest, Vec3d(0.0, 6.0, 148.0)},
    {"LeftUpperArm", BodyBone::LeftShoulder, Vec3d(-2.0, 18.0, 146.0)},
    {"LeftLowerArm", BodyBone::LeftUpperArm, Vec3d(-6.0, 30.0, 120.0)},
    {"LeftHand", BodyBone::LeftLowerArm, Vec3d(4.0, 38.0, 97.0)},
    {"LeftFinger", BodyBone::LeftHand, Vec3d(8.0, 40.0, 88.0)},
    {"RightShoulder", BodyBone::Chest, Vec3d(0.0, -6.0, 148.0)},
    {"RightUpperArm", BodyBone::RightShoulder, Vec3d(-2.0, -18.0, 146.0)},
    {"RightLowerArm", BodyBone::RightUpperArm, Vec3d(-6.0, -30.0, 120.0)},
    {"RightHand", BodyBone::RightLowerArm, Vec3d(4.0, -38.0, 97.0)},
    {"LeftThigh", BodyBone::Pelvis, Vec3d(0.0, 9.0, 90.0)},
    {"LeftCalf", BodyBone::LeftThigh, Vec3d(5.0, 10.0, 49.0)},
    {"LeftFoot", BodyBone::LeftCalf, Vec3d(-3.0, 10.0, 9.0)},
    {"RightThigh", BodyBone::Pelvis, Vec3d(0.0, -9.0, 90.0)},
    {"RightCalf", BodyBone::RightThigh, Vec3d(5.0, -10.0, 49.0)},
    {"RightFoot", BodyBone::RightCalf, Vec3d(-3.0, -10.0, 9.0)},
    {"RightToe", BodyBone::RightFoot, Vec3d(10.0, -11.0, 2.0)},
};

} // namespace

BodyRig::BodyRig(RandomStream& random, double sway) noexcept : settings(allocator) {
    Transform3d component[BodyBone::Count];
    for (uint32 bone = 0; bone < BodyBone::Count; ++bone) {
        const BodyBoneShape& shape = BodyShape[bone];
        component[bone].translation = shape.position + RandomVector(random, sway);
        component[bone].rotation = RandomRotation(random);
        const Transform3d placed =
            shape.parent < 0 ? component[bone]
                             : component[bone].RelativeToDiscardShear(component[shape.parent]);
        const Transform3f stored = placed.RoundToTransform3f();
        Add(shape.name, shape.parent, stored.translation, stored.rotation);
    }

    settings.rootBone = boneNames[BodyBone::Pelvis];
}

StringView BodyRig::BoneName(uint32 bone) noexcept {
    return BodyShape[bone].name;
}

usize BodyRig::AddBodyGoal(uint32 bone, const FullBodyIkGoal& goal) noexcept {
    FullBodyIkGoal named = goal;
    named.goal = boneNames[bone];
    ready = ready && settings.goals.TryPushBack(named).IsOk();
    return AddGoal(BoneName(bone), bone);
}

FullBodyIkBone& BodyRig::BoneSettings(uint32 bone) noexcept {
    for (FullBodyIkBone& setting : settings.bones) {
        if (setting.bone == boneNames[bone]) {
            return setting;
        }
    }

    FullBodyIkBone setting;
    setting.bone = boneNames[bone];
    auto added = settings.bones.TryPushBack(setting);
    ROCKS_ASSERT(added.IsOk());
    return settings.bones.View().Last();
}

IkSolveOutcome BodyRig::Solve() noexcept {
    FullBodyIkSettings copied(allocator);
    ready = ready && CopyFullBodySettings(settings, copied);
    FullBodyIkSolver solver(Move(copied), allocator);
    return Run(solver);
}

void BodyRig::SolveReference(ReferenceRules rules,
                             Transform3d (&transforms)[BodyBone::Count]) noexcept {
    for (uint32 bone = 0; bone < BodyBone::Count; ++bone) {
        transforms[bone] = pose.Component(bone);
        // 본의 회전은 float에서 온 것이라 길이가 1에서 조금 벗어난다. 솔버는 맞춰서 읽는다.
        auto normalized = transforms[bone].rotation.TryNormalize();
        ROCKS_ASSERT(normalized.IsOk());
        transforms[bone].rotation = normalized.Value();
    }

    ReferenceEffector effectors[MaximumReferenceEffectors];
    for (usize goal = 0; goal < goals.Size(); ++goal) {
        effectors[goal] = {goalBones[goal].bone, goals[goal].position, goals[goal].rotation,
                           settings.goals[goal]};
    }

    ReferenceSolveFullBody(hierarchy, transforms,
                           static_cast<uint32>(hierarchy.FindBone(settings.rootBone)),
                           Span<const ReferenceEffector>(effectors, goals.Size()), settings, rules);
}

double BodyRig::Missed(usize goal) const noexcept {
    return Distance(Position(goalBones[goal].bone), goals[goal].position);
}

double BodyRig::BoneLength(uint32 bone) const noexcept {
    return Distance(Position(bone), Position(static_cast<uint32>(parents[bone])));
}

bool CopyFullBodySettings(const FullBodyIkSettings& from, FullBodyIkSettings& to) noexcept {
    to.rootBone = from.rootBone;
    to.iterations = from.iterations;
    to.subIterations = from.subIterations;
    to.massMultiplier = from.massMultiplier;
    to.allowsStretch = from.allowsStretch;
    to.rootBehavior = from.rootBehavior;
    to.rootPrePull = from.rootPrePull;
    to.pullChainAlpha = from.pullChainAlpha;
    to.maxAngle = from.maxAngle;
    to.overRelaxation = from.overRelaxation;
    to.goals.Clear();
    to.bones.Clear();
    return to.goals.TryAppend(from.goals.View()).IsOk() &&
           to.bones.TryAppend(from.bones.View()).IsOk();
}

} // namespace rocks::ik_test
