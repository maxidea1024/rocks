#include "PoseRetargetAnimationLog.h"
#include "PoseRetargetAnimationSettings.h"
#include "PoseRetargetNodeSettings.h"
#include "RetargetMeshBindings.h"

#include <AnimationGraph/AnimationBindContext.h>
#include <AnimationGraph/AnimationEvaluateContext.h>
#include <AnimationGraph/AnimationUpdateContext.h>
#include <AnimationGraph/AnimationValueSlot.h>
#include <AnimationGraph/Nodes/AnimationPoseNodeTable.h>
#include <AnimationRuntime/CurveSet.h>
#include <AnimationRuntime/Pose.h>
#include <AnimationRuntime/PoseSkeleton.h>
#include <AnimationRuntime/RequiredBones.h>
#include <Core/Containers/Array.h>
#include <Core/Math/Rotator.h>
#include <Core/Math/Vector3.h>
#include <Core/Move.h>
#include <IkRigAnimation/SkeletonHierarchy.h>
#include <Meta/GeneratedType.h>
#include <PoseRetarget/PoseRetarget.generated.h>
#include <PoseRetarget/PoseRetarget.h>
#include <PoseRetarget/RetargetBindIssue.h>
#include <PoseRetarget/RetargetBinding.h>
#include <PoseRetarget/RetargetCurve.h>
#include <PoseRetarget/RetargetCurveOutput.h>
#include <PoseRetarget/RetargetGameValue.h>
#include <PoseRetarget/RetargetInput.h>
#include <PoseRetarget/RetargetResult.h>
#include <PoseRetarget/RetargetRunner.h>
#include <PoseRetargetAnimation/AnimationPoseRetargetProperties.generated.h>
#include <PoseRetargetAnimation/AnimationPoseRetargetProperties.h>
#include <PoseRetargetAnimation/PoseRetargetAnimationModule.h>
#include <PoseRetargetAnimation/PoseRetargetNodeAsset.h>
#include <PoseRetargetAnimation/PoseRetargetNodeKeys.h>
#include <WorldIntegration/Components/ParentMeshPoseInput.h>

// Pose Retarget 노드다(Docs/Design/PoseRetarget 5.3절, UE FAnimNode_RetargetPoseFromMesh). 계산은
// RetargetRunner가 한다.
namespace rocks {

namespace pose_retarget_node {

constexpr AnimationNodePin OutputPins[] = {
    AnimationOutputPin("Pose", AnimationPinType::Pose),
};

constexpr AnimationNodeAssetField AssetFields[] = {
    {"retarget", &GeneratedType<PoseRetarget>::Id, &ReadPoseRetargetNodeAsset},
};

// 같은 그래프와 메시를 쓰는 캐릭터가 함께 쓰는 연결이다.
class Shared {
public:
    explicit Shared(Allocator& allocator) noexcept
        : allocator_(allocator), usesValue_(allocator), bindings_(allocator) {
    }

    // 메시에 없는 본과 쉬는 step은 경고로 남기고 연결을 이어 간다.
    Result<void> Bind(AnimationBindContext& context,
                      const PoseRetargetNodeSettings& settings) noexcept {
        const auto* const asset = context.NodeAsset<PoseRetargetNodeAsset>(settings.retarget);
        if (asset == nullptr) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        retarget_ = asset->Retarget();
        if (auto matched = MatchValues(context, settings, *asset); !matched) {
            return matched;
        }

        return settings.TakesInputPose() ? BindToItself(context) : Result<void>::Success();
    }

    const RetargetTemplate& Retarget() const noexcept {
        return *retarget_;
    }

    // 입력 자세를 옮길 때의 연결이다. 원본과 대상이 같은 메시다.
    const SharedPtr<const RetargetBinding>& OwnBinding() const noexcept {
        return ownBinding_;
    }

    // 설정의 index번째 게임 값을 에셋이 받는지다.
    bool UsesValue(usize index) const noexcept {
        return usesValue_[index];
    }

    // source의 자세를 bones로 옮기는 연결이다. 처음 만난 메시면 만든다.
    Result<SharedPtr<const RetargetBinding>>
    FindBinding(const SharedPtr<const SkinnedMeshShared>& source,
                const PoseSkeleton& bones) const noexcept {
        return bindings_.Find(retarget_, source, bones);
    }

private:
    Result<void> MatchValues(AnimationBindContext& context,
                             const PoseRetargetNodeSettings& settings,
                             const PoseRetargetNodeAsset& asset) noexcept {
        if (auto sized = usesValue_.TryResize(settings.values.Size()); !sized) {
            return sized;
        }

        for (usize index = 0; index < settings.values.Size(); ++index) {
            const RetargetValuePinSettings& pin = settings.values[index];
            const char* problem = "the retarget has no game value of this name";
            for (const PoseRetargetNodeAsset::GameValue& value : asset.GameValues()) {
                if (value.name == pin.name) {
                    problem = value.kind == pin.kind
                                  ? nullptr
                                  : "the game value has another kind in the retarget";
                    break;
                }
            }

            usesValue_[index] = problem == nullptr;
            if (problem == nullptr) {
                continue;
            }

            if (auto warned = context.WarnProblem(problem, pin.name); !warned) {
                return warned;
            }
        }

        return Result<void>::Success();
    }

    Result<void> BindToItself(AnimationBindContext& context) noexcept {
        SkeletonHierarchy bones(allocator_);
        if (auto filled = bones.Fill(context.Bones()); !filled) {
            return filled;
        }

        auto bound = BindRetarget(
            retarget_, {.source = bones.Input(), .target = bones.Input(), .siblings = {}},
            allocator_);
        if (!bound) {
            return Result<void>::Failure(bound.Error());
        }

        ownBinding_ = Move(bound.Value());
        for (const RetargetBindIssue& issue : ownBinding_->Issues()) {
            const uint32 item = issue.step == RetargetBindIssue::NoStep
                                    ? AnimationGraphWarning::NoItem
                                    : issue.step;
            auto warned =
                context.WarnProblem(DescribeRetargetBindIssue(issue.kind), issue.name, item);
            if (!warned) {
                return warned;
            }
        }

        return Result<void>::Success();
    }

    Allocator& allocator_;
    SharedPtr<const RetargetTemplate> retarget_;
    SharedPtr<const RetargetBinding> ownBinding_;
    Array<bool> usesValue_;
    // 평가하는 스레드들이 함께 채운다. 안에서 잠근다.
    mutable RetargetMeshBindings bindings_;
};

RetargetGameValue ReadValuePin(const AnimationUpdateContext& context,
                               const RetargetValuePinSettings& pin, uint32 input) noexcept {
    const AnimationValueSlot value = context.Value(input);
    const Vec3d vector(value.Component(0), value.Component(1), value.Component(2));
    switch (pin.kind) {
    case RetargetGameValueKind::Number:
        break;
    case RetargetGameValueKind::Bool:
        return RetargetGameValue::Bool(pin.name, value.AsBool());
    case RetargetGameValueKind::Vector:
        return RetargetGameValue::Vector(pin.name, vector);
    case RetargetGameValueKind::Rotation:
        // X가 roll, Y가 pitch, Z가 yaw다(UE FRotator::MakeFromEuler).
        return RetargetGameValue::Rotation(
            pin.name, Rotator<double>(vector.y, vector.z, vector.x).ToQuaternion());
    }

    return RetargetGameValue::Number(pin.name, value.AsFloat());
}

// 원본의 자세다. component가 비어 있으면 옮길 것이 없다.
struct SourcePose {
    Span<const Transform3f> component;
    Span<const uint16> evaluated;
    const CurveSet* curves = nullptr;
};

// 캐릭터 하나의 리타깃이다.
class Node {
public:
    using Settings = PoseRetargetNodeSettings;
    using Shared = pose_retarget_node::Shared;

    explicit Node(Allocator& allocator) noexcept
        : runner_(allocator), inputComponent_(allocator), values_(allocator), curves_(allocator),
          outputCurves_(allocator) {
    }

    Result<void> Create(const AnimationGraphBinding&, const Settings& settings,
                        const Shared& shared) noexcept {
        if (auto reserved = values_.TryReserve(settings.values.Size()); !reserved) {
            return reserved;
        }

        if (!settings.TakesInputPose()) {
            return Result<void>::Success();
        }

        const uint32 bones = shared.OwnBinding()->Target().Hierarchy().BoneCount();
        if (auto sized = inputComponent_.TryResize(bones); !sized) {
            return sized;
        }

        return runner_.Bind(shared.OwnBinding());
    }

    void Reset() noexcept {
        ForgetMotion();
        pendingSeconds_ = 0.0;
        values_.Clear();
    }

    Result<void> Update(AnimationUpdateContext& context, const Settings& settings,
                        const Shared& shared) noexcept {
        if (settings.TakesInputPose()) {
            context.UpdatePose(0, 1.0f);
        }

        // 쓰이지 않는 동안 기억한 발의 자리는 지금 자세와 이어지지 않는다.
        if (context.IsRestarted()) {
            ForgetMotion();
            pendingSeconds_ = 0.0;
        }

        pendingSeconds_ += context.DeltaSeconds();
        lod_ = context.Lod();
        uint32 input = 0;
        isGrounded_ = !settings.groundedPin || context.Value(input++).AsBool();
        values_.Clear();
        for (usize index = 0; index < settings.values.Size(); ++index, ++input) {
            if (shared.UsesValue(index)) {
                // Create에서 자리를 잡았다.
                (void)values_.TryPushBack(ReadValuePin(context, settings.values[index], input));
            }
        }

        return Result<void>::Success();
    }

    Result<void> Evaluate(AnimationEvaluateContext& context, const Settings& settings,
                          const Shared& shared) noexcept {
        auto output = settings.TakesInputPose() ? context.TakeInput(0) : context.NewOutput();
        if (!output) {
            return Result<void>::Failure(output.Error());
        }

        AnimationPoseBuffer& result = *output.Value();
        const Span<const uint16> bones = context.Required().Evaluate();
        SourcePose source;
        if (IsRunning(settings)) {
            source = settings.TakesInputPose() ? InputSource(context, result)
                                               : MeshSource(context, settings, shared);
        }

        if (source.component.IsEmpty()) {
            if (!settings.TakesInputPose()) {
                ResetToReferencePose(context.Bones(), bones, result.Local());
            }

            // 다시 옮길 때 그동안 움직인 만큼 발이 끌려가지 않게 한다.
            if (!context.Options().isQuery) {
                ForgetMotion();
            }

            return Result<void>::Success();
        }

        if (auto copied = CopyCurves(source); !copied) {
            return copied;
        }

        Run(context, settings, source, result.Local());
        return context.Options().evaluatesCurves ? WriteCurves(shared, result.Curves())
                                                 : Result<void>::Success();
    }

private:
    enum class Problem : uint8 {
        None,
        NoParentMesh,
        NoGivenMesh,
        NotConnected,
    };

    static const char* Describe(Problem problem) noexcept {
        switch (problem) {
        case Problem::None:
            break;
        case Problem::NoParentMesh:
            return "the mesh is not attached to a skeletal mesh";
        case Problem::NoGivenMesh:
            return "no component gave the source mesh";
        case Problem::NotConnected:
            return "the retarget does not fit the source mesh";
        }

        return "";
    }

    bool IsRunning(const Settings& settings) const noexcept {
        return IsPoseRetargetEnabled() && !IsPastLod(settings.maxLod);
    }

    bool IsPastLod(int32 limit) const noexcept {
        return limit != animation_nodes::EveryLod && lod_ > limit;
    }

    void ForgetMotion() noexcept {
        runner_.Forget();
        hasPreviousMesh_ = false;
    }

    // 까닭이 바뀔 때만 알린다. 질의는 화면의 것과 같은 까닭이라 알리지 않는다.
    void Report(const AnimationEvaluateContext& context, const Shared& shared,
                Problem problem) noexcept {
        if (context.Options().isQuery || problem == reported_) {
            return;
        }

        reported_ = problem;
        if (problem != Problem::None) {
            Log::Warning(LogPoseRetargetAnimation,
                         "The pose retarget node with {Retarget} shows the reference pose: "
                         "{Problem}",
                         shared.Retarget().name.View(), Describe(problem));
        }
    }

    SourcePose InputSource(const AnimationEvaluateContext& context,
                           const AnimationPoseBuffer& input) noexcept {
        const Span<const uint16> bones = context.Required().Evaluate();
        FillComponentSpace(context.Bones(), input.Local(), bones, inputComponent_.View());
        return {.component = inputComponent_.View(), .evaluated = bones, .curves = &input.Curves()};
    }

    SourcePose MeshSource(const AnimationEvaluateContext& context, const Settings& settings,
                          const Shared& shared) noexcept {
        if (settings.sourceMode == RetargetSourceMode::GivenMesh) {
            Report(context, shared, Problem::NoGivenMesh);
            return {};
        }

        const auto* const parent = context.Options().inputs.Find<ParentMeshPoseInput>();
        if (parent == nullptr) {
            Report(context, shared, Problem::NoParentMesh);
            return {};
        }

        // 메시를 읽는 중인 것은 잘못이 아니다.
        const SkeletalMeshPoseView& pose = parent->pose;
        if (!pose.IsReady() || pose.component.IsEmpty()) {
            return {};
        }

        if (!Connect(context, shared, pose.mesh)) {
            Report(context, shared, Problem::NotConnected);
            return {};
        }

        Report(context, shared, Problem::None);
        return {.component = pose.component, .evaluated = pose.evaluated, .curves = pose.curves};
    }

    // 원본의 메시가 바뀔 때만 다시 연결한다. 실패한 메시는 다시 시도하지 않는다.
    bool Connect(const AnimationEvaluateContext& context, const Shared& shared,
                 const SharedPtr<const SkinnedMeshShared>& mesh) noexcept {
        if (mesh.Get() == sourceMesh_.Get()) {
            return isConnected_;
        }

        auto binding = shared.FindBinding(mesh, context.Bones());
        isConnected_ = binding && runner_.Bind(binding.Value());
        sourceMesh_ = mesh;
        hasPreviousMesh_ = false;
        return isConnected_;
    }

    Result<void> CopyCurves(const SourcePose& source) noexcept {
        curves_.Clear();
        if (source.curves == nullptr) {
            return Result<void>::Success();
        }

        for (const CurveValue& curve : source.curves->Values()) {
            auto added = curves_.TryPushBack(RetargetCurve{curve.name, curve.value});
            if (!added) {
                return added;
            }
        }

        return Result<void>::Success();
    }

    void Run(AnimationEvaluateContext& context, const Settings& settings, const SourcePose& source,
             Span<Transform3f> pose) noexcept {
        RetargetInput input;
        input.source = source.component;
        input.sourceEvaluated = source.evaluated;
        input.curves = curves_.View();
        input.gameValues = values_.View();
        input.lod = lod_ > 0 ? static_cast<uint32>(lod_) : 0;
        input.isIkEnabled = !IsPastLod(settings.ikMaxLod);
        // 물어보기만 하면 시간이 흐르지 않아 기억이 바뀌지 않는다.
        if (!context.Options().isQuery) {
            input.deltaSeconds = pendingSeconds_;
            input.componentMotion = TakeMotion(context.Options());
        }

        const RetargetResult result = runner_.Run(input, pose, context.Required().Evaluate());
        if (result.rejectedStep != RetargetResult::None ||
            result.invalidSourceBone != RetargetResult::None || result.hasInvalidMotion) {
            context.ReportInvalid();
        }
    }

    // 앞 평가부터 메시가 움직인 만큼이다. 시간이 흐르지 않은 평가의 것은 다음으로 미룬다.
    Transform3d TakeMotion(const AnimationGraphEvaluation& options) noexcept {
        if (!(pendingSeconds_ > 0.0)) {
            return Transform3d::Identity();
        }

        pendingSeconds_ = 0.0;
        const Transform3d mesh = options.componentToWorld.ToTransform3d();
        const bool continues = hasPreviousMesh_;
        const Transform3d previous = previousMesh_;
        previousMesh_ = mesh;
        hasPreviousMesh_ = true;
        if (!continues) {
            return Transform3d::Identity();
        }

        const double moved = (mesh.translation - previous.translation).Length();
        if (options.teleportDistance > 0.0f &&
            moved > static_cast<double>(options.teleportDistance)) {
            runner_.Forget();
            return Transform3d::Identity();
        }

        // 공중에는 발을 붙일 땅이 없다.
        return isGrounded_ ? previous.RelativeToDiscardShear(mesh) : Transform3d::Identity();
    }

    // 에셋이 넘기라는 원본의 커브를 결과에 더한다. 입력 자세의 커브는 남는다.
    Result<void> WriteCurves(const Shared& shared, CurveSet& out) noexcept {
        auto mapped = MapRetargetCurves(shared.Retarget().curves, curves_.View(), outputCurves_);
        if (!mapped) {
            return mapped;
        }

        for (const RetargetCurve& curve : outputCurves_) {
            if (auto set = out.TrySet(curve.name, curve.value); !set) {
                return set;
            }
        }

        return Result<void>::Success();
    }

    RetargetRunner runner_;
    // 마지막으로 연결한 원본의 메시다. 붙들어 두므로 주소로 비교한다. 입력 자세를 옮길 때는 비어
    // 있다.
    SharedPtr<const SkinnedMeshShared> sourceMesh_;
    // 입력 자세의 component 변환이다.
    Array<Transform3f> inputComponent_;
    // 마지막 갱신에서 읽은 핀의 값이다.
    Array<RetargetGameValue> values_;
    Array<RetargetCurve> curves_;
    Array<RetargetCurve> outputCurves_;
    Transform3d previousMesh_ = Transform3d::Identity();
    // 마지막 평가 뒤에 갱신한 시간이다.
    double pendingSeconds_ = 0.0;
    int32 lod_ = 0;
    Problem reported_ = Problem::None;
    bool isConnected_ = false;
    bool hasPreviousMesh_ = false;
    bool isGrounded_ = true;
};

constexpr AnimationNodeType MakeType() noexcept {
    using namespace animation_nodes;
    AnimationNodeType type = WithDescribedPins(
        WithSettings<PoseRetargetNodeSettings, &ReadPoseRetargetNodeSettings>(
            PoseNode<Node>(PoseRetargetNodeKey, "Pose Retarget", "Poses|IK", OutputPins,
                           AnimationPoseRule::Pose,
                           "Moves the pose of another skeletal mesh to this one."),
            &GeneratedType<AnimationPoseRetargetProperties>::Schema),
        &DescribePoseRetargetPins);
    type.assetFields = AssetFields;
    type.usesInputs = true;
    type.needsEveryBone = true;
    return type;
}

constexpr AnimationNodeType PoseRetargetType = MakeType();

} // namespace pose_retarget_node

const AnimationNodeType& PoseRetargetAnimationNodeType() noexcept {
    return pose_retarget_node::PoseRetargetType;
}

} // namespace rocks
