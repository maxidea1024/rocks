#include "ControlRigAnimationSettings.h"
#include "ControlRigAnswer.h"
#include "ControlRigDebugRecorder.h"
#include "ControlRigDebugView.h"
#include "ControlRigNodeSettings.h"
#include "ControlRigNodeShared.h"
#include "ControlRigPlayer.h"

#include <AnimationGraph/AnimationEvaluateContext.h>
#include <AnimationGraph/AnimationGraphBinding.h>
#include <AnimationGraph/AnimationUpdateContext.h>
#include <AnimationGraph/AnimationValueSlot.h>
#include <AnimationGraph/Nodes/AnimationPoseNodeTable.h>
#include <AnimationRuntime/Blend/AnimationBlendWeight.h>
#include <AnimationRuntime/PoseSkeleton.h>
#include <AnimationRuntime/RequiredBones.h>
#include <Base/Compiler.h>
#include <ControlRig/ControlRig.generated.h>
#include <ControlRig/ControlRig.h>
#include <ControlRigAnimation/AnimationControlRigProperties.generated.h>
#include <ControlRigAnimation/AnimationControlRigProperties.h>
#include <ControlRigAnimation/ControlRigAnimationModule.h>
#include <ControlRigAnimation/ControlRigNodeAsset.h>
#include <ControlRigAnimation/ControlRigNodeKeys.h>
#include <Core/Containers/Array.h>
#include <Core/Math/Vector3.h>
#include <Meta/GeneratedType.h>

// Control Rig 노드다(Docs/Design/ControlRig 11.7·11.8절, UE FAnimNode_ControlRig). 실행은
// ControlRigPlayer가 한다. 여기서는 갱신이 모은 것을 평가에 한 번만 주고, 물어보는 평가가 다음
// 결과를 바꾸지 않게 한다.
namespace rocks {

namespace control_rig_node {

constexpr AnimationNodePin OutputPins[] = {
    AnimationOutputPin("Pose", AnimationPinType::Pose),
};

constexpr AnimationNodeAssetField AssetFields[] = {
    {"rig", &GeneratedType<ControlRig>::Id, &ReadControlRigNodeAsset},
};

// 이보다 오래 평가하지 않았으면 그동안의 시간을 한 번에 가지 않고 끊긴 것으로 본다(CTRD31).
constexpr double MaxPendingSeconds = 0.5;

constexpr const char* NoRig = "the control rig cannot be run";
constexpr const char* NotEvaluated = "it has not been evaluated";
constexpr const char* TurnedOff = "animation.control_rig.enabled is off";
constexpr const char* PastLodLimit = "past the LOD limit of the node";
constexpr const char* NoWeight = "its weight is 0";
constexpr const char* BadPlace = "the transform of the component cannot be used";

class Node {
public:
    using Settings = ControlRigNodeSettings;
    using Shared = ControlRigNodeShared;

    explicit Node(Allocator& allocator) noexcept
        : pins_(allocator), player_(allocator), asked_(allocator), answer_(allocator),
          recorder_(allocator) {
    }

    Result<void> Create(const AnimationGraphBinding& binding, const Settings& settings,
                        const Shared& shared) noexcept {
        if (auto checked = animation_nodes::CheckEasing(binding, settings.weight.easing);
            !checked) {
            return checked;
        }

        if (!shared.Rig()) {
            return Result<void>::Success();
        }

        if (auto sized = pins_.TryResize(settings.pinCount); !sized) {
            return sized;
        }

        if (auto created = answer_.Create(shared.Bones()->PoseBoneCount()); !created) {
            return created;
        }

        return player_.Bind(settings, shared);
    }

    // 할당할 수 없으므로 다음 평가가 되돌린다.
    void Reset() noexcept {
        weightInput_.Reset();
        weight_ = 0.0f;
        pending_ = {.isReset = true};
        restReason_ = NotEvaluated;
        hasEvaluated_ = false;
        hasPlace_ = false;
        result_ = {.restReason = NotEvaluated};
        answer_.Forget();
        recorder_.Clear();
    }

    Result<void> Update(AnimationUpdateContext& context, const Settings& settings,
                        const Shared& shared) noexcept {
        context.UpdatePose(0, 1.0f);
        hasEvaluated_ = false;
        answer_.Forget();
        if (context.IsRestarted()) {
            Interrupt();
        }

        restReason_ = FindRest(context, settings, shared);
        if (restReason_ != nullptr) {
            Interrupt();
            return Result<void>::Success();
        }

        AddTime(context.DeltaSeconds());
        pending_.worldSeconds = context.WorldSeconds();
        const uint32 first = settings.FirstInput();
        for (uint32 index = 0; index < pins_.Size(); ++index) {
            pins_[index] = context.Value(first + index);
        }

        return Result<void>::Success();
    }

    Result<void> Evaluate(AnimationEvaluateContext& context, const Settings& settings,
                          const Shared& shared) noexcept {
        auto output = context.TakeInput(0);
        if (!output) {
            return Result<void>::Failure(output.Error());
        }

        // 갱신 한 번에 다시 평가해도 상태가 두 번 나아가지 않는다.
        const bool isReal = !context.Options().isQuery && !hasEvaluated_;
        if (restReason_ != nullptr) {
            if (isReal) {
                result_ = {.restReason = restReason_};
                recorder_.Clear();
            }

            return Result<void>::Success();
        }

        const Transform3d place = context.Options().componentToWorld.ToTransform3d();
        if (!place.IsValid()) {
            context.ReportInvalid();
            if (isReal) {
                result_ = {.restReason = BadPlace};
                recorder_.Clear();
            }

            return Result<void>::Success();
        }

        Span<Transform3f> work;
        if (weight_ < 1.0f - ZeroAnimationBlendWeight) {
            auto taken = context.WorkPose();
            if (!taken) {
                return Result<void>::Failure(taken.Error());
            }

            work = taken.Value();
        }

        AnimationPoseBuffer& result = *output.Value();
        ControlRigRun run{.settings = settings,
                          .shared = shared,
                          .pins = pins_.View(),
                          .pending = pending_,
                          .rigToWorld = place,
                          .bones = context.Required().Evaluate(),
                          .pose = result.Local(),
                          .curves = result.Channels().curves,
                          .attributes = result.Channels().attributes,
                          .attributeModes = context.Options().attributeModes,
                          .evaluatesCurves = context.Options().evaluatesCurves,
                          .weight = weight_,
                          .work = work,
                          .collision = context.Options().collision};
        run.pending.isInterrupted =
            pending_.isInterrupted || IsTeleported(place, context.Options().teleportDistance);
        return isReal ? Play(context, run) : Ask(context, run);
    }

    ControlRigDebugView Describe() const noexcept {
        return {.rig = player_.Rig().IsBound() ? &player_.Rig().Rig() : nullptr,
                .recorder = &recorder_,
                .restReason = result_.restReason,
                .failureCount = result_.failureCount,
                .changedBoneCount = result_.changedBoneCount};
    }

private:
    void Interrupt() noexcept {
        pending_.deltaSeconds = 0.0;
        pending_.isInterrupted = true;
    }

    // 건너뛴 갱신이 없으면 느린 프레임 하나의 시간은 길어도 그대로 준다.
    void AddTime(double seconds) noexcept {
        const bool isSkipped = pending_.deltaSeconds > 0.0;
        pending_.deltaSeconds += seconds;
        if (isSkipped && pending_.deltaSeconds > MaxPendingSeconds) {
            pending_.deltaSeconds = seconds;
            pending_.isInterrupted = true;
        }
    }

    // 이번 갱신에서 rig를 쓰지 않는 까닭이다. 쓰면 nullptr이다.
    const char* FindRest(AnimationUpdateContext& context, const Settings& settings,
                         const Shared& shared) noexcept {
        if (!shared.Rig()) {
            return NoRig;
        }

        if (animation_nodes::IsPastMaxLod(context, settings.maxLod)) {
            return PastLodLimit;
        }

        weight_ = weightInput_.Update(context, settings.weight);
        if (!IsControlRigEnabled()) {
            return TurnedOff;
        }

        return weight_ <= ZeroAnimationBlendWeight ? NoWeight : nullptr;
    }

    bool IsTeleported(const Transform3d& place, float distance) const noexcept {
        return hasPlace_ && distance > 0.0f &&
               (place.translation - place_).Length() > static_cast<double>(distance);
    }

    Result<void> Play(AnimationEvaluateContext& context, ControlRigRun& run) noexcept {
        if (auto kept =
                answer_.KeepInput(run.rigToWorld, run.bones, run.pose, run.curves, run.attributes);
            !kept) {
            return kept;
        }

        recorder_.Clear();
        run.debug = ROCKS_DEBUG_DRAWING != 0 && DrawsControlRigs() ? &recorder_ : nullptr;
        run.reportsProblems = true;
        const auto ran = player_.Run(run);
        hasEvaluated_ = true;
        hasPlace_ = true;
        place_ = run.rigToWorld.translation;
        pending_.deltaSeconds = 0.0;
        pending_.isInterrupted = false;
        player_.Rig().LogNewFailures();
        if (!ran) {
            // 되돌리기는 끝났다. 속성이나 커브를 적다가 멈췄다.
            pending_.isReset = false;
            return Result<void>::Failure(ran.Error());
        }

        result_ = ran.Value();
        pending_.isReset = !result_.isResetDone;
        if (result_.isRejected) {
            context.ReportInvalid();
        }

        answer_.KeepOutput(run.pose, run.curves, run.attributes);
        return Result<void>::Success();
    }

    // 다음 평가의 결과를 바꾸지 않고 답한다.
    Result<void> Ask(AnimationEvaluateContext& context, ControlRigRun& run) noexcept {
        auto given = answer_.Give(run.rigToWorld, run.bones, run.pose, run.curves, run.attributes,
                                  run.evaluatesCurves);
        if (!given) {
            return Result<void>::Failure(given.Error());
        }

        // 옮기지 못하면 입력을 그대로 낸다.
        if (given.Value() || !asked_.CopyFrom(player_)) {
            return Result<void>::Success();
        }

        // 진짜 평가의 rig는 LOD로 빠진 본을 받지 않는다. 그 본은 입력을 그대로 낸다.
        if (!context.Options().shownBones.IsEmpty()) {
            run.bones = context.Options().shownBones;
        }

        const auto ran = asked_.Run(run);
        if (!ran) {
            return Result<void>::Failure(ran.Error());
        }

        if (ran.Value().isRejected) {
            context.ReportInvalid();
        }

        return Result<void>::Success();
    }

    // 마지막 갱신에서 읽은, 가중을 뺀 핀의 값이다.
    Array<AnimationValueSlot> pins_;
    ControlRigPlayer player_;
    // 물어보는 평가를 돌리는 사본이다. 처음 필요할 때 만든다.
    ControlRigPlayer asked_;
    ControlRigAnswer answer_;
    ControlRigDebugRecorder recorder_;
    // 마지막 평가의 결과다. 디버그 표시가 읽는다.
    ControlRigRunResult result_{.restReason = NotEvaluated};
    ControlRigPending pending_;
    animation_nodes::NodeWeight weightInput_;
    float weight_ = 0.0f;
    // 마지막 갱신이 rig를 쓰지 않기로 한 까닭이다.
    const char* restReason_ = NotEvaluated;
    // 마지막으로 평가한 컴포넌트의 자리다.
    Vec3d place_;
    bool hasPlace_ = false;
    // 마지막 갱신 뒤에 평가했다.
    bool hasEvaluated_ = false;
};

// 노드 타입은 constexpr이라 다른 DLL의 함수 주소를 담을 수 없다. 그래서 이 모듈의 함수로 부른다.
Result<void> CollectControlRigReferences(nodegraph::NodePropertyReader& properties,
                                         AnimationReferenceSink& references) noexcept {
    return animation_nodes::CollectWeightReference(properties, references);
}

constexpr AnimationNodeType MakeType() noexcept {
    using namespace animation_nodes;
    AnimationNodeType type = WithReferences(
        WithDescribedPins(
            WithSettings<ControlRigNodeSettings, &ReadControlRigNodeSettings>(
                PoseNode<Node>(ControlRigNodeKey, "Control Rig", "Poses|Control Rig", OutputPins,
                               AnimationPoseRule::Pose,
                               "Runs a control rig on the input pose and gives its bones, "
                               "curves, and animation attributes."),
                &GeneratedType<AnimationControlRigProperties>::Schema),
            &DescribeControlRigPins),
        &CollectControlRigReferences);
    type.assetFields = AssetFields;
    type.needsEveryBone = true;
    type.readsCurves = true;
    return type;
}

constexpr AnimationNodeType ControlRigType = MakeType();

} // namespace control_rig_node

const AnimationNodeType& ControlRigAnimationNodeType() noexcept {
    return control_rig_node::ControlRigType;
}

} // namespace rocks
