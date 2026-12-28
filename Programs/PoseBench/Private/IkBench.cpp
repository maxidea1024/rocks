#include "BenchBody.h"
#include "BenchPoses.h"
#include "BenchTiming.h"
#include "IkBench.h"

#include <Base/InitializerList.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Move.h>
#include <IkRig/FullBodyIkSolverDefinition.h>
#include <IkRig/IkRigBinding.h>
#include <IkRig/IkRigGoal.h>
#include <IkRig/IkRigRunner.h>
#include <IkRig/IkRigTemplate.h>
#include <IkRig/LimbIkSolverDefinition.h>
#include <stdio.h>

namespace rocks::pose_bench {

namespace {

constexpr uint64 PoseSeed = 0x504f5345u;
// 목표가 본에서 떨어진 가장 먼 거리다(축마다, cm).
constexpr double GoalRange = 10.0;
constexpr int32 FullBodyIterations = 20;
// 한 회차에 적어도 이만큼 푼다. 시계의 눈금이 한 번의 값에 섞이지 않게 한다.
constexpr uint32 SolvesPerRound = 400;

enum class RigKind : uint8 {
    Empty,
    TwoLegs,
    FullBody,
};

struct Limb {
    StringView start;
    StringView end;
};

constexpr Limb Limbs[] = {{"thigh_l", "foot_l"},
                          {"thigh_r", "foot_r"},
                          {"upperarm_l", "hand_l"},
                          {"upperarm_r", "hand_r"}};
constexpr usize LegCount = 2;

usize LimbCount(RigKind kind) noexcept {
    switch (kind) {
    case RigKind::Empty:
        return 0;
    case RigKind::TwoLegs:
        return LegCount;
    case RigKind::FullBody:
        return Span<const Limb>(Limbs).Size();
    }

    return 0;
}

// 캐릭터 하나가 갖는 것이다.
struct Character {
    explicit Character(Allocator& allocator) noexcept : runner(allocator), local(allocator) {
    }

    IkRigRunner runner;
    Array<Transform3f> local;
};

// rig 하나를 몸에 연결하고 여러 캐릭터로 푼다.
class IkCase {
public:
    IkCase(BenchAllocator& allocator, BenchBody& body, const BenchPoses& poses,
           RigKind kind) noexcept
        : allocator_(allocator), poses_(poses), goalBones_(allocator), goals_(allocator),
          characters_(allocator) {
        RandomStream random(PoseSeed);
        isReady_ = MakeBinding(body, kind) && MakeGoals(random);
    }

    // count명으로 재어 한 줄을 찍는다.
    bool Run(const char* name, uint32 count, uint32 rounds) noexcept {
        if (!isReady_ || !Prepare(count)) {
            return false;
        }

        const uint32 passes = count >= SolvesPerRound ? 1 : SolvesPerRound / count;
        const uint64 solves = static_cast<uint64>(count) * passes;
        const auto each = [&](uint32 round, auto&& work) noexcept {
            for (uint32 pass = 0; pass < passes; ++pass) {
                for (uint32 index = 0; index < count; ++index) {
                    work(characters_[index], round * passes + pass + index);
                }
            }
        };

        // 첫 회차는 캐시를 데운다.
        each(0, [&](Character& character, uint32 pose) noexcept { Solve(character, pose); });
        const uint64 before = allocator_.AllocationCount();
        const BenchTiming copy = Measure(allocator_, rounds, solves, [&](uint32 round) noexcept {
            each(round, [&](Character& character, uint32 pose) noexcept { Copy(character, pose); });
        });
        const uint64 measured = allocator_.AllocationCount();
        const BenchTiming all = Measure(allocator_, rounds, solves, [&](uint32 round) noexcept {
            each(round,
                 [&](Character& character, uint32 pose) noexcept { Solve(character, pose); });
        });
        // 두 측정이 모으는 시간의 수가 같으므로 할당도 같아야 한다.
        const bool isQuiet = allocator_.AllocationCount() - measured == measured - before;
        printf("  %-22s %5u characters: %8.2f us (median %8.2f)%s\n", name, count,
               all.minimum - copy.minimum, all.median - copy.median, isQuiet ? "" : "  ALLOCATES");
        return isQuiet && !isRejected_;
    }

private:
    bool MakeBinding(BenchBody& body, RigKind kind) noexcept {
        Array<IkRigGoal> goals(allocator_);
        Array<IkRigTemplate::Solver> solvers(allocator_);
        FullBodyIkSolverDefinition full(allocator_);
        full.settings.rootBone = body.Intern("pelvis");
        full.settings.iterations = FullBodyIterations;
        for (usize index = 0; index < LimbCount(kind); ++index) {
            const Limb& limb = Limbs[index];
            IkRigGoal goal;
            goal.name = body.Intern(limb.end);
            goal.bone = goal.name;
            if (!goals.TryPushBack(goal) || !goalBones_.TryPushBack(body.Find(limb.end))) {
                return false;
            }

            if (kind == RigKind::FullBody) {
                FullBodyIkGoal reach;
                reach.goal = goal.name;
                if (!full.settings.goals.TryPushBack(reach)) {
                    return false;
                }

                continue;
            }

            LimbIkSolverDefinition leg(allocator_);
            leg.settings.startBone = body.Intern(limb.start);
            leg.settings.endBone = goal.bone;
            leg.settings.goal = goal.name;
            if (!AddSolver(leg, solvers)) {
                return false;
            }
        }

        if (kind == RigKind::FullBody && !AddSolver(full, solvers)) {
            return false;
        }

        const usize solverCount = solvers.Size();
        auto made = IkRigTemplate::Make(goals.View(), Move(solvers), allocator_);
        if (!made) {
            return false;
        }

        auto bound = BindIkRig(Move(made.Value()), body.Input(), allocator_);
        if (!bound) {
            return false;
        }

        binding_ = Move(bound.Value());
        return binding_->Issues().IsEmpty() && binding_->Solvers().Size() == solverCount;
    }

    bool AddSolver(const IkSolverDefinition& definition,
                   Array<IkRigTemplate::Solver>& solvers) noexcept {
        auto solver = definition.CreateSolver(allocator_);
        return solver &&
               solvers.TryPushBack({static_cast<uint32>(solvers.Size()), Move(solver.Value())})
                   .IsOk();
    }

    // pose마다 목표를 미리 만든다.
    bool MakeGoals(RandomStream& random) noexcept {
        for (uint32 pose = 0; pose < BenchPoses::PoseCount; ++pose) {
            for (usize index = 0; index < goalBones_.Size(); ++index) {
                const Transform3f& bone = poses_.Component(pose)[goalBones_[index]];
                const Vec3d away((random.NextDouble01() * 2.0 - 1.0) * GoalRange,
                                 (random.NextDouble01() * 2.0 - 1.0) * GoalRange,
                                 (random.NextDouble01() * 2.0 - 1.0) * GoalRange);
                IkGoal goal;
                goal.name = binding_->GoalBones()[index].goal;
                goal.position = Vec3d(bone.translation) + away;
                goal.rotation = Quatd(bone.rotation);
                if (!goals_.TryPushBack(goal)) {
                    return false;
                }
            }
        }

        return true;
    }

    bool Prepare(uint32 count) noexcept {
        while (characters_.Size() < count) {
            Character made(allocator_);
            if (!made.runner.Bind(binding_) || !made.local.TryResize(BenchBody::BoneCount) ||
                !characters_.TryPushBack(Move(made))) {
                return false;
            }
        }

        return true;
    }

    void Copy(Character& character, uint32 pose) noexcept {
        const Span<const Transform3f> from = poses_.Local(pose);
        for (usize bone = 0; bone < from.Size(); ++bone) {
            character.local[bone] = from[bone];
        }
    }

    void Solve(Character& character, uint32 pose) noexcept {
        Copy(character, pose);
        const usize goals = goalBones_.Size();
        const usize first = (pose % BenchPoses::PoseCount) * goals;
        for (usize index = 0; index < goals; ++index) {
            isRejected_ = !character.runner.SetGoal(goals_[first + index]) || isRejected_;
        }

        const IkRigSolveResult result = character.runner.Solve({}, character.local.View());
        isRejected_ = isRejected_ || result.rejectedSolver != IkRigSolveResult::NoSolver ||
                      result.isChanged != (goals > 0);
    }

    BenchAllocator& allocator_;
    const BenchPoses& poses_;
    SharedPtr<const IkRigBinding> binding_;
    // 목표가 놓인 본의 번호다.
    Array<uint32> goalBones_;
    // pose마다 목표의 수만큼 있다.
    Array<IkGoal> goals_;
    Array<Character> characters_;
    bool isReady_ = false;
    bool isRejected_ = false;
};

} // namespace

bool MeasureIk(BenchAllocator& allocator, uint32 characters, uint32 rounds) noexcept {
    NamePool names(allocator);
    if (!names.Initialize(NamePoolConfig{})) {
        return false;
    }

    BenchBody body(names, allocator, 1.0f);
    BenchPoses poses(allocator);
    RandomStream random(PoseSeed);
    if (!body.IsReady() || !poses.Fill(body, random)) {
        return false;
    }

    struct Row {
        const char* name;
        RigKind kind;
    };

    constexpr Row Rows[] = {{"read and write bones", RigKind::Empty},
                            {"two legs (limb)", RigKind::TwoLegs},
                            {"full body (4 goals)", RigKind::FullBody}};
    printf("IK, %u bones, per character:\n", static_cast<uint32>(BenchBody::BoneCount));
    for (const Row& row : Rows) {
        IkCase measured(allocator, body, poses, row.kind);
        for (const uint32 count : {1u, characters}) {
            if (!measured.Run(row.name, count, rounds)) {
                printf("  %s: failed\n", row.name);
                return false;
            }
        }
    }

    return body.IsReady();
}

} // namespace rocks::pose_bench
