#pragma once

#include <AnimationGraph/Nodes/AnimationWeightSource.h>
#include <AnimationGraph/Tests/AnimationGraphPlayTestScene.h>
#include <Core/Math/Rotator.h>
#include <IkRig/IkRigTemplate.h>
#include <IkRig/IkSolver.h>
#include <IkRigAnimation/AnimationIkGoalPins.generated.h>
#include <IkRigAnimation/AnimationIkGoalPins.h>
#include <IkRigAnimation/AnimationIkRigProperties.generated.h>
#include <IkRigAnimation/AnimationIkRigProperties.h>
#include <IkRigAnimation/IkGoalInput.h>
#include <IkRigAnimation/IkRigAnimationModule.h>
#include <IkRigAnimation/IkRigNodeAsset.h>
#include <IkRigAnimation/IkRigNodeKeys.h>

// IK Rig 노드를 손으로 만든 그래프에서 재생하는 시험의 장면이다(Docs/Design/IkRig 5.5절).
namespace ik_rig_node_test {

using namespace animation_graph_play_test;

// 솔버가 푸는 대신 하는 일이다.
enum class ProbeMode : uint8 {
    // 켜진 목표의 본을 목표의 자리로 옮긴다.
    Reach,
    // 옮긴 자리의 z에 지금까지 푼 수를 더한다. 기억이 남는지 본다.
    Drift,
    // 결과를 버렸다고 답한다.
    Reject,
    // 메시에 연결되지 않는다.
    Rest,
    // 첫 목표의 본이 닿을 만큼 root를 옮긴다. 묻지 않은 본의 목표가 다른 본을 옮기는 솔버다.
    Lean,
};

// 목표를 그대로 따르는 솔버다. 실제 솔버의 계산은 IkRig의 시험이 본다.
class ProbeSolver final : public IkSolver {
public:
    explicit ProbeSolver(ProbeMode mode) noexcept : mode_(mode) {
    }

    Result<bool> Bind(const IkBindContext& context, IkBindReport& report) noexcept override {
        report = {};
        if (mode_ == ProbeMode::Rest) {
            report.issue = IkBindIssue::ChainTooShort;
            return Result<bool>::Success(false);
        }

        goals_ = context.goals;
        return Result<bool>::Success(true);
    }

    Result<UniquePtr<IkSolverWork>> CreateWork(Allocator& allocator) const noexcept override {
        auto made = UniquePtr<Work>::TryMake(allocator);
        return made ? Result<UniquePtr<IkSolverWork>>::Success(Move(made.Value()))
                    : Result<UniquePtr<IkSolverWork>>::Failure(made.Error());
    }

    Result<UniquePtr<IkSolver>> CloneUnbound(Allocator& allocator) const noexcept override {
        return Make(mode_, allocator);
    }

    IkSolveOutcome Solve(const IkSolveInput& input, IkPose& pose,
                         IkSolverWork& work) const noexcept override {
        if (mode_ == ProbeMode::Reject) {
            return IkSolveOutcome::Rejected;
        }

        Work& own = static_cast<Work&>(work);
        const double drift = mode_ == ProbeMode::Drift ? own.solved : 0.0;
        own.solved += input.updatesMemory ? 1.0 : 0.0;
        bool moved = false;
        if (mode_ == ProbeMode::Lean) {
            const IkResolvedGoal& goal = input.goals[0];
            Transform3d root = pose.Component(0);
            root.translation =
                root.translation + goal.position - pose.Component(goals_[0].bone).translation;
            moved = goal.isEnabled && pose.MoveBone(0, root);
            return moved ? IkSolveOutcome::Changed : IkSolveOutcome::Unchanged;
        }

        // 본을 옮기면 자식이 따라오므로 부모부터 옮긴다. 본의 번호는 부모가 앞이다.
        for (uint32 bone = 0; bone < pose.Hierarchy().BoneCount(); ++bone) {
            for (usize index = 0; index < input.goals.Size(); ++index) {
                const IkResolvedGoal& goal = input.goals[index];
                if (goals_[index].bone != bone || !goal.isEnabled) {
                    continue;
                }

                Transform3d target = pose.Component(bone);
                target.translation = goal.position + Vec3d(0.0, 0.0, drift);
                target.rotation = goal.rotation;
                moved = pose.MoveBone(bone, target) || moved;
            }
        }

        return moved ? IkSolveOutcome::Changed : IkSolveOutcome::Unchanged;
    }

    static Result<UniquePtr<IkSolver>> Make(ProbeMode mode, Allocator& allocator) noexcept {
        auto made = UniquePtr<ProbeSolver>::TryMake(allocator, mode);
        return made ? Result<UniquePtr<IkSolver>>::Success(Move(made.Value()))
                    : Result<UniquePtr<IkSolver>>::Failure(made.Error());
    }

private:
    struct Work final : IkSolverWork {
        void Forget() noexcept override {
            solved = 0.0;
        }

        double solved = 0.0;
    };

    ProbeMode mode_;
    // 연결한 rig의 것이다. 솔버는 rig보다 먼저 없어진다.
    Span<const IkGoalBone> goals_;
};

// 목표 하나의 핀이다.
struct GoalPins {
    StringView name;
    bool position = true;
    bool positionAlpha = false;
    bool rotation = false;
    bool rotationAlpha = false;
    IkGoalSpace positionSpace = IkGoalSpace::Component;
    IkGoalSpace rotationSpace = IkGoalSpace::Component;
};

struct IkNodeOptions {
    AnimationWeightSource weight = AnimationWeightSource::Float;
    bool startsFromReferencePose = false;
    int32 maxLod = -1;
    uint32 rig = 0;
};

inline constexpr float SolveTolerance = 1.0e-3f;

inline bool Near(const Vec3& left, const Vec3& right) noexcept {
    return (left - right).Length() < SolveTolerance;
}

inline constexpr StringView WeightCurveName = "IkWeight";

// 장면의 본은 root, child, tip이고 child는 root에서 (클립의 x, 10, 0), tip은 child에서 (0, 10, 0)
// 떨어져 있다. rig의 목표는 tip의 "hand"와 child의 "elbow"다. 그래프는 출력, IK 노드, 클립이다.
struct IkNodeScene : PlayScene {
    static constexpr float ClipX = 3.0f;
    static constexpr uint32 IkNode = 1;

    explicit IkNodeScene(ProbeMode mode = ProbeMode::Reach) noexcept {
        // 본만 옮기므로 속성은 입력의 값에 남는다.
        checksAttributes = false;
        ready = ready && nodes.Register(IkRigAnimationNodeType(), ModuleLease()).IsOk() &&
                AddHold(ClipX) && clips.AddCurve(0, "Smile", 0.5f, 0.5f) && AddRig(mode);
    }

    // rig 하나를 더한다. ghost면 메시에 없는 본의 목표도 있다.
    bool AddRig(ProbeMode mode, bool ghost = false) noexcept {
        Array<IkRigGoal> goals(Memory());
        const auto add = [&](StringView name, StringView bone) noexcept {
            IkRigGoal goal;
            goal.name = N(name);
            goal.bone = N(bone);
            return goals.TryPushBack(goal).IsOk();
        };
        Array<IkRigTemplate::Solver> solvers(Memory());
        auto solver = ProbeSolver::Make(mode, Memory());
        if (!add("hand", "tip") || !add("elbow", "child") || (ghost && !add("ghost", "tail")) ||
            !solver) {
            return false;
        }

        IkRigTemplate::Solver entry;
        entry.index = SolverNumber;
        entry.solver = Move(solver.Value());
        if (!solvers.TryPushBack(Move(entry))) {
            return false;
        }

        auto rig = IkRigTemplate::Make(goals.View(), Move(solvers), Memory());
        if (!rig) {
            return false;
        }

        auto asset = SharedPtr<IkRigNodeAsset>::TryMake(Memory(), Move(rig.Value()));
        return asset &&
               nodeAssets.TryPushBack(SharedPtr<const AnimationNodeAsset>(Move(asset.Value())));
    }

    // 에셋의 솔버 번호다. 끈 솔버가 앞에 있던 것처럼 0이 아니다.
    static constexpr uint32 SolverNumber = 4;

    AnimationValueRef Vector(StringView name, const Vec3& value) noexcept {
        return Param(name, AnimationValueType::Vec3, Slot::FromFloat(value.x, value.y, value.z));
    }

    void SetVector(AnimationValueRef parameter, const Vec3& value) noexcept {
        Set(parameter, Slot::FromFloat(value.x, value.y, value.z));
    }

    // 마지막에 더한 노드에 속성을 적는다.
    void WriteProperties(std::initializer_list<GoalPins> goals,
                         const IkNodeOptions& options) noexcept {
        t.tables.poses.Last().properties =
            t.Append(PropertyRecord(Span<const GoalPins>(goals.begin(), goals.size()), options));
    }

    Array<uint8> PropertyRecord(Span<const GoalPins> goals,
                                const IkNodeOptions& options = {}) noexcept {
        Array<Array<uint8>> rows(Memory());
        for (const GoalPins& goal : goals) {
            CHECK(rows.TryPushBack(GoalRecord(goal)));
        }

        const Array<uint8> weight =
            Record<AnimationWeightInput>([&](NodePropertyWriter& writer) noexcept {
                return writer.WriteEnum("source", options.weight) &&
                       writer.WriteText("curveName", WeightCurveName);
            });
        return Record<AnimationIkRigProperties>([&](NodePropertyWriter& writer) noexcept {
            return writer.WriteGuid("rig", NodeAssetGuid(options.rig)) &&
                   writer.WriteRecordArray("goals", GeneratedType<AnimationIkGoalPins>::Schema(),
                                           rows.View()) &&
                   writer.WriteRecord("weight", GeneratedType<AnimationWeightInput>::Schema(),
                                      weight.View()) &&
                   writer.WriteBool("startsFromReferencePose", options.startsFromReferencePose) &&
                   writer.WriteInteger("maxLod", options.maxLod);
        });
    }

    Array<uint8> GoalRecord(const GoalPins& goal) noexcept {
        return Record<AnimationIkGoalPins>([&](NodePropertyWriter& writer) noexcept {
            return writer.WriteText("name", goal.name) &&
                   writer.WriteBool("position", goal.position) &&
                   writer.WriteBool("positionAlpha", goal.positionAlpha) &&
                   writer.WriteBool("rotation", goal.rotation) &&
                   writer.WriteBool("rotationAlpha", goal.rotationAlpha) &&
                   writer.WriteEnum("positionSpace", goal.positionSpace) &&
                   writer.WriteEnum("rotationSpace", goal.rotationSpace);
        });
    }

    // 출력, IK 노드, 클립을 놓고 시작한다. inputs는 가중 핀(커브면 없음)과 목표의 핀이다.
    bool StartIk(std::initializer_list<GoalPins> goals,
                 std::initializer_list<AnimationValueRef> inputs,
                 const IkNodeOptions& options = {}) noexcept {
        return StartIkWith(goals, Span<const AnimationValueRef>(inputs.begin(), inputs.size()),
                           options);
    }

    // 핀의 수가 실행 중에 정해지는 StartIk다.
    bool StartIkWith(std::initializer_list<GoalPins> goals, Span<const AnimationValueRef> inputs,
                     const IkNodeOptions& options = {}) noexcept {
        PlaceIkWith(goals, inputs, options);
        return Start();
    }

    void PlaceIk(std::initializer_list<GoalPins> goals,
                 std::initializer_list<AnimationValueRef> inputs,
                 const IkNodeOptions& options = {}) noexcept {
        PlaceIkWith(goals, Span<const AnimationValueRef>(inputs.begin(), inputs.size()), options);
    }

    void PlaceIkWith(std::initializer_list<GoalPins> goals, Span<const AnimationValueRef> inputs,
                     const IkNodeOptions& options = {}) noexcept {
        (void)t.Pose(AnimationOutputNodeKey, {IkNode});
        const uint32 node = options.startsFromReferencePose ? t.Pose(IkRigNodeKey, {})
                                                            : t.Pose(IkRigNodeKey, {IkNode + 1});
        t.tables.poses[node].inputs = t.InputsOf(inputs);

        WriteProperties(goals, options);
        if (!options.startsFromReferencePose) {
            (void)PlayClip(0);
        }
    }

    // --- 평가 ---

    bool EvaluateWith(const AnimationGraphEvaluation& options) noexcept {
        return graph->Evaluate(clips.required, pose, poseChannels, options).IsOk();
    }

    // 게임이 goals를 준 것처럼 평가한다.
    bool EvaluateGoals(Span<const IkGoal> goals) noexcept {
        const IkGoalInput given{goals};
        AnimationGraphEvaluation options;
        return options.inputs.Add(given) && EvaluateWith(options);
    }

    // 갱신하고 평가한 tip의 자리다. 실패하면 시험도 실패한다.
    Vec3 Solve(double seconds = 0.125) noexcept {
        CHECK(Update(seconds) && Evaluate());
        return At(Tip);
    }

    // 본의 component 자리다.
    Vec3 At(uint16 bone) const noexcept {
        Transform3d at = Transform3d::Identity();
        const Span<const Transform3f> local = pose.Local();
        for (uint16 parent = 0; parent <= bone; ++parent) {
            at = Transform3d::MultiplyDiscardShear(local[parent].ToTransform3d(), at);
        }

        return Vec3(at.translation);
    }

    Quat RotationAt(uint16 bone) const noexcept {
        Quat at = Quat::Identity();
        for (uint16 parent = 0; parent <= bone; ++parent) {
            at = at * pose.Local()[parent].rotation;
        }

        return at;
    }

    // tip이 클립의 자리에 있는지다.
    bool IsAtClip() const noexcept {
        return Near(At(Tip), ClipTip());
    }

    static Vec3 ClipTip() noexcept {
        return Vec3(ClipX, 20.0f, 0.0f);
    }
};

inline constexpr Vec3 PinTarget(12.0f, 5.0f, 7.0f);

inline IkGoal GoalAt(Name name, const Vec3d& position) noexcept {
    IkGoal goal;
    goal.name = name;
    goal.position = position;
    goal.rotationAlpha = 0.0f;
    return goal;
}

} // namespace ik_rig_node_test
