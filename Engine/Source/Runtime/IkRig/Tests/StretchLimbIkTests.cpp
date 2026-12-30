#include "../Private/StretchLimbIkSolver.h"
#include "IkTestRig.h"
#include "IkUeReference.h"

#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Platform/PlatformMath.h>
#include <TestSupport/Test.h>

namespace rocks {

namespace {

using ik_test::ChainRig;
using ik_test::MaximumReferenceBones;
using ik_test::NearPoint;
using ik_test::NearRotation;
using ik_test::RandomRotation;
using ik_test::RandomVector;
using ik_test::ReferenceStretch;
using ik_test::TestRig;

constexpr double StretchTolerance = 1.0e-3;

StretchLimbIkSettings StretchSettingsOf(ChainRig& rig) noexcept {
    StretchLimbIkSettings settings(rig.allocator);
    settings.startBone = rig.start;
    settings.endBone = rig.end;
    settings.goal = rig.goal;
    return settings;
}

// 아래로 곧은 팔이다. 뼈 하나의 길이는 50이다.
struct StraightArm : TestRig {
    explicit StraightArm(usize boneCount = 3) noexcept : settings(allocator) {
        static constexpr const char* BoneNames[] = {"b0", "b1", "b2", "b3", "b4"};
        for (usize bone = 0; bone < boneCount; ++bone) {
            Add(BoneNames[bone], static_cast<int32>(bone) - 1,
                bone == 0 ? Vec3::Zero() : Vec3(0.0f, 0.0f, -50.0f));
        }

        AddGoal("goal", static_cast<uint32>(boneCount) - 1);
        settings.startBone = Intern("b0");
        settings.endBone = Intern(BoneNames[boneCount - 1]);
        settings.goal = Intern("goal");
        Finish();
    }

    IkSolveOutcome Solve() noexcept {
        StretchLimbIkSettings copied(allocator);
        copied.startBone = settings.startBone;
        copied.endBone = settings.endBone;
        copied.goal = settings.goal;
        copied.allowsStretching = settings.allowsStretching;
        copied.maxStretchDistance = settings.maxStretchDistance;
        copied.stretchStartPercent = settings.stretchStartPercent;
        copied.iterations = settings.iterations;
        copied.squashMode = settings.squashMode;
        copied.squashStrength = settings.squashStrength;
        ready = ready && copied.bones.TryAppend(settings.bones.View()).IsOk();
        StretchLimbIkSolver solver(Move(copied), allocator);
        return Run(solver);
    }

    StretchLimbIkSettings settings;
};

} // namespace

TEST(StretchLimbIk_MatchesUnreal) {
    RandomStream random(31);
    for (int32 trial = 0; trial < 600; ++trial) {
        ChainRig rig(random, 2 + static_cast<usize>(trial % 7));
        REQUIRE(rig.ready);
        // 입력 pose는 기준 pose와 다르다. 길이도 조금 다르다.
        for (Transform3f& bone : rig.local) {
            bone.rotation = Quat(RandomRotation(random)) * bone.rotation;
            bone.translation *= static_cast<float>(0.8 + random.NextDouble01() * 0.5);
        }

        rig.Reload();
        StretchLimbIkSettings settings = StretchSettingsOf(rig);
        // 본이 둘이면 늘이기를 끈 결과가 UE와 다르다(Docs/Design/IkRig 1.5절).
        settings.allowsStretching = rig.count == 2 || trial % 3 != 0;
        settings.maxStretchDistance =
            trial % 4 == 0 ? static_cast<float>(random.NextDouble01() * 20.0) : -1.0f;
        settings.stretchStartPercent = static_cast<float>(0.5 + random.NextDouble01() * 0.5);
        settings.orientsToGoal = trial % 5 != 0;
        settings.endRotationAlpha = static_cast<float>(random.NextDouble01());
        settings.iterations = settings.allowsStretching ? trial % 11 : 1 + trial % 11;
        settings.squashMode = static_cast<StretchLimbSquashMode>(trial % 3);
        settings.squashStrength = static_cast<float>(random.NextDouble01() * 60.0);
        ReferenceStretch expected;
        expected.enableStretching = settings.allowsStretching;
        expected.maximumStretchDistance = static_cast<double>(settings.maxStretchDistance);
        expected.stretchStartPercent = static_cast<double>(settings.stretchStartPercent);
        expected.orientToGoal = settings.orientsToGoal;
        expected.rotateEndBoneWithGoal = static_cast<double>(settings.endRotationAlpha);
        expected.iterations = settings.iterations;
        expected.squashMode = settings.squashMode;
        expected.squashStrength = static_cast<double>(settings.squashStrength);
        Transform3d reference[MaximumReferenceBones];
        Vec3d rest[MaximumReferenceBones];
        double lengths[MaximumReferenceBones] = {};
        double restReach = 0.0;
        for (usize joint = 0; joint < rig.count; ++joint) {
            const uint32 bone = static_cast<uint32>(joint);
            reference[joint] = rig.pose.Component(bone);
            rest[joint] = rig.hierarchy.ReferenceComponent(bone).translation;
            lengths[joint] = joint == 0 ? 0.0 : rig.Length(joint);
            restReach += joint == 0 ? 0.0 : Distance(rest[joint], rest[joint - 1]);
        }

        // UE는 접은 정도를 기준 pose의 길이로 잰다. 여기서는 지금 뼈의 길이에 맞춰 잰다.
        for (usize joint = 0; joint < rig.count; ++joint) {
            rest[joint] *= rig.Reach() / restReach;
        }

        rig.goals[0].position = rig.Position(0) + RandomVector(random, rig.Reach() * 1.2);
        rig.goals[0].rotation = RandomRotation(random);
        ik_test::ReferenceSolveStretchLimb(Span<Transform3d>(reference, rig.count),
                                           Span<const Vec3d>(rest, rig.count),
                                           Span<const double>(lengths, rig.count),
                                           rig.goals[0].position, rig.goals[0].rotation, expected);
        StretchLimbIkSolver solver(Move(settings), rig.allocator);
        CHECK(rig.Run(solver) == IkSolveOutcome::Changed);
        CHECK(rig.IsConsistent(StretchTolerance));
        for (usize joint = 0; joint < rig.count; ++joint) {
            const uint32 bone = static_cast<uint32>(joint);
            CHECK(NearPoint(rig.Position(bone), reference[joint].translation, StretchTolerance));
            CHECK(NearRotation(rig.Rotation(bone), reference[joint].rotation, StretchTolerance));
        }
    }
}

TEST(StretchLimbIk_ReachesFarGoalsByStretching) {
    StraightArm rig;
    REQUIRE(rig.ready);
    rig.goals[0].position = Vec3d(200.0, 0.0, 0.0);
    CHECK(rig.Solve() == IkSolveOutcome::Changed);
    CHECK(NearPoint(rig.Position(2), Vec3d(200.0, 0.0, 0.0), 1.0e-4));
    CHECK(NearPoint(rig.Position(1), Vec3d(100.0, 0.0, 0.0), 1.0e-4));
    // 본은 늘어난 쪽을 본다.
    CHECK(NearPoint(rig.Rotation(0).RotateVector(Vec3d(0.0, 0.0, -1.0)), Vec3d::UnitX(), 1.0e-4));

    rig.settings.maxStretchDistance = 20.0f;
    rig.Reload();
    rig.goals[0].position = Vec3d(200.0, 0.0, 0.0);
    CHECK(rig.Solve() == IkSolveOutcome::Changed);
    CHECK(NearPoint(rig.Position(2), Vec3d(120.0, 0.0, 0.0), 1.0e-4));

    // 0도 적은 값이다. 조금도 늘지 않는다.
    rig.settings.maxStretchDistance = 0.0f;
    rig.Reload();
    rig.goals[0].position = Vec3d(200.0, 0.0, 0.0);
    CHECK(rig.Solve() == IkSolveOutcome::Changed);
    CHECK(NearPoint(rig.Position(2), Vec3d(100.0, 0.0, 0.0), 1.0e-4));
}

TEST(StretchLimbIk_KeepsTheLengthsWithoutStretching) {
    for (const usize boneCount : {2u, 3u, 5u}) {
        for (const int32 iterations : {0, 1, 8}) {
            StraightArm rig(boneCount);
            REQUIRE(rig.ready);
            rig.settings.allowsStretching = false;
            rig.settings.iterations = iterations;
            rig.goals[0].position = Vec3d(900.0, 0.0, 0.0);
            CHECK(rig.Solve() == IkSolveOutcome::Changed);
            for (uint32 bone = 0; bone < boneCount; ++bone) {
                CHECK(NearPoint(rig.Position(bone), Vec3d(50.0 * bone, 0.0, 0.0), 1.0e-3));
            }
        }
    }
}

TEST(StretchLimbIk_FoldsAStraightChainWithoutStretching) {
    for (const usize boneCount : {3u, 4u, 5u}) {
        StraightArm rig(boneCount);
        REQUIRE(rig.ready);
        const double reach = 50.0 * static_cast<double>(boneCount - 1);
        rig.settings.allowsStretching = false;
        rig.settings.squashMode = StretchLimbSquashMode::None;
        rig.settings.iterations = 100;
        for (const double percent : {0.98, 0.8, 0.5}) {
            rig.Reload();
            rig.goals[0].position = Vec3d(0.0, 0.0, -reach * percent);
            CHECK(rig.Solve() == IkSolveOutcome::Changed);
            CHECK(NearPoint(rig.Position(static_cast<uint32>(boneCount) - 1), rig.goals[0].position,
                            0.5));
            for (uint32 bone = 1; bone < boneCount; ++bone) {
                CHECK(math::Abs(Distance(rig.Position(bone), rig.Position(bone - 1)) - 50.0) <=
                      1.0e-3);
            }
        }
    }
}

TEST(StretchLimbIk_MeasuresTheSquashAgainstTheScaledChain) {
    // 크기를 반으로 줄인 팔이다. 접지 않고 돌리기만 하면 옆으로 밀리지 않는다.
    for (const float scale : {0.5f, 1.0f, 3.0f}) {
        StraightArm rig(4);
        REQUIRE(rig.ready);
        rig.settings.stretchStartPercent = 1.0f;
        rig.local[0].scale = Vec3::Splat(scale);
        rig.Reload();
        const double length = 50.0 * static_cast<double>(scale);
        rig.goals[0].position = Vec3d(3.0 * length, 0.0, 0.0);
        CHECK(rig.Solve() == IkSolveOutcome::Changed);
        for (uint32 bone = 0; bone < 4; ++bone) {
            CHECK(NearPoint(rig.Position(bone), Vec3d(length * bone, 0.0, 0.0), 1.0e-3));
        }
    }
}

TEST(StretchLimbIk_SquashDirectionTurnsWithTheBone) {
    // 방향은 본의 축으로 적는다. 본이 90도 돌아 있으면 미는 쪽도 돈다.
    StraightArm rig;
    REQUIRE(rig.ready);
    rig.settings.iterations = 0;
    REQUIRE(rig.settings.bones.TryPushBack({rig.Intern("b1"), Vec3::UnitY()}));
    rig.local[1].rotation = Quat::FromUnitAxisAngle(Vec3::Up(), math::HalfPi<float>);
    rig.Reload();
    rig.goals[0].position = Vec3d(0.0, 0.0, -60.0);
    CHECK(rig.Solve() == IkSolveOutcome::Changed);
    CHECK(NearPoint(rig.Position(1), Vec3d(-32.0, 0.0, -30.0), 1.0e-4));
}

TEST(StretchLimbIk_ReportsBonesItDoesNotUse) {
    StraightArm rig;
    rig.Add("aside", 0, Vec3(5.0f, 0.0f, 0.0f));
    REQUIRE(rig.Finish());
    const auto reportOf = [&rig](StringView bone, const Vec3& direction) noexcept {
        StretchLimbIkSettings settings(rig.allocator);
        settings.startBone = rig.settings.startBone;
        settings.endBone = rig.settings.endBone;
        settings.goal = rig.settings.goal;
        CHECK(settings.bones.TryPushBack({rig.Intern(bone), direction}));
        StretchLimbIkSolver solver(Move(settings), rig.allocator);
        // 그 설정만 쓰지 않는다. 솔버는 돈다.
        CHECK(rig.Bind(solver));
        CHECK(rig.report.issue == IkBindIssue::None || rig.report.name == rig.Intern(bone));
        return rig.report.issue;
    };

    CHECK(reportOf("b1", Vec3::UnitY()) == IkBindIssue::None);
    CHECK(reportOf("aside", Vec3::UnitY()) == IkBindIssue::BoneNotInChain);
    CHECK(reportOf("none", Vec3::UnitY()) == IkBindIssue::MissingBone);
    CHECK(reportOf("b1", Vec3(platform::PlatformMath::QuietNaN<float>(), 0.0f, 0.0f)) ==
          IkBindIssue::InvalidSetting);
}

TEST(StretchLimbIk_SquashesAlongTheGivenAxis) {
    // 되풀이하지 않으면 민 거리가 그대로 남는다: 50 × (1 − 60² / 100²) = 32.
    StraightArm rig;
    REQUIRE(rig.ready);
    rig.settings.iterations = 0;
    REQUIRE(rig.settings.bones.TryPushBack({rig.Intern("b1"), Vec3::UnitY()}));
    rig.goals[0].position = Vec3d(0.0, 0.0, -60.0);
    CHECK(rig.Solve() == IkSolveOutcome::Changed);
    CHECK(NearPoint(rig.Position(1), Vec3d(0.0, 32.0, -30.0), 1.0e-4));
    CHECK(NearPoint(rig.Position(2), Vec3d(0.0, 0.0, -60.0), 1.0e-4));

    // 방향의 길이는 미는 거리에 곱한다.
    rig.settings.bones[0].squashDirection = Vec3(0.0f, -0.5f, 0.0f);
    rig.Reload();
    rig.goals[0].position = Vec3d(0.0, 0.0, -60.0);
    CHECK(rig.Solve() == IkSolveOutcome::Changed);
    CHECK(NearPoint(rig.Position(1), Vec3d(0.0, -16.0, -30.0), 1.0e-4));

    // 곧은 사슬은 굽은 쪽을 몰라 밀지 않는다.
    rig.settings.bones.Clear();
    rig.Reload();
    rig.goals[0].position = Vec3d(0.0, 0.0, -60.0);
    CHECK(rig.Solve() == IkSolveOutcome::Changed);
    CHECK(NearPoint(rig.Position(1), Vec3d(0.0, 0.0, -30.0), 1.0e-4));
}

TEST(StretchLimbIk_BulgesInTheMiddle) {
    StraightArm rig(5);
    REQUIRE(rig.ready);
    rig.settings.iterations = 0;
    rig.settings.squashMode = StretchLimbSquashMode::Bulge;
    for (const char* bone : {"b1", "b2", "b3"}) {
        REQUIRE(rig.settings.bones.TryPushBack({rig.Intern(bone), Vec3::UnitY()}));
    }

    rig.goals[0].position = Vec3d(0.0, 0.0, -100.0);
    CHECK(rig.Solve() == IkSolveOutcome::Changed);
    const double middle = 50.0 * (1.0 - 0.25);
    const double side = middle * 2.0 * math::Sqrt(0.25 * 0.75);
    CHECK(NearPoint(rig.Position(1), Vec3d(0.0, side, -25.0), 1.0e-4));
    CHECK(NearPoint(rig.Position(2), Vec3d(0.0, middle, -50.0), 1.0e-4));
    CHECK(NearPoint(rig.Position(3), Vec3d(0.0, side, -75.0), 1.0e-4));
}

TEST(StretchLimbIk_SurvivesAClosedReferenceChain) {
    // 기준 pose에서 처음과 끝이 겹치면 본의 차례로 고르게 나눈다.
    TestRig rig;
    rig.Add("b0", -1, Vec3::Zero());
    rig.Add("b1", 0, Vec3(30.0f, 0.0f, 0.0f));
    rig.Add("b2", 1, Vec3(-30.0f, 0.0f, 0.0f));
    rig.AddGoal("goal", 2);
    REQUIRE(rig.Finish());
    StretchLimbIkSettings settings(rig.allocator);
    settings.startBone = rig.Intern("b0");
    settings.endBone = rig.Intern("b2");
    settings.goal = rig.Intern("goal");
    StretchLimbIkSolver solver(Move(settings), rig.allocator);
    rig.goals[0].position = Vec3d(0.0, 0.0, 90.0);
    CHECK(rig.Run(solver) == IkSolveOutcome::Changed);
    CHECK(NearPoint(rig.Position(2), Vec3d(0.0, 0.0, 90.0), 1.0e-4));
    CHECK(rig.IsConsistent());
    rig.Reload();
    CHECK(rig.Run(solver) == IkSolveOutcome::Changed);
    CHECK(rig.Position(1).IsFinite() && rig.IsConsistent());
}

} // namespace rocks
