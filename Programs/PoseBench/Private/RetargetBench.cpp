#include "BenchBody.h"
#include "BenchPoses.h"
#include "BenchStepContext.h"
#include "BenchTiming.h"
#include "RetargetBench.h"

#include <Base/InitializerList.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Move.h>
#include <IkRig/IkRigGoal.h>
#include <IkRig/LimbIkSolverDefinition.h>
#include <Object/ObjectRegistry.h>
#include <Object/TypeRegistry.h>
#include <PoseRetarget/ChainRetargetStepDefinition.h>
#include <PoseRetarget/IkRetargetStepDefinition.h>
#include <PoseRetarget/PelvisRetargetStepDefinition.h>
#include <PoseRetarget/RetargetBinding.h>
#include <PoseRetarget/RetargetRunner.h>
#include <PoseRetarget/RetargetTemplate.h>
#include <stdio.h>

namespace rocks::pose_bench {

namespace {

constexpr uint64 PoseSeed = 0x52455441u;
constexpr uint64 BenchContext = 0x504f534542454e43ull;
// 대상은 팔다리가 짧다.
constexpr float TargetLimbScale = 0.75f;
constexpr double FrameSeconds = 1.0 / 60.0;
constexpr uint32 RunsPerRound = 1000;

enum class RetargetKind : uint8 {
    Empty,
    PelvisAndChains,
    WithLegIk,
};

struct Chain {
    StringView name;
    StringView start;
    StringView end;
    bool hasGoal = false;
};

constexpr Chain Chains[] = {
    {"spine", "spine_01", "spine_05"},          {"head", "neck_01", "head"},
    {"arm_l", "clavicle_l", "hand_l"},          {"arm_r", "clavicle_r", "hand_r"},
    {"leg_l", "thigh_l", "foot_l", true},       {"leg_r", "thigh_r", "foot_r", true},
    {"thumb_l", "thumb_01_l", "thumb_03_l"},    {"thumb_r", "thumb_01_r", "thumb_03_r"},
    {"index_l", "index_01_l", "index_03_l"},    {"index_r", "index_01_r", "index_03_r"},
    {"middle_l", "middle_01_l", "middle_03_l"}, {"middle_r", "middle_01_r", "middle_03_r"},
};

struct Character {
    explicit Character(Allocator& allocator) noexcept
        : runner(allocator), source(allocator), local(allocator) {
    }

    RetargetRunner runner;
    // 노드가 담는 원본의 pose다.
    Array<Transform3f> source;
    Array<Transform3f> local;
};

// 리타깃 하나를 두 몸에 연결하고 여러 캐릭터로 옮긴다.
class RetargetCase {
public:
    RetargetCase(BenchAllocator& allocator, BenchBody& source, BenchBody& target,
                 const BenchPoses& poses, RetargetKind kind) noexcept
        : allocator_(allocator), source_(source), target_(target), poses_(poses), types_(allocator),
          registry_(allocator, types_, ContextId{BenchContext, 1}), characters_(allocator) {
        isReady_ = MakeTemplate(kind);
    }

    // 연결 한 번의 시간과, 연결과 러너가 쓰는 메모리를 찍는다.
    bool Bind(const char* name, uint32 rounds) noexcept {
        if (!isReady_) {
            return false;
        }

        const uint64 before = allocator_.LiveBytes();
        auto bound = BindOnce();
        if (!bound || !bound.Value()->Issues().IsEmpty()) {
            return false;
        }

        binding_ = Move(bound.Value());
        const uint64 shared = allocator_.LiveBytes() - before;
        RetargetRunner runner(allocator_);
        if (!runner.Bind(binding_)) {
            return false;
        }

        const uint64 each = allocator_.LiveBytes() - before - shared + sizeof(RetargetRunner);
        bool isBound = true;
        const BenchTiming timing = Measure(
            allocator_, rounds, 1, [&](uint32) noexcept { isBound = BindOnce() && isBound; });
        printf("  %-22s bind %8.1f us, binding %llu bytes, runner %llu bytes\n", name,
               timing.minimum, static_cast<unsigned long long>(shared),
               static_cast<unsigned long long>(each));
        return isBound;
    }

    // count명으로 재어 한 줄을 찍는다. Bind 뒤에 부른다.
    bool Run(const char* name, uint32 count, uint32 rounds) noexcept {
        if (!Prepare(count)) {
            return false;
        }

        const uint32 passes = count >= RunsPerRound ? 1 : RunsPerRound / count;
        const uint64 runs = static_cast<uint64>(count) * passes;
        const auto each = [&](uint32 round, auto&& work) noexcept {
            for (uint32 pass = 0; pass < passes; ++pass) {
                for (uint32 index = 0; index < count; ++index) {
                    work(characters_[index], round * passes + pass + index);
                }
            }
        };

        // 첫 회차는 캐시를 데운다.
        each(0, [&](Character& character, uint32 pose) noexcept { Retarget(character, pose); });
        const uint64 before = allocator_.AllocationCount();
        const BenchTiming copy = Measure(allocator_, rounds, runs, [&](uint32 round) noexcept {
            each(round, [&](Character& character, uint32 pose) noexcept { Copy(character, pose); });
        });
        const uint64 measured = allocator_.AllocationCount();
        const BenchTiming all = Measure(allocator_, rounds, runs, [&](uint32 round) noexcept {
            each(round,
                 [&](Character& character, uint32 pose) noexcept { Retarget(character, pose); });
        });
        // 두 측정이 모으는 시간의 수가 같으므로 할당도 같아야 한다.
        const bool isQuiet = allocator_.AllocationCount() - measured == measured - before;
        printf("  %-22s %5u characters: %8.2f us (median %8.2f), source copy %6.3f us%s\n", name,
               count, all.minimum - copy.minimum, all.median - copy.median, copy.minimum,
               isQuiet ? "" : "  ALLOCATES");
        return isQuiet && !isRejected_;
    }

private:
    Result<SharedPtr<const RetargetBinding>> BindOnce() noexcept {
        return BindRetarget(retarget_, {source_.Input(), target_.Input()}, allocator_);
    }

    bool MakeTemplate(RetargetKind kind) noexcept {
        auto made = SharedPtr<RetargetTemplate>::TryMake(allocator_, allocator_);
        auto rig = MakeLegRig();
        if (!made || !rig || !FillRig(source_, made.Value()->source) ||
            !FillRig(target_, made.Value()->target)) {
            return false;
        }

        const ObjectAccessContext access = registry_.OwnerAccess();
        BenchStepContext context(registry_, access, allocator_, Move(rig.Value()));
        PelvisRetargetStepDefinition pelvis(allocator_);
        ChainRetargetStepDefinition chains(allocator_);
        IkRetargetStepDefinition legs(allocator_);
        for (const Chain& chain : Chains) {
            RetargetChainMap map;
            map.targetChain = target_.Intern(chain.name);
            map.sourceChain = map.targetChain;
            RetargetChainSettings moved;
            moved.chain = map.targetChain;
            RetargetIkChainSettings solved;
            solved.chain = map.targetChain;
            if (!made.Value()->chainMap.TryPushBack(map) ||
                !chains.settings.chains.TryPushBack(moved) ||
                (chain.hasGoal && !legs.settings.chains.TryPushBack(solved))) {
                return false;
            }
        }

        const bool isFilled =
            kind == RetargetKind::Empty ||
            (AddStep(*made.Value(), pelvis, context) && AddStep(*made.Value(), chains, context) &&
             (kind != RetargetKind::WithLegIk || AddStep(*made.Value(), legs, context)));
        retarget_ = Move(made.Value());
        return isFilled && source_.IsReady() && target_.IsReady();
    }

    bool FillRig(BenchBody& body, RetargetRig& rig) noexcept {
        rig.pelvisBone = body.Intern("pelvis");
        rig.rootBone = body.Intern("root");
        for (const Chain& chain : Chains) {
            IkRigChain made;
            made.name = body.Intern(chain.name);
            made.startBone = body.Intern(chain.start);
            made.endBone = body.Intern(chain.end);
            made.goal = chain.hasGoal ? made.endBone : Name{};
            if (!rig.chains.TryPushBack(made)) {
                return false;
            }
        }

        return true;
    }

    // 목표가 있는 사슬마다 팔다리 솔버 하나다. 목표의 이름은 끝 본의 이름이다.
    Result<SharedPtr<const IkRigTemplate>> MakeLegRig() noexcept {
        Array<IkRigGoal> goals(allocator_);
        Array<IkRigTemplate::Solver> solvers(allocator_);
        for (const Chain& chain : Chains) {
            if (!chain.hasGoal) {
                continue;
            }

            IkRigGoal goal;
            goal.name = target_.Intern(chain.end);
            goal.bone = goal.name;
            LimbIkSolverDefinition leg(allocator_);
            leg.settings.startBone = target_.Intern(chain.start);
            leg.settings.endBone = goal.bone;
            leg.settings.goal = goal.name;
            auto solver = leg.CreateSolver(allocator_);
            if (!solver) {
                return Result<SharedPtr<const IkRigTemplate>>::Failure(solver.Error());
            }

            const uint32 index = static_cast<uint32>(solvers.Size());
            if (!goals.TryPushBack(goal) || !solvers.TryPushBack({index, Move(solver.Value())})) {
                return Result<SharedPtr<const IkRigTemplate>>::Failure(ErrorCode::OutOfMemory);
            }
        }

        return IkRigTemplate::Make(goals.View(), Move(solvers), allocator_);
    }

    static bool AddStep(RetargetTemplate& retarget, const RetargetStepDefinition& definition,
                        RetargetStepCreateContext& context) noexcept {
        auto step = definition.CreateStep(context);
        if (!step || step.Value().Get() == nullptr) {
            return false;
        }

        RetargetTemplate::Step made;
        made.index = static_cast<uint32>(retarget.steps.Size());
        made.step = Move(step.Value());
        return retarget.steps.TryPushBack(Move(made)).IsOk();
    }

    bool Prepare(uint32 count) noexcept {
        while (characters_.Size() < count) {
            Character made(allocator_);
            if (!made.runner.Bind(binding_) || !made.source.TryResize(BenchBody::BoneCount) ||
                !made.local.TryResize(BenchBody::BoneCount) ||
                !characters_.TryPushBack(Move(made))) {
                return false;
            }
        }

        return true;
    }

    void Copy(Character& character, uint32 pose) noexcept {
        const Span<const Transform3f> from = poses_.Component(pose);
        for (usize bone = 0; bone < from.Size(); ++bone) {
            character.source[bone] = from[bone];
        }
    }

    void Retarget(Character& character, uint32 pose) noexcept {
        Copy(character, pose);
        RetargetInput input;
        input.source = character.source.View();
        input.deltaSeconds = FrameSeconds;
        const RetargetResult result = character.runner.Run(input, character.local.View());
        isRejected_ = isRejected_ || result.rejectedStep != RetargetResult::None ||
                      result.invalidSourceBone != RetargetResult::None;
    }

    BenchAllocator& allocator_;
    BenchBody& source_;
    BenchBody& target_;
    const BenchPoses& poses_;
    TypeRegistry types_;
    ObjectRegistry registry_;
    SharedPtr<const RetargetTemplate> retarget_;
    SharedPtr<const RetargetBinding> binding_;
    Array<Character> characters_;
    bool isReady_ = false;
    bool isRejected_ = false;
};

} // namespace

bool MeasureRetarget(BenchAllocator& allocator, uint32 characters, uint32 rounds) noexcept {
    NamePool names(allocator);
    if (!names.Initialize(NamePoolConfig{})) {
        return false;
    }

    BenchBody source(names, allocator, 1.0f);
    BenchBody target(names, allocator, TargetLimbScale);
    BenchPoses poses(allocator);
    RandomStream random(PoseSeed);
    if (!source.IsReady() || !target.IsReady() || !poses.Fill(source, random)) {
        return false;
    }

    struct Row {
        const char* name;
        RetargetKind kind;
    };

    constexpr Row Rows[] = {{"read and write bones", RetargetKind::Empty},
                            {"pelvis and 12 chains", RetargetKind::PelvisAndChains},
                            {"with two leg IK", RetargetKind::WithLegIk}};
    printf("Pose retarget, %u bones, per character:\n", static_cast<uint32>(BenchBody::BoneCount));
    for (const Row& row : Rows) {
        RetargetCase measured(allocator, source, target, poses, row.kind);
        bool isDone = measured.Bind(row.name, rounds);
        for (const uint32 count : {1u, characters}) {
            isDone = isDone && measured.Run(row.name, count, rounds);
        }

        if (!isDone) {
            printf("  %s: failed\n", row.name);
            return false;
        }
    }

    return true;
}

} // namespace rocks::pose_bench
