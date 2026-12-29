#include "IkGoalRecorder.h"
#include "IkRigAnimationLog.h"
#include "IkRigAnimationSettings.h"
#include "IkRigNodeSettings.h"

#include <AnimationGraph/AnimationBindContext.h>
#include <AnimationGraph/AnimationEvaluateContext.h>
#include <AnimationGraph/AnimationGraphBinding.h>
#include <AnimationGraph/AnimationGraphProgram.h>
#include <AnimationGraph/AnimationUpdateContext.h>
#include <AnimationGraph/AnimationValueSlot.h>
#include <AnimationGraph/Nodes/AnimationPoseNodeTable.h>
#include <AnimationRuntime/Blend/AnimationBlendWeight.h>
#include <AnimationRuntime/Pose.h>
#include <AnimationRuntime/PoseBlend.h>
#include <AnimationRuntime/PoseSkeleton.h>
#include <AnimationRuntime/RequiredBones.h>
#include <Core/Containers/Array.h>
#include <Core/Math/Rotator.h>
#include <Core/Math/Vector3.h>
#include <Core/Move.h>
#include <IkRig/IkBindIssue.h>
#include <IkRig/IkGoalBone.h>
#include <IkRig/IkPose.h>
#include <IkRig/IkResolvedGoal.h>
#include <IkRig/IkRig.generated.h>
#include <IkRig/IkRig.h>
#include <IkRig/IkRigBinding.h>
#include <IkRig/IkRigRunner.h>
#include <IkRigAnimation/AnimationIkRigProperties.generated.h>
#include <IkRigAnimation/AnimationIkRigProperties.h>
#include <IkRigAnimation/IkGoalInput.h>
#include <IkRigAnimation/IkRigAnimationModule.h>
#include <IkRigAnimation/IkRigNodeAsset.h>
#include <IkRigAnimation/IkRigNodeKeys.h>
#include <IkRigAnimation/SkeletonHierarchy.h>
#include <Meta/GeneratedType.h>

// IK Rig 노드다(Docs/Design/IkRig 5.2절, UE FAnimNode_IKRig). 풀이는 IkRigRunner가 한다.
namespace rocks {

namespace ik_rig_node {

constexpr AnimationNodePin OutputPins[] = {
    AnimationOutputPin("Pose", AnimationPinType::Pose),
};

constexpr AnimationNodeAssetField AssetFields[] = {
    {"rig", &GeneratedType<IkRig>::Id, &ReadIkRigNodeAsset},
};

// rig를 메시에 연결한 것이다. 같은 메시를 쓰는 캐릭터가 함께 쓴다.
class Shared {
public:
    explicit Shared(Allocator& allocator) noexcept : allocator_(allocator) {
    }

    // 메시에 없는 본과 쉬는 솔버는 경고로 남기고 연결을 이어 간다.
    Result<void> Bind(AnimationBindContext& context, const IkRigNodeSettings& settings) noexcept {
        const IkRigNodeAsset* const asset = context.NodeAsset<IkRigNodeAsset>(settings.rig);
        if (asset == nullptr) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        if (auto bound = BindBones(asset->Rig(), context.Bones()); !bound) {
            return bound;
        }

        for (const IkRigBindIssue& issue : binding_->Issues()) {
            const uint32 item = issue.solver == IkRigBindIssue::NoSolver
                                    ? AnimationGraphWarning::NoItem
                                    : issue.solver;
            auto warned = context.WarnProblem(DescribeIkBindIssue(issue.issue), issue.name, item);
            if (!warned) {
                return warned;
            }
        }

        return WarnUnknownPins(context, settings);
    }

    const SharedPtr<const IkRigBinding>& Binding() const noexcept {
        return binding_;
    }

private:
    Result<void> BindBones(const SharedPtr<const IkRigTemplate>& rig,
                           const PoseSkeleton& bones) noexcept {
        SkeletonHierarchy hierarchy(allocator_);
        if (auto filled = hierarchy.Fill(bones); !filled) {
            return filled;
        }

        auto bound = BindIkRig(rig, hierarchy.Input(), allocator_);
        if (!bound) {
            return Result<void>::Failure(bound.Error());
        }

        binding_ = Move(bound.Value());
        return Result<void>::Success();
    }

    Result<void> WarnUnknownPins(AnimationBindContext& context,
                                 const IkRigNodeSettings& settings) const noexcept {
        for (const IkGoalPinSettings& goal : settings.goals) {
            if (binding_->Template().FindGoal(goal.name) >= 0) {
                continue;
            }

            auto warned =
                context.WarnProblem(DescribeIkBindIssue(IkBindIssue::MissingGoal), goal.name);
            if (!warned) {
                return warned;
            }
        }

        return Result<void>::Success();
    }

    Allocator& allocator_;
    SharedPtr<const IkRigBinding> binding_;
};

Vec3d VectorOfPin(AnimationValueSlot value) noexcept {
    return Vec3d(value.Component(0), value.Component(1), value.Component(2));
}

// 회전 핀의 각도(도)다. X가 roll, Y가 pitch, Z가 yaw다(UE FRotator::MakeFromEuler).
Quatd RotationOfPin(AnimationValueSlot value) noexcept {
    const Vec3d degrees = VectorOfPin(value);
    return Rotator<double>(degrees.y, degrees.z, degrees.x).ToQuaternion();
}

// 핀의 지금 값이다. input은 이 목표의 첫 핀이고, 읽은 만큼 나아간다.
IkGoal ReadGoalPins(const AnimationUpdateContext& context, const IkGoalPinSettings& settings,
                    uint32& input) noexcept {
    IkGoal goal;
    goal.name = settings.name;
    goal.positionSpace = settings.positionSpace;
    goal.rotationSpace = settings.rotationSpace;
    goal.positionAlpha = settings.position ? 1.0f : 0.0f;
    goal.rotationAlpha = settings.rotation ? 1.0f : 0.0f;
    if (settings.position) {
        goal.position = VectorOfPin(context.Value(input++));
    }

    if (settings.positionAlpha) {
        goal.positionAlpha = context.Value(input++).AsFloat();
    }

    if (settings.rotation) {
        goal.rotation = RotationOfPin(context.Value(input++));
    }

    if (settings.rotationAlpha) {
        goal.rotationAlpha = context.Value(input++).AsFloat();
    }

    return goal;
}

// 캐릭터 하나의 풀이다.
class Node {
public:
    using Settings = IkRigNodeSettings;
    using Shared = ik_rig_node::Shared;

    explicit Node(Allocator& allocator) noexcept
        : runner_(allocator), pinGoals_(allocator), missingSources_(allocator) {
    }

    Result<void> Create(const AnimationGraphBinding& binding, const Settings& settings,
                        const Shared& shared) noexcept {
        if (auto checked = animation_nodes::CheckEasing(binding, settings.weight.easing);
            !checked) {
            return checked;
        }

        if (auto sized = pinGoals_.TryResize(settings.goals.Size()); !sized) {
            return sized;
        }

        return runner_.Bind(shared.Binding());
    }

    void Reset() noexcept {
        weightInput_.Reset();
        weight_ = 0.0f;
        runner_.Forget();
    }

    Result<void> Update(AnimationUpdateContext& context, const Settings& settings,
                        const Shared&) noexcept {
        if (!settings.startsFromReferencePose) {
            context.UpdatePose(0, 1.0f);
        }

        // 쓰이지 않는 동안 기억한 방향은 지금 자세와 이어지지 않는다.
        if (context.IsRestarted()) {
            runner_.Forget();
        }

        if (animation_nodes::IsPastMaxLod(context, settings.maxLod)) {
            weight_ = 0.0f;
            return Result<void>::Success();
        }

        weight_ = weightInput_.Update(context, settings.weight);
        if (weight_ <= ZeroAnimationBlendWeight) {
            return Result<void>::Success();
        }

        uint32 input = settings.FirstGoalInput();
        for (usize index = 0; index < settings.goals.Size(); ++index) {
            pinGoals_[index] = ReadGoalPins(context, settings.goals[index], input);
        }

        return Result<void>::Success();
    }

    Result<void> Evaluate(AnimationEvaluateContext& context, const Settings& settings,
                          const Shared&) noexcept {
        auto output = settings.startsFromReferencePose ? context.NewOutput() : context.TakeInput(0);
        if (!output) {
            return Result<void>::Failure(output.Error());
        }

        const Span<Transform3f> pose = output.Value()->Local();
        const Span<const uint16> bones = context.Required().Evaluate();
        if (settings.startsFromReferencePose) {
            ResetToReferencePose(context.Bones(), bones, pose);
        }

        if (weight_ <= ZeroAnimationBlendWeight || !IsIkRigEnabled()) {
            return Result<void>::Success();
        }

        SetGoals(context);
        if (weight_ >= 1.0f - ZeroAnimationBlendWeight) {
            (void)Solve(context, pose);
            return Result<void>::Success();
        }

        auto work = context.WorkPose();
        if (!work) {
            return Result<void>::Failure(work.Error());
        }

        const Span<Transform3f> solved = work.Value();
        for (const uint16 bone : bones) {
            solved[bone] = pose[bone];
        }

        if (Solve(context, solved)) {
            BlendTwoPoses(pose, solved, 1.0f - weight_, bones, pose);
        }

        return Result<void>::Success();
    }

private:
    // 뒤에 주는 것이 이름이 같은 앞의 것을 통째로 바꾼다.
    void SetGoals(AnimationEvaluateContext& context) noexcept {
        runner_.ClearGoals();
        AddGoals(context, pinGoals_.View());
        const IkGoalInput* const given = context.Options().inputs.Find<IkGoalInput>();
        if (given != nullptr) {
            AddGoals(context, given->goals);
        }
    }

    void AddGoals(AnimationEvaluateContext& context, Span<const IkGoal> goals) noexcept {
        for (const IkGoal& goal : goals) {
            const auto set = runner_.SetGoal(goal);
            // rig에 없는 이름은 연결할 때 알렸거나(핀) 다른 rig의 목표다(컴포넌트).
            if (!set && set.Error() == ErrorCode::InvalidArgument) {
                context.ReportInvalid();
            }

            if (runner_.IsSourceBoneMissing(goal.name) && !context.Options().isQuery) {
                WarnMissingSource(context, goal);
            }
        }
    }

    // 이름마다 한 번 알린다. 기억할 메모리가 없으면 다시 알린다.
    void WarnMissingSource(const AnimationEvaluateContext& context, const IkGoal& goal) noexcept {
        for (const Name known : missingSources_) {
            if (known == goal.sourceBone) {
                return;
            }
        }

        (void)missingSources_.TryPushBack(goal.sourceBone);
        NamePool& names = context.Binding().Data().program->Names();
        const auto bone = names.Acquire(goal.sourceBone);
        const auto name = names.Acquire(goal.name);
        Log::Warning(LogIkRigAnimation,
                     "IK goal {Goal} stays on its bone: the source bone {Bone} is not in the mesh",
                     name ? name.Value().View() : StringView("?"),
                     bone ? bone.Value().View() : StringView("?"));
    }

    // 자세가 바뀌었는지다.
    bool Solve(AnimationEvaluateContext& context, Span<Transform3f> pose) noexcept {
        IkRigSolveInput input;
        input.componentToWorld = context.Options().componentToWorld.ToTransform3d();
        input.updatesMemory = !context.Options().isQuery;
        const IkRigSolveResult result = runner_.Solve(input, pose, context.Required().Evaluate());
        if (result.rejectedSolver != IkRigSolveResult::NoSolver) {
            context.ReportInvalid();
        }

        const IkGoalInput* const given = context.Options().inputs.Find<IkGoalInput>();
        if (given != nullptr && given->recorder != nullptr && !context.Options().isQuery) {
            Record(input.componentToWorld, *given->recorder);
        }

        return result.isChanged;
    }

    // 푼 목표를 디버그 표시에 남긴다. 어느 목표를 그릴지는 받는 쪽이 고른다.
    void Record(const Transform3d& componentToWorld,
                detail::IkGoalRecorder& recorder) const noexcept {
        recorder.Begin(this);
        const Span<const IkGoalBone> bones = runner_.Binding()->GoalBones();
        const Span<const IkResolvedGoal> goals = runner_.ResolvedGoals();
        const IkPose& solved = runner_.SolvedPose();
        for (usize index = 0; index < bones.Size(); ++index) {
            const IkGoalBone& bone = bones[index];
            if (!solved.IsEvaluated(bone.bone)) {
                continue;
            }

            const IkResolvedGoal& goal = goals[index];
            detail::IkGoalRecord record;
            record.goal = bone.goal;
            record.targetPosition = componentToWorld.TransformPoint(goal.targetPosition);
            record.targetRotation = componentToWorld.rotation * goal.targetRotation;
            record.position = componentToWorld.TransformPoint(goal.position);
            record.rotation = componentToWorld.rotation * goal.rotation;
            record.bonePosition =
                componentToWorld.TransformPoint(solved.Component(bone.bone).translation);
            record.isEnabled = goal.isEnabled && !runner_.IsSourceBoneMissing(bone.goal);
            recorder.Add(record);
        }
    }

    IkRigRunner runner_;
    // 마지막 갱신에서 읽은 핀의 값이다. 순서는 Settings::goals와 같다.
    Array<IkGoal> pinGoals_;
    // 메시에 없다고 알린 sourceBone이다.
    Array<Name> missingSources_;
    animation_nodes::NodeWeight weightInput_;
    float weight_ = 0.0f;
};

// 노드 타입은 constexpr이라 다른 DLL의 함수 주소를 담을 수 없다. 그래서 이 모듈의 함수로 부른다.
Result<void> CollectIkRigReferences(nodegraph::NodePropertyReader& properties,
                                    AnimationReferenceSink& references) noexcept {
    return animation_nodes::CollectWeightReference(properties, references);
}

constexpr AnimationNodeType MakeType() noexcept {
    using namespace animation_nodes;
    AnimationNodeType type = WithReferences(
        WithDescribedPins(
            WithSettings<IkRigNodeSettings, &ReadIkRigNodeSettings>(
                PoseNode<Node>(IkRigNodeKey, "IK Rig", "Poses|IK", OutputPins,
                               AnimationPoseRule::Pose, "Moves bones to the goals of an IK rig."),
                &GeneratedType<AnimationIkRigProperties>::Schema),
            &DescribeIkRigPins),
        &CollectIkRigReferences);
    type.assetFields = AssetFields;
    type.usesInputs = true;
    type.needsEveryBone = true;
    return type;
}

constexpr AnimationNodeType IkRigType = MakeType();

} // namespace ik_rig_node

const AnimationNodeType& IkRigAnimationNodeType() noexcept {
    return ik_rig_node::IkRigType;
}

} // namespace rocks
