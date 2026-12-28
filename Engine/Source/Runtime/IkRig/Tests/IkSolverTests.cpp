#include "../Private/BodyMoverIkSolver.h"
#include "../Private/FullBodyIkSolver.h"
#include "../Private/LimbIkSolver.h"
#include "../Private/PoleIkSolver.h"
#include "../Private/SetTransformIkSolver.h"
#include "../Private/StretchLimbIkSolver.h"
#include "IkTestRig.h"

#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Platform/PlatformMath.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

// 솔버 여섯이 함께 지키는 규칙이다: 연결, 잘못된 값, 메모리, 차례.
namespace rocks {

namespace {

using ik_test::NearPoint;
using ik_test::TestRig;

enum class SolverKind : uint8 {
    Limb,
    StretchLimb,
    Pole,
    BodyMover,
    SetTransform,
    FullBody,
};

constexpr SolverKind AllSolverKinds[] = {SolverKind::Limb,         SolverKind::StretchLimb,
                                         SolverKind::Pole,         SolverKind::BodyMover,
                                         SolverKind::SetTransform, SolverKind::FullBody};

// 두 다리와 가상 본이 있는 뼈대다.
//   0 pelvis ─ 1 thigh ─ 2 calf ─ 3 foot
//            └ 4 other ─ 5 otherFoot ─ 6 otherToe
//   7 가상 본(foot 아래)
struct SolverRig : TestRig {
    SolverRig() noexcept {
        Add("pelvis", -1, Vec3(0.0f, 0.0f, 100.0f));
        Add("thigh", 0, Vec3(10.0f, 0.0f, 0.0f));
        Add("calf", 1, Vec3(0.0f, 10.0f, -50.0f));
        Add("foot", 2, Vec3(0.0f, -10.0f, -50.0f));
        Add("other", 0, Vec3(-10.0f, 0.0f, 0.0f));
        Add("otherFoot", 4, Vec3(0.0f, 0.0f, -100.0f));
        Add("otherToe", 5, Vec3(0.0f, 5.0f, 0.0f));
        Add("virtual", 3, Vec3(0.0f, 5.0f, 0.0f));
        rawBoneCount = 7;
        AddGoal("goal", 3);
        AddGoal("otherGoal", 5);
        Finish();
    }

    // 시작 본(또는 몸통, 정할 본)과 끝 본, 목표의 이름으로 솔버를 만든다.
    UniquePtr<IkSolver> Make(SolverKind kind, StringView start, StringView end, StringView goal,
                             Allocator& memory, float alpha = 1.0f) noexcept {
        const Name startName = start.IsEmpty() ? Name{} : Intern(start);
        const Name endName = end.IsEmpty() ? Name{} : Intern(end);
        const Name goalName = goal.IsEmpty() ? Name{} : Intern(goal);
        switch (kind) {
        case SolverKind::Limb: {
            LimbIkSettings settings;
            settings.startBone = startName;
            settings.endBone = endName;
            settings.goal = goalName;
            settings.options.pullDistribution = alpha;
            return Own(UniquePtr<LimbIkSolver>::TryMake(allocator, settings, memory));
        }
        case SolverKind::StretchLimb: {
            StretchLimbIkSettings settings(allocator);
            settings.startBone = startName;
            settings.endBone = endName;
            settings.goal = goalName;
            settings.endRotationAlpha = alpha;
            return Own(UniquePtr<StretchLimbIkSolver>::TryMake(allocator, Move(settings), memory));
        }
        case SolverKind::Pole:
            return Own(UniquePtr<PoleIkSolver>::TryMake(
                allocator, PoleIkSettings{startName, endName, goalName, alpha}, memory));
        case SolverKind::BodyMover: {
            BodyMoverIkSettings settings(allocator);
            settings.bodyBone = startName;
            settings.positionAlpha = alpha;
            ready = ready && settings.goals.TryPushBack({goalName, 1.0f}).IsOk();
            return Own(UniquePtr<BodyMoverIkSolver>::TryMake(allocator, Move(settings), memory));
        }
        case SolverKind::SetTransform: {
            SetTransformIkSettings settings;
            settings.bone = startName;
            settings.goal = goalName;
            settings.alpha = alpha;
            return Own(UniquePtr<SetTransformIkSolver>::TryMake(allocator, settings));
        }
        case SolverKind::FullBody: {
            FullBodyIkSettings settings(allocator);
            settings.rootBone = startName;
            settings.maxAngle = alpha * 30.0f;
            FullBodyIkGoal setting;
            setting.goal = goalName;
            ready = ready && settings.goals.TryPushBack(setting).IsOk();
            return Own(UniquePtr<FullBodyIkSolver>::TryMake(allocator, Move(settings), memory));
        }
        }

        return {};
    }

    // 이 이름들로 연결하지 못하고 까닭이 expected와 name이면 참이다.
    bool FailsWith(SolverKind kind, StringView start, StringView end, StringView goal,
                   IkBindIssue expected, StringView name) noexcept {
        UniquePtr<IkSolver> solver = Make(kind, start, end, goal, allocator);
        return solver && !Bind(*solver) && report.issue == expected &&
               report.name == (name.IsEmpty() ? Name{} : Intern(name));
    }

private:
    template <typename T>
    UniquePtr<IkSolver> Own(Result<UniquePtr<T>>&& made) noexcept {
        ready = ready && made.IsOk();
        return made ? UniquePtr<IkSolver>(Move(made.Value())) : UniquePtr<IkSolver>{};
    }
};

bool HasChain(SolverKind kind) noexcept {
    return kind == SolverKind::Limb || kind == SolverKind::StretchLimb || kind == SolverKind::Pole;
}

} // namespace

TEST(IkSolver_ReportsWhyItCannotBind) {
    SolverRig rig;
    REQUIRE(rig.ready);
    for (const SolverKind kind : AllSolverKinds) {
        UniquePtr<IkSolver> usable = rig.Make(kind, "thigh", "foot", "goal", rig.allocator);
        REQUIRE(usable);
        CHECK(rig.Bind(*usable));
        CHECK(rig.report.issue == IkBindIssue::None);
        CHECK(rig.FailsWith(kind, "none", "foot", "goal", IkBindIssue::MissingBone, "none"));
        CHECK(rig.FailsWith(kind, "", "foot", "goal", IkBindIssue::MissingBone, ""));
        CHECK(rig.FailsWith(kind, "thigh", "foot", "none", IkBindIssue::MissingGoal, "none"));
        CHECK(rig.FailsWith(kind, "thigh", "foot", "", IkBindIssue::MissingGoal, ""));
        CHECK(rig.FailsWith(kind, "virtual", "foot", "goal", IkBindIssue::VirtualBone, "virtual"));
        // 앞에서 남긴 까닭은 연결하면 지워진다.
        auto again = usable->Bind(rig.Context(), rig.report);
        CHECK(again && again.Value() && rig.report.issue == IkBindIssue::None);
        CHECK(rig.report.name == Name{});
        if (!HasChain(kind)) {
            continue;
        }

        CHECK(rig.FailsWith(kind, "thigh", "none", "goal", IkBindIssue::MissingBone, "none"));
        CHECK(rig.FailsWith(kind, "other", "foot", "goal", IkBindIssue::NotAnAncestor, "other"));
        CHECK(rig.FailsWith(kind, "foot", "thigh", "goal", IkBindIssue::NotAnAncestor, "foot"));
        CHECK(rig.FailsWith(kind, "foot", "foot", "goal", IkBindIssue::ChainTooShort, "foot"));
        CHECK(rig.FailsWith(kind, "calf", "virtual", "goal", IkBindIssue::VirtualBone, "virtual"));
        if (kind != SolverKind::StretchLimb) {
            CHECK(rig.FailsWith(kind, "calf", "foot", "goal", IkBindIssue::ChainTooShort, "foot"));
        }
    }
}

TEST(IkSolver_RejectsSettingsThatAreNotFinite) {
    SolverRig rig;
    REQUIRE(rig.ready);
    for (const SolverKind kind : AllSolverKinds) {
        for (const float value : {platform::PlatformMath::QuietNaN<float>(),
                                  platform::PlatformMath::Infinity<float>()}) {
            UniquePtr<IkSolver> solver =
                rig.Make(kind, "thigh", "foot", "goal", rig.allocator, value);
            REQUIRE(solver);
            CHECK(!rig.Bind(*solver));
            CHECK(rig.report.issue == IkBindIssue::InvalidSetting);
        }
    }
}

TEST(IkSolver_LeavesThePoseForAGoalThatIsNotFinite) {
    SolverRig rig;
    REQUIRE(rig.ready);
    for (const SolverKind kind : AllSolverKinds) {
        UniquePtr<IkSolver> solver = rig.Make(kind, "thigh", "foot", "goal", rig.allocator);
        REQUIRE(solver);
        for (const bool rotates : {false, true}) {
            rig.Reload();
            Vec3d before[8];
            for (uint32 bone = 0; bone < 8; ++bone) {
                before[bone] = rig.Position(bone);
            }

            if (rotates) {
                rig.goals[0].rotation.y = platform::PlatformMath::QuietNaN<double>();
            } else {
                rig.goals[0].position.y = platform::PlatformMath::Infinity<double>();
            }

            CHECK(rig.Run(*solver) == IkSolveOutcome::Rejected);
            // 유한하지만 float에 담지 못하는 자리도 버린다.
            rig.ResetGoals();
            rig.goals[0].position = Vec3d(0.0, 1.0e300, 0.0);
            CHECK(rig.Run(*solver) == IkSolveOutcome::Rejected);
            for (uint32 bone = 0; bone < 8; ++bone) {
                CHECK(rig.Position(bone) == before[bone]);
            }

            CHECK(rig.IsConsistent());
        }
    }
}

TEST(IkSolver_BindsAgainToAnotherSkeleton) {
    // 앞에 본이 하나 더 있어 번호가 하나씩 밀린 뼈대로 옮겨 붙인다. 답은 같아야 한다.
    for (const SolverKind kind : AllSolverKinds) {
        SolverRig rig;
        REQUIRE(rig.ready);
        UniquePtr<IkSolver> solver = rig.Make(kind, "thigh", "foot", "goal", rig.allocator);
        REQUIRE(solver);
        rig.goals[0].position += Vec3d(4.0, 3.0, 20.0);
        REQUIRE(rig.Run(*solver) == IkSolveOutcome::Changed);

        // 이름이 하나도 맞지 않는 뼈대에는 붙지 못한다.
        TestRig other;
        other.Add("a", -1, Vec3::Zero());
        REQUIRE(other.Finish());
        CHECK(!other.Bind(*solver));

        TestRig shifted;
        REQUIRE(shifted.boneNames.TryPushBack(rig.Intern("extra")));
        REQUIRE(shifted.parents.TryPushBack(-1));
        REQUIRE(shifted.local.TryPushBack(Transform3f::Identity()));
        REQUIRE(shifted.evaluated.TryPushBack(true));
        for (usize bone = 0; bone < rig.boneNames.Size(); ++bone) {
            REQUIRE(shifted.boneNames.TryPushBack(rig.boneNames[bone]));
            REQUIRE(shifted.parents.TryPushBack(rig.parents[bone] + 1));
            REQUIRE(shifted.local.TryPushBack(rig.local[bone]));
            REQUIRE(shifted.evaluated.TryPushBack(rig.evaluated[bone]));
        }

        shifted.rawBoneCount = 8;
        REQUIRE(shifted.goalBones.TryPushBack({rig.Intern("goal"), 4}));
        REQUIRE(shifted.goals.TryPushBack(IkResolvedGoal{}));
        REQUIRE(shifted.Finish());
        shifted.goals[0].position += Vec3d(4.0, 3.0, 20.0);
        CHECK(shifted.Run(*solver) == IkSolveOutcome::Changed);
        for (uint32 bone = 0; bone < 8; ++bone) {
            CHECK(NearPoint(shifted.Position(bone + 1), rig.Position(bone), 1.0e-9));
        }
    }
}

TEST(IkSolver_RestsWhileItsBonesAreNotEvaluated) {
    // 멀어져서 발(3, 7)을 계산하지 않는 동안 쉬고, 돌아오면 다시 연결하지 않아도 앞과 같이 푼다.
    for (const SolverKind kind : AllSolverKinds) {
        SolverRig rig;
        REQUIRE(rig.ready);
        // 목표의 본은 늘 계산한다. 솔버가 자기 본을 보고 쉬어야 한다. 전신 솔버는 목표의 본만 푼다.
        const char* const goal = kind == SolverKind::FullBody ? "goal" : "otherGoal";
        UniquePtr<IkSolver> solver =
            rig.Make(kind, HasChain(kind) || kind == SolverKind::FullBody ? "thigh" : "foot",
                     "foot", goal, rig.allocator);
        REQUIRE(solver);
        REQUIRE(rig.Bind(*solver));
        auto work = solver->CreateWork(rig.allocator);
        REQUIRE(work);
        Vec3d first[8];
        for (int32 frame = 0; frame < 3; ++frame) {
            const bool isNear = frame != 1;
            for (const uint32 bone : {3u, 7u}) {
                rig.evaluated[bone] = isNear;
                rig.local[bone].translation.x =
                    isNear ? 0.0f : platform::PlatformMath::QuietNaN<float>();
            }

            rig.Reload();
            for (IkResolvedGoal& each : rig.goals) {
                each.position += Vec3d(6.0, 9.0, 20.0);
            }

            CHECK(solver->Solve({rig.goals.View()}, rig.pose, *work.Value()) ==
                  (isNear ? IkSolveOutcome::Changed : IkSolveOutcome::Unchanged));
            CHECK(rig.IsConsistent());
            for (uint32 bone = 0; bone < 8 && isNear; ++bone) {
                first[bone] = frame == 0 ? rig.Position(bone) : first[bone];
                CHECK(NearPoint(rig.Position(bone), first[bone], 1.0e-9));
            }
        }
    }
}

TEST(IkSolver_WorksOnScaledBones) {
    // 뿌리의 크기가 달라도 pose는 어긋나지 않는다. 0이면 목표에 닿지 못하지만 값은 유한하다.
    for (const SolverKind kind : AllSolverKinds) {
        for (const Vec3& scale : {Vec3::Splat(2.0f), Vec3(1.0f, 2.0f, 0.5f), Vec3::Splat(-1.0f),
                                  Vec3(1.0f, -1.0f, 1.0f), Vec3(1.0f, 0.0f, 1.0f), Vec3::Zero()}) {
            SolverRig rig;
            REQUIRE(rig.ready);
            UniquePtr<IkSolver> solver = rig.Make(kind, "thigh", "foot", "goal", rig.allocator);
            REQUIRE(solver);
            rig.local[0].scale = scale;
            rig.Reload();
            rig.goals[0].position += Vec3d(4.0, 3.0, 20.0);
            CHECK(rig.Run(*solver) != IkSolveOutcome::Rejected);
            CHECK(rig.ready && rig.IsConsistent(1.0e-3));
            for (uint32 bone = 0; bone < 8; ++bone) {
                CHECK(rig.Position(bone).IsFinite() && rig.Rotation(bone).IsFinite());
            }
        }
    }
}

TEST(IkSolver_ReportsMissingMemory) {
    SolverRig rig;
    REQUIRE(rig.ready);
    for (const SolverKind kind : AllSolverKinds) {
        test::NFailAllocator failing(rig.allocator);
        UniquePtr<IkSolver> solver = rig.Make(kind, "thigh", "foot", "goal", failing);
        REQUIRE(solver);
        failing.DisableFailure();
        REQUIRE(rig.Bind(*solver));
        const uint64 bindAttempts = failing.Attempts();
        CHECK(bindAttempts > 0 || kind == SolverKind::SetTransform);
        for (uint64 attempt = 1; attempt <= bindAttempts; ++attempt) {
            UniquePtr<IkSolver> fresh = rig.Make(kind, "thigh", "foot", "goal", failing);
            REQUIRE(fresh);
            failing.FailOnAttempt(attempt);
            IkBindReport report;
            auto bound = fresh->Bind(rig.Context(), report);
            CHECK(!bound && bound.Error() == ErrorCode::OutOfMemory);
        }

        failing.DisableFailure();
        REQUIRE(solver->CreateWork(failing));
        const uint64 workAttempts = failing.Attempts();
        CHECK(workAttempts > 0);
        for (uint64 attempt = 1; attempt <= workAttempts; ++attempt) {
            failing.FailOnAttempt(attempt);
            auto work = solver->CreateWork(failing);
            CHECK(!work && work.Error() == ErrorCode::OutOfMemory);
        }

        failing.DisableFailure();
    }
}

TEST(IkSolver_SolvesWithoutAllocating) {
    SolverRig rig;
    REQUIRE(rig.ready);
    for (const SolverKind kind : AllSolverKinds) {
        test::NFailAllocator counting(rig.allocator);
        UniquePtr<IkSolver> solver = rig.Make(kind, "pelvis", "foot", "goal", counting);
        REQUIRE(solver);
        REQUIRE(rig.Bind(*solver));
        auto work = solver->CreateWork(counting);
        REQUIRE(work);
        counting.FailFromAttempt(1);
        for (int32 frame = 0; frame < 3; ++frame) {
            rig.Reload();
            rig.goals[0].position += Vec3d(12.0, 3.0, 25.0 + frame);
            CHECK(solver->Solve({rig.goals.View()}, rig.pose, *work.Value()) ==
                  IkSolveOutcome::Changed);
        }

        CHECK(counting.Attempts() == 0);
        counting.DisableFailure();
    }
}

TEST(IkSolver_LaterSolversSeeEarlierResults) {
    // 몸통이 먼저 움직이면 다리가 발을 목표로 되돌린다.
    SolverRig rig;
    REQUIRE(rig.ready);
    const Vec3d pelvis = rig.Position(0);
    const Vec3d goal = rig.Position(3) + Vec3d(0.0, 0.0, -20.0);
    UniquePtr<IkSolver> body = rig.Make(SolverKind::BodyMover, "pelvis", "", "goal", rig.allocator);
    UniquePtr<IkSolver> limb = rig.Make(SolverKind::Limb, "thigh", "foot", "goal", rig.allocator);
    UniquePtr<IkSolver> pole = rig.Make(SolverKind::Pole, "thigh", "foot", "goal", rig.allocator);
    REQUIRE(body && limb && pole);
    rig.goals[0].position = goal;
    CHECK(rig.Run(*body) == IkSolveOutcome::Changed);
    CHECK(NearPoint(rig.Position(0), pelvis + Vec3d(0.0, 0.0, -20.0), 1.0e-6));
    CHECK(NearPoint(rig.Position(3), goal, 1.0e-6));
    rig.goals[0].position = goal + Vec3d(0.0, 0.0, 30.0);
    CHECK(rig.Run(*limb) == IkSolveOutcome::Changed);
    CHECK(NearPoint(rig.Position(3), rig.goals[0].position, 1.0e-4));
    CHECK(NearPoint(rig.Position(0), pelvis + Vec3d(0.0, 0.0, -20.0), 1.0e-6));
    // 무릎을 옆으로 돌려도 발은 그대로다. 가상 본도 발을 따라간다.
    const Vec3d foot = rig.Position(3);
    rig.goals[0].position = foot + Vec3d(300.0, 0.0, 40.0);
    CHECK(rig.Run(*pole) == IkSolveOutcome::Changed);
    CHECK(NearPoint(rig.Position(3), foot, 1.0e-6));
    CHECK(rig.Position(2).x > rig.Position(1).x + 5.0);
    CHECK(rig.IsConsistent());
}

} // namespace rocks
