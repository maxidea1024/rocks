#include "IkTestRig.h"

#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>
#include <IkRig/IkGoal.h>
#include <IkRig/IkGoalResolver.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

namespace rocks {

namespace {

using ik_test::NearPoint;
using ik_test::NearRotation;
using ik_test::RandomRotation;
using ik_test::RandomVector;
using ik_test::TestRig;

constexpr double PoseTolerance = 1.0e-4;

// 가지가 섞인 뼈대다. 본의 번호가 가지마다 이어지지 않는다:
//   0 root ─ 1 spine ─ 3 arm ─ 5 hand
//          │         └ 4 head
//          └ 2 leg ─ 6 foot
//   7 가상 본(hand 아래)
struct BranchedRig : TestRig {
    BranchedRig() noexcept {
        RandomStream random(7);
        const auto turn = [&random]() noexcept { return Quat(RandomRotation(random)); };
        Add("root", -1, Vec3(1.0f, 2.0f, 3.0f), turn());
        Add("spine", 0, Vec3(0.0f, 1.0f, 40.0f), turn(), Vec3::Splat(1.5f));
        Add("leg", 0, Vec3(5.0f, 0.0f, -30.0f), turn());
        Add("arm", 1, Vec3(10.0f, 0.0f, 5.0f), turn());
        Add("head", 1, Vec3(0.0f, 0.0f, 20.0f), turn());
        Add("hand", 3, Vec3(25.0f, 1.0f, 0.0f), turn(), Vec3::Splat(0.5f));
        Add("foot", 2, Vec3(0.0f, 2.0f, -40.0f), turn());
        Add("weapon", 5, Vec3(1.0f, 0.0f, 0.0f), turn());
        rawBoneCount = 7;
    }
};

bool SameTransform(const Transform3f& left, const Transform3f& right) noexcept {
    return left.rotation == right.rotation && left.translation == right.translation &&
           left.scale == right.scale;
}

} // namespace

TEST(IkHierarchy_KnowsTheBranches) {
    BranchedRig rig;
    REQUIRE(rig.Finish());
    const IkHierarchy& hierarchy = rig.hierarchy;
    for (uint32 ancestor = 0; ancestor < hierarchy.BoneCount(); ++ancestor) {
        const Span<const uint32> below = hierarchy.Descendants(ancestor);
        usize count = 0;
        for (uint32 bone = 0; bone < hierarchy.BoneCount(); ++bone) {
            // 부모를 하나씩 따라가서 얻은 답과 견준다.
            int32 walk = static_cast<int32>(bone);
            while (walk >= 0 && walk != static_cast<int32>(ancestor)) {
                walk = hierarchy.ParentIndex(static_cast<uint32>(walk));
            }

            const bool expected = walk >= 0;
            CHECK(hierarchy.IsAncestorOrSelf(ancestor, bone) == expected);
            count += expected && bone != ancestor ? 1 : 0;
        }

        REQUIRE(below.Size() == count);
        for (usize index = 0; index < below.Size(); ++index) {
            CHECK(hierarchy.IsAncestorOrSelf(ancestor, below[index]) && below[index] != ancestor);
            // 부모가 자식보다 앞이다.
            for (usize later = index + 1; later < below.Size(); ++later) {
                CHECK(hierarchy.ParentIndex(below[index]) != static_cast<int32>(below[later]));
            }
        }
    }

    CHECK(hierarchy.FindBone(rig.Intern("hand")) == 5);
    CHECK(hierarchy.FindBone(rig.Intern("tail")) == -1);
    CHECK(hierarchy.FindBone(Name{}) == -1);
    CHECK(hierarchy.IsVirtual(7) && !hierarchy.IsVirtual(6));
}

TEST(IkHierarchy_GathersThePath) {
    BranchedRig rig;
    REQUIRE(rig.Finish());
    const IkHierarchy& hierarchy = rig.hierarchy;
    Array<uint32> path(rig.allocator);
    for (uint32 ancestor = 0; ancestor < hierarchy.BoneCount(); ++ancestor) {
        for (uint32 bone = 0; bone < hierarchy.BoneCount(); ++bone) {
            if (!hierarchy.IsAncestorOrSelf(ancestor, bone)) {
                continue;
            }

            // 앞의 내용은 지워진다.
            REQUIRE(hierarchy.GatherPath(ancestor, bone, path));
            REQUIRE(!path.IsEmpty() && path[0] == ancestor && path.View().Last() == bone);
            for (usize link = 1; link < path.Size(); ++link) {
                CHECK(hierarchy.ParentIndex(path[link]) == static_cast<int32>(path[link - 1]));
            }
        }
    }
}

TEST(IkHierarchy_SupportsSeveralRoots) {
    TestRig rig;
    rig.Add("a", -1, Vec3(1.0f, 0.0f, 0.0f));
    rig.Add("b", -1, Vec3(2.0f, 0.0f, 0.0f));
    rig.Add("a1", 0, Vec3(3.0f, 0.0f, 0.0f));
    rig.Add("b1", 1, Vec3(4.0f, 0.0f, 0.0f));
    REQUIRE(rig.Finish());
    REQUIRE(rig.hierarchy.Descendants(0).Size() == 1 && rig.hierarchy.Descendants(1).Size() == 1);
    CHECK(rig.hierarchy.Descendants(0)[0] == 2 && rig.hierarchy.Descendants(1)[0] == 3);
    CHECK(!rig.hierarchy.IsAncestorOrSelf(0, 3) && !rig.hierarchy.IsAncestorOrSelf(1, 2));
    CHECK(rig.Position(3) == Vec3d(6.0, 0.0, 0.0));
}

TEST(IkPose_IgnoresBonesThatAreNotEvaluated) {
    // 팔(3, 5, 7)과 발(6)을 계산하지 않는다. 그 칸의 값은 읽지도 쓰지도 않는다.
    BranchedRig rig;
    REQUIRE(rig.Finish());
    BranchedRig whole;
    REQUIRE(whole.Finish());
    const float broken = platform::PlatformMath::QuietNaN<float>();
    for (const uint32 bone : {3u, 5u, 6u, 7u}) {
        rig.evaluated[bone] = false;
        rig.local[bone].translation = Vec3::Splat(broken);
    }

    rig.Reload();
    REQUIRE(rig.ready);
    RandomStream random(31);
    const auto moved = [&random](const TestRig& from, uint32 bone) noexcept {
        Transform3d component = from.pose.Component(bone);
        component.translation += Vec3d(3.0, -2.0, 5.0);
        component.rotation = RandomRotation(random) * component.rotation;
        return component;
    };
    const Transform3d spine = moved(whole, 1);
    const Transform3d root = moved(whole, 0);
    const uint32 legs[] = {0, 2};
    const Vec3d positions[] = {Vec3d(1.0, 2.0, 9.0), Vec3d(7.0, 2.0, -20.0)};
    const Quatd rotations[] = {spine.rotation, root.rotation};
    for (TestRig* each : {static_cast<TestRig*>(&rig), static_cast<TestRig*>(&whole)}) {
        CHECK(each->pose.MoveBone(1, spine));
        CHECK(each->pose.MoveBoneOnly(0, root));
        CHECK(each->pose.MoveBones(legs, positions, rotations));
        CHECK(each->IsConsistent());
    }

    for (const uint32 bone : {0u, 1u, 2u, 4u}) {
        CHECK(rig.pose.IsEvaluated(bone));
        CHECK(rig.Position(bone) == whole.Position(bone));
        CHECK(rig.Rotation(bone) == whole.Rotation(bone));
    }

    Transform3f stored[8];
    for (Transform3f& transform : stored) {
        transform.translation = Vec3::Splat(77.0f);
    }

    rig.pose.Store(stored);
    for (uint32 bone = 0; bone < 8; ++bone) {
        CHECK(rig.pose.IsEvaluated(bone) == rig.evaluated[bone]);
        CHECK((stored[bone].translation == Vec3::Splat(77.0f)) == !rig.evaluated[bone]);
    }

    // 목표의 본이 없으면 꺼진 목표다. 가져올 본이 없으면 본의 자리에 머문다.
    IkGoal goal;
    goal.position = Vec3d(50.0, 0.0, 0.0);
    CHECK(!ResolveIkGoal(goal, 5, -1, Transform3d::Identity(), rig.pose).isEnabled);
    goal.sourceBone = rig.Intern("hand");
    const IkResolvedGoal stays = ResolveIkGoal(goal, 4, 5, Transform3d::Identity(), rig.pose);
    CHECK(stays.isEnabled && stays.position == rig.Position(4));
    // 모두 다시 받으면 모두 계산한다.
    rig.pose.Load(whole.local.View());
    CHECK(rig.pose.IsEvaluated(7) && rig.Position(7).IsFinite());
}

TEST(IkHierarchy_RejectsWrongInput) {
    BranchedRig rig;
    REQUIRE(rig.Finish());
    IkHierarchyInput input;
    input.names = rig.boneNames.View();
    input.parents = rig.parents.View();
    input.referenceLocal = rig.local.View();
    input.rawBoneCount = 7;
    IkHierarchy& hierarchy = rig.hierarchy;
    const auto isRejected = [&hierarchy](const IkHierarchyInput& wrong) noexcept {
        auto built = hierarchy.Build(wrong);
        return !built && built.Error() == ErrorCode::InvalidArgument;
    };

    IkHierarchyInput wrong = input;
    wrong.names = input.names.Left(3);
    CHECK(isRejected(wrong));
    wrong = input;
    wrong.referenceLocal = input.referenceLocal.Left(3);
    CHECK(isRejected(wrong));
    wrong = input;
    wrong.rawBoneCount = 9;
    CHECK(isRejected(wrong));
    // 부모가 뒤에 있거나 자기 자신이거나 −1보다 작다.
    for (const int32 parent : {6, 3, -2}) {
        rig.parents[3] = parent;
        CHECK(isRejected(input));
    }

    rig.parents[3] = 1;
    rig.local[4].translation.x = platform::PlatformMath::Infinity<float>();
    CHECK(isRejected(input));
    // 거절한 뒤에도 앞의 내용이 남는다.
    CHECK(hierarchy.BoneCount() == 8 && hierarchy.ParentIndex(3) == 1);
}

TEST(IkHierarchy_ComparesWithTheInput) {
    BranchedRig rig;
    REQUIRE(rig.Finish());
    IkHierarchyInput input;
    input.names = rig.boneNames.View();
    input.parents = rig.parents.View();
    input.referenceLocal = rig.local.View();
    input.rawBoneCount = 7;
    const IkHierarchy& hierarchy = rig.hierarchy;
    CHECK(hierarchy.Matches(input));
    IkHierarchy same(rig.allocator);
    // 배열의 길이나 가상 본의 수가 다르다.
    for (uint32 field = 0; field < 4; ++field) {
        IkHierarchyInput wrong = input;
        wrong.names = field == 0 ? input.names.Left(7) : input.names;
        wrong.parents = field == 1 ? input.parents.Left(7) : input.parents;
        wrong.referenceLocal = field == 2 ? input.referenceLocal.Left(7) : input.referenceLocal;
        wrong.rawBoneCount = field == 3 ? 8 : 7;
        CHECK(!hierarchy.Matches(wrong));
        if (field == 3) {
            REQUIRE(same.Build(wrong));
            CHECK(!hierarchy.HasSameBones(same));
        }
    }

    // 기준 pose는 Matches만 본다. 루트와 다른 본, 세 가지 값을 하나씩 바꾼다.
    for (const uint32 bone : {0u, 5u}) {
        const Transform3f kept = rig.local[bone];
        for (uint32 part = 0; part < 3; ++part) {
            Transform3f& local = rig.local[bone];
            if (part == 0) {
                local.translation.x += 1.0f;
            } else if (part == 1) {
                local.rotation = local.rotation.Conjugate();
            } else {
                local.scale.z *= 2.0f;
            }

            CHECK(!hierarchy.Matches(input));
            REQUIRE(same.Build(input));
            CHECK(hierarchy.HasSameBones(same) && same.Matches(input));
            local = kept;
        }
    }

    // 이름과 부모는 둘 다 본다. 부모가 달라도 본의 수는 같다.
    const Name name = rig.boneNames[6];
    rig.boneNames[6] = rig.boneNames[5];
    CHECK(!hierarchy.Matches(input));
    REQUIRE(same.Build(input));
    CHECK(!hierarchy.HasSameBones(same));
    rig.boneNames[6] = name;
    rig.parents[7] = 6;
    CHECK(!hierarchy.Matches(input));
    REQUIRE(same.Build(input));
    CHECK(!hierarchy.HasSameBones(same));
    rig.parents[7] = 5;
    CHECK(hierarchy.Matches(input));

    // 본이 적은 것과도 견준다.
    IkHierarchyInput fewer = input;
    fewer.names = input.names.Left(7);
    fewer.parents = input.parents.Left(7);
    fewer.referenceLocal = input.referenceLocal.Left(7);
    CHECK(!hierarchy.Matches(fewer));
    REQUIRE(same.Build(fewer));
    CHECK(!hierarchy.HasSameBones(same) && !same.HasSameBones(hierarchy));
}

TEST(IkHierarchy_KeepsTheOldContentWithoutMemory) {
    BranchedRig rig;
    REQUIRE(rig.Finish());
    test::NFailAllocator failing(rig.allocator);
    IkHierarchy hierarchy(failing);
    IkHierarchyInput input;
    input.names = rig.boneNames.View();
    input.parents = rig.parents.View();
    input.referenceLocal = rig.local.View();
    input.rawBoneCount = 7;
    usize failures = 0;
    for (usize attempt = 1; attempt < 32; ++attempt) {
        failing.FailOnAttempt(attempt);
        auto built = hierarchy.Build(input);
        failing.DisableFailure();
        if (built) {
            break;
        }

        ++failures;
        CHECK(built.Error() == ErrorCode::OutOfMemory);
        CHECK(hierarchy.BoneCount() == 0);
    }

    CHECK(failures == 6);
    CHECK(hierarchy.BoneCount() == 8);
}

TEST(IkPose_LoadsAndStoresTheSameValues) {
    BranchedRig rig;
    REQUIRE(rig.Finish());
    CHECK(rig.IsConsistent());
    Transform3f stored[8];
    rig.pose.Store(stored);
    for (usize bone = 0; bone < 8; ++bone) {
        CHECK(SameTransform(stored[bone], rig.local[bone]));
        CHECK(NearPoint(rig.pose.Component(static_cast<uint32>(bone)).translation,
                        rig.hierarchy.ReferenceComponent(static_cast<uint32>(bone)).translation,
                        PoseTolerance));
    }
}

TEST(IkPose_MoveBoneCarriesTheBranch) {
    BranchedRig rig;
    REQUIRE(rig.Finish());
    const Transform3d hand = rig.pose.Component(5);
    const Transform3d handInSpine = hand.RelativeToDiscardShear(rig.pose.Component(1));
    Transform3d spine = rig.pose.Component(1);
    spine.translation += Vec3d(3.0, -4.0, 5.0);
    spine.rotation = Quatd::FromUnitAxisAngle(Vec3d::Up(), 0.7) * spine.rotation;
    const Vec3d foot = rig.Position(6);
    REQUIRE(rig.pose.MoveBone(1, spine));
    CHECK(rig.IsConsistent());
    const Transform3d expected = Transform3d::MultiplyDiscardShear(handInSpine, spine);
    CHECK(NearPoint(rig.Position(5), expected.translation, PoseTolerance));
    CHECK(NearRotation(rig.Rotation(5), expected.rotation, PoseTolerance));
    CHECK(rig.Position(6) == foot);

    // 움직인 본의 local만 바뀐다.
    Transform3f stored[8];
    rig.pose.Store(stored);
    for (usize bone = 0; bone < 8; ++bone) {
        CHECK(SameTransform(stored[bone], rig.local[bone]) == (bone != 1));
    }
}

TEST(IkPose_MoveBoneOnlyLeavesTheChildren) {
    BranchedRig rig;
    REQUIRE(rig.Finish());
    Transform3d before[8];
    for (uint32 bone = 0; bone < 8; ++bone) {
        before[bone] = rig.pose.Component(bone);
    }

    Transform3d spine = before[1];
    spine.translation += Vec3d(3.0, -4.0, 5.0);
    spine.rotation = Quatd::FromUnitAxisAngle(Vec3d::Up(), 0.7) * spine.rotation;
    REQUIRE(rig.pose.MoveBoneOnly(1, spine));
    CHECK(rig.IsConsistent());
    for (uint32 bone = 0; bone < 8; ++bone) {
        CHECK((rig.Position(bone) == before[bone].translation) == (bone != 1));
    }

    // 손자의 local은 그대로다.
    Transform3f stored[8];
    rig.pose.Store(stored);
    CHECK(SameTransform(stored[5], rig.local[5]));
    CHECK(!SameTransform(stored[3], rig.local[3]) && !SameTransform(stored[4], rig.local[4]));
}

TEST(IkPose_MoveBonesCarriesOtherChildren) {
    BranchedRig rig;
    REQUIRE(rig.Finish());
    const uint32 chain[] = {0, 1, 3};
    Vec3d positions[3];
    Quatd rotations[3];
    RandomStream random(3);
    for (usize link = 0; link < 3; ++link) {
        positions[link] = rig.Position(chain[link]) + RandomVector(random, 10.0);
        rotations[link] = RandomRotation(random);
    }

    const Transform3d headLocal = rig.pose.Local(4);
    const Transform3d footLocal = rig.pose.Local(6);
    REQUIRE(rig.pose.MoveBones(chain, positions, rotations));
    CHECK(rig.IsConsistent());
    for (usize link = 0; link < 3; ++link) {
        CHECK(rig.Position(chain[link]) == positions[link]);
        CHECK(rig.Rotation(chain[link]) == rotations[link]);
    }

    CHECK(rig.pose.Local(4).translation == headLocal.translation);
    CHECK(rig.pose.Local(6).translation == footLocal.translation);
    CHECK(rig.pose.Component(1).scale.Equals(Vec3d::Splat(1.5), 1.0e-9));
}

TEST(IkPose_RejectsValuesItCannotStore) {
    BranchedRig rig;
    REQUIRE(rig.Finish());
    const uint32 chain[] = {1, 3};
    Vec3d positions[] = {rig.Position(1), rig.Position(3)};
    Quatd rotations[] = {rig.Rotation(1), rig.Rotation(3)};
    const double wrongValues[] = {platform::PlatformMath::Infinity<double>(),
                                  platform::PlatformMath::QuietNaN<double>(), 1.0e60,
                                  // float에는 담기지만 부모와의 차이가 넘칠 수 있다.
                                  -3.0e38};
    for (const double wrong : wrongValues) {
        Transform3d moved = rig.pose.Component(1);
        moved.translation.y = wrong;
        CHECK(!rig.pose.MoveBone(1, moved));
        CHECK(!rig.pose.MoveBoneOnly(1, moved));
        positions[1].z = wrong;
        CHECK(!rig.pose.MoveBones(chain, positions, rotations));
        positions[1] = rig.Position(3);
    }

    Transform3d stretched = rig.pose.Component(1);
    stretched.scale.x = 1.0e60;
    CHECK(!rig.pose.MoveBone(1, stretched));
    CHECK(!rig.pose.MoveBoneOnly(1, stretched));
    Transform3d turned = rig.pose.Component(1);
    turned.rotation.w = platform::PlatformMath::QuietNaN<double>();
    CHECK(!rig.pose.MoveBone(1, turned));
    CHECK(!rig.pose.MoveBoneOnly(1, turned));
    rotations[0] = turned.rotation;
    CHECK(!rig.pose.MoveBones(chain, positions, rotations));
    Transform3f stored[8];
    rig.pose.Store(stored);
    for (usize bone = 0; bone < 8; ++bone) {
        CHECK(SameTransform(stored[bone], rig.local[bone]));
    }
}

TEST(IkPose_StaysWithAParentOfZeroScale) {
    TestRig rig;
    rig.Add("root", -1, Vec3::Zero(), Quat::Identity(), Vec3(1.0f, 0.0f, 1.0f));
    rig.Add("child", 0, Vec3(1.0f, 2.0f, 3.0f));
    REQUIRE(rig.Finish());
    Transform3d moved = rig.pose.Component(1);
    moved.translation.x += 5.0;
    REQUIRE(rig.pose.MoveBone(1, moved));
    CHECK(rig.pose.Local(1).translation == Vec3d(1.0, 2.0, 3.0));
    CHECK(rig.pose.Local(1).scale == Vec3d::One());
    CHECK(rig.Position(1) == Vec3d(1.0, 0.0, 3.0));
    CHECK(rig.IsConsistent());

    // 자식을 제자리에 둘 수 없으므로 함께 옮긴다.
    Transform3d root = rig.pose.Component(0);
    root.translation = Vec3d(0.0, 0.0, 7.0);
    REQUIRE(rig.pose.MoveBoneOnly(0, root));
    CHECK(rig.Position(1) == Vec3d(1.0, 0.0, 10.0));
    CHECK(rig.IsConsistent());
}

TEST(IkPose_KeepsTheOldBonesWithoutMemory) {
    BranchedRig rig;
    REQUIRE(rig.Finish());
    TestRig single;
    single.Add("root", -1, Vec3(1.0f, 0.0f, 0.0f));
    REQUIRE(single.Finish());
    test::NFailAllocator failing(rig.allocator);
    IkPose pose(failing);
    REQUIRE(pose.Prepare(single.hierarchy));
    pose.Load(single.local.View());
    for (const usize attempt : {1u, 2u}) {
        failing.FailOnAttempt(attempt);
        CHECK(!pose.Prepare(rig.hierarchy));
        failing.DisableFailure();
        CHECK(&pose.Hierarchy() == &single.hierarchy);
        Transform3f stored[1];
        pose.Store(stored);
        CHECK(SameTransform(stored[0], single.local[0]));
    }
}

TEST(IkGoal_ResolvesEverySpace) {
    BranchedRig rig;
    REQUIRE(rig.Finish());
    const Transform3d bone = rig.pose.Component(5);
    const Transform3d world(Quatd::FromUnitAxisAngle(Vec3d::Up(), 0.9), Vec3d(100.0, -20.0, 5.0),
                            Vec3d::Splat(2.0));
    const Quatd turn = Quatd::FromUnitAxisAngle(Vec3d::UnitX(), 0.4);
    IkGoal goal;
    goal.position = Vec3d(3.0, 4.0, 5.0);
    // 길이가 1이 아니어도 된다.
    goal.rotation = Quatd(turn.x * 3.0, 0.0, 0.0, turn.w * 3.0);
    IkResolvedGoal resolved = ResolveIkGoal(goal, 5, -1, world, rig.pose);
    CHECK(resolved.isEnabled);
    CHECK(NearPoint(resolved.position, goal.position, 1.0e-9));
    CHECK(NearRotation(resolved.rotation, turn, 1.0e-7));

    goal.positionSpace = IkGoalSpace::Additive;
    goal.rotationSpace = IkGoalSpace::Additive;
    resolved = ResolveIkGoal(goal, 5, -1, world, rig.pose);
    CHECK(NearPoint(resolved.position, bone.translation + goal.position, 1.0e-9));
    CHECK(NearRotation(resolved.rotation, turn * bone.rotation, 1.0e-7));

    goal.positionSpace = IkGoalSpace::World;
    goal.rotationSpace = IkGoalSpace::World;
    resolved = ResolveIkGoal(goal, 5, -1, world, rig.pose);
    CHECK(NearPoint(world.TransformPoint(resolved.position), goal.position, 1.0e-6));
    CHECK(NearRotation(world.rotation * resolved.rotation, turn, 1.0e-7));

    // 되돌릴 수 없는 메시면 본의 자리에 머문다.
    Transform3d flat = world;
    flat.scale.z = 0.0;
    resolved = ResolveIkGoal(goal, 5, -1, flat, rig.pose);
    CHECK(resolved.position == bone.translation);
}

TEST(IkGoal_BlendsFromTheInputBone) {
    BranchedRig rig;
    REQUIRE(rig.Finish());
    const Transform3d bone = rig.pose.Component(5);
    IkGoal goal;
    goal.position = Vec3d(30.0, 40.0, 50.0);
    goal.rotation = Quatd::FromUnitAxisAngle(Vec3d::Up(), 1.0) * bone.rotation;
    goal.positionAlpha = 0.25f;
    goal.rotationAlpha = 0.5f;
    IkResolvedGoal resolved = ResolveIkGoal(goal, 5, -1, Transform3d::Identity(), rig.pose);
    CHECK(NearPoint(resolved.position, bone.translation * 0.75 + goal.position * 0.25, 1.0e-9));
    CHECK(NearRotation(resolved.rotation,
                       Quatd::FromUnitAxisAngle(Vec3d::Up(), 0.5) * bone.rotation, 1.0e-7));

    // 비율이 0이거나 0보다 작으면 본의 값 그대로다.
    goal.positionAlpha = 0.0f;
    goal.rotationAlpha = -3.0f;
    goal.isEnabled = false;
    resolved = ResolveIkGoal(goal, 5, -1, Transform3d::Identity(), rig.pose);
    CHECK(resolved.position == bone.translation && resolved.rotation == bone.rotation);
    CHECK(!resolved.isEnabled);

    goal.positionAlpha = 7.0f;
    resolved = ResolveIkGoal(goal, 5, -1, Transform3d::Identity(), rig.pose);
    CHECK(NearPoint(resolved.position, goal.position, 1.0e-9));
}

TEST(IkGoal_FollowsTheSourceBone) {
    BranchedRig rig;
    REQUIRE(rig.Finish());
    const Transform3d bone = rig.pose.Component(5);
    const Transform3d weapon = rig.pose.Component(7);
    IkGoal goal;
    goal.position = Vec3d(30.0, 40.0, 50.0);
    goal.positionSpace = IkGoalSpace::Additive;
    goal.sourceBone = rig.Intern("weapon");
    goal.positionAlpha = 0.5f;
    IkResolvedGoal resolved = ResolveIkGoal(goal, 5, 7, Transform3d::Identity(), rig.pose);
    CHECK(NearPoint(resolved.position, (bone.translation + weapon.translation) * 0.5, 1.0e-9));
    CHECK(NearRotation(resolved.rotation, weapon.rotation, 1.0e-7));

    // 메시에 없는 본이면 목표의 값을 쓰지 않고 본의 자리에 머문다.
    resolved = ResolveIkGoal(goal, 5, -1, Transform3d::Identity(), rig.pose);
    CHECK(resolved.position == bone.translation && resolved.rotation == bone.rotation);
}

TEST(IkGoal_ValidatesTheValues) {
    IkGoal goal;
    CHECK(IsValidIkGoal(goal));
    goal.position.x = platform::PlatformMath::Infinity<double>();
    CHECK(!IsValidIkGoal(goal));
    goal = {};
    goal.rotation = Quatd(0.0, 0.0, 0.0, 0.0);
    CHECK(!IsValidIkGoal(goal));
    goal = {};
    goal.positionAlpha = platform::PlatformMath::QuietNaN<float>();
    CHECK(!IsValidIkGoal(goal));
    goal = {};
    goal.rotationAlpha = platform::PlatformMath::QuietNaN<float>();
    CHECK(!IsValidIkGoal(goal));
}

} // namespace rocks
