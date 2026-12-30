#include "PoseRetargetAnimationLog.h"
#include "PoseRetargetAnimationSettings.h"
#include "PoseRetargetDebugView.h"
#include "PoseRetargetNodeSettings.h"
#include "RetargetMeshBindings.h"

#include <AnimationGraph/AnimationBindContext.h>
#include <AnimationGraph/AnimationEvaluateContext.h>
#include <AnimationGraph/AnimationGraphBinding.h>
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
#include <Core/Text/NamePool.h>
#include <IkRigAnimation/SkeletonHierarchy.h>
#include <Meta/GeneratedType.h>
#include <Object/ObjectHandle.h>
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
#include <PoseRetargetAnimation/PoseRetargetInput.h>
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

// 평가에 쓰는 에셋의 사본이다. 노드의 것이거나 컴포넌트가 준 것이다.
struct RetargetChoice {
    const SharedPtr<const RetargetTemplate>& made;
    // 사본을 만든 에셋이다.
    ObjectHandle asset;
};

// 같은 그래프와 메시를 쓰는 캐릭터가 함께 쓰는 연결이다.
class Shared {
public:
    explicit Shared(Allocator& allocator) noexcept : allocator_(allocator), bindings_(allocator) {
    }

    // 메시에 없는 본과 쉬는 step은 경고로 남기고 연결을 이어 간다.
    Result<void> Bind(AnimationBindContext& context,
                      const PoseRetargetNodeSettings& settings) noexcept {
        const auto* const asset = context.NodeAsset<PoseRetargetNodeAsset>(settings.retarget);
        if (asset == nullptr) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        retarget_ = asset->Retarget();
        asset_ = asset->Source();
        if (auto checked = CheckValues(context, settings, *asset); !checked) {
            return checked;
        }

        return settings.TakesInputPose() ? BindToItself(context) : Result<void>::Success();
    }

    // 컴포넌트가 준 것이 있으면 그것이고, 없으면 노드의 것이다.
    RetargetChoice Choose(const PoseRetargetInput* given) const noexcept {
        return given != nullptr && given->retarget
                   ? RetargetChoice{given->retarget, given->retargetAsset}
                   : RetargetChoice{retarget_, asset_};
    }

    // 입력 자세를 옮길 때의 연결이다. 원본과 대상이 같은 메시다.
    const SharedPtr<const RetargetBinding>& OwnBinding() const noexcept {
        return ownBinding_;
    }

    // source의 자세를 bones로 옮기는 연결이다. source가 비어 있으면 bones의 자세를 고친다. 처음
    // 만난 짝이면 만든다.
    Result<SharedPtr<const RetargetBinding>>
    FindBinding(const SharedPtr<const RetargetTemplate>& retarget,
                const SharedPtr<const SkinnedMeshShared>& source, const PoseSkeleton& bones,
                NamePool& names) const noexcept {
        if (!source && ownBinding_ && retarget.Get() == retarget_.Get()) {
            return Result<SharedPtr<const RetargetBinding>>::Success(ownBinding_);
        }

        return bindings_.Find(retarget, source, bones, names);
    }

private:
    // 에셋이 받지 않는 핀을 알린다. 그 값은 러너가 쓰지 않는다. 컴포넌트가 다른 에셋을 주면 쓰일 수
    // 있으므로 핀은 그대로 읽는다.
    Result<void> CheckValues(AnimationBindContext& context,
                             const PoseRetargetNodeSettings& settings,
                             const PoseRetargetNodeAsset& asset) noexcept {
        for (const RetargetValuePinSettings& pin : settings.values) {
            const char* problem = "the retarget has no game value of this name";
            for (const PoseRetargetNodeAsset::GameValue& value : asset.GameValues()) {
                if (value.name == pin.name) {
                    problem = value.kind == pin.kind
                                  ? nullptr
                                  : "the game value has another kind in the retarget";
                    break;
                }
            }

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
    ObjectHandle asset_;
    SharedPtr<const RetargetBinding> ownBinding_;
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

// 옮기지 않는 까닭이다. 경고와 디버그 표시에 쓴다.
constexpr const char* NotEvaluatedYet = "it has not been evaluated";
constexpr const char* TurnedOff = "animation.pose_retarget.enabled is off";
constexpr const char* PastLodLimit = "the mesh is past the LOD limit of the node";
constexpr const char* NoSourceMesh = "no component gives it a source mesh";
constexpr const char* NoParentMesh = "the mesh is not attached to a skeletal mesh";
constexpr const char* SourceNotLoaded = "the source mesh is not loaded";
constexpr const char* NotConnected = "it could not be connected to the source mesh";

// 원본의 자세다.
struct SourcePose {
    Span<const Transform3f> component;
    Span<const uint16> evaluated;
    const CurveSet* curves = nullptr;
    // 옮길 것이 없는 까닭이다. 그때 나머지는 비어 있다.
    const char* restReason = nullptr;
};

SourcePose Resting(const char* reason) noexcept {
    SourcePose source;
    source.restReason = reason;
    return source;
}

// 캐릭터 하나의 리타깃이다.
class Node {
public:
    using Settings = PoseRetargetNodeSettings;
    using Shared = pose_retarget_node::Shared;

    explicit Node(Allocator& allocator) noexcept
        : runner_(allocator), inputComponent_(allocator), pinValues_(allocator), values_(allocator),
          curves_(allocator), outputCurves_(allocator) {
    }

    Result<void> Create(const AnimationGraphBinding&, const Settings& settings,
                        const Shared& shared) noexcept {
        if (auto reserved = pinValues_.TryReserve(settings.values.Size()); !reserved) {
            return reserved;
        }

        if (!settings.TakesInputPose()) {
            return Result<void>::Success();
        }

        const uint32 bones = shared.OwnBinding()->Target().Hierarchy().BoneCount();
        if (auto sized = inputComponent_.TryResize(bones); !sized) {
            return sized;
        }

        const RetargetChoice own = shared.Choose(nullptr);
        retarget_ = own.made;
        asset_ = own.asset;
        auto bound = runner_.Bind(shared.OwnBinding());
        isConnected_ = bound.IsOk();
        return bound;
    }

    void Reset() noexcept {
        ForgetMotion();
        pendingSeconds_ = 0.0;
        pinValues_.Clear();
    }

    Result<void> Update(AnimationUpdateContext& context, const Settings& settings,
                        const Shared&) noexcept {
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
        pinValues_.Clear();
        for (const RetargetValuePinSettings& pin : settings.values) {
            // Create에서 자리를 잡았다.
            (void)pinValues_.TryPushBack(ReadValuePin(context, pin, input++));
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
        const auto* const given = context.Options().inputs.Find<PoseRetargetInput>();
        const RetargetChoice retarget = shared.Choose(given);
        const SourcePose source = FindSource(context, settings, shared, retarget, given, result);
        if (!context.Options().isQuery) {
            Remember(retarget, source.restReason);
        }

        if (source.restReason != nullptr) {
            if (!settings.TakesInputPose()) {
                ResetToReferencePose(context.Bones(), bones, result.Local());
            }

            // 다시 옮길 때 그동안 움직인 만큼 발이 끌려가지 않게 한다.
            if (!context.Options().isQuery) {
                ForgetMotion();
                pendingSeconds_ = 0.0;
            }

            return Result<void>::Success();
        }

        if (auto copied = CopyCurves(source); !copied) {
            return copied;
        }

        const auto values = CollectValues(given);
        if (!values) {
            return Result<void>::Failure(values.Error());
        }

        Run(context, settings, source, values.Value(), given, result.Local());
        return context.Options().evaluatesCurves ? WriteCurves(result.Channels().curves)
                                                 : Result<void>::Success();
    }

    PoseRetargetDebugView Describe() const noexcept {
        return {.retarget = shown_.Get(), .runner = &runner_, .restReason = restReason_};
    }

private:
    SourcePose FindSource(const AnimationEvaluateContext& context, const Settings& settings,
                          const Shared& shared, const RetargetChoice& retarget,
                          const PoseRetargetInput* given,
                          const AnimationPoseBuffer& input) noexcept {
        if (!IsPoseRetargetEnabled()) {
            return Resting(TurnedOff);
        }

        if (IsPastLod(settings.maxLod)) {
            return Resting(PastLodLimit);
        }

        return settings.TakesInputPose() ? InputSource(context, shared, retarget, input)
                                         : MeshSource(context, settings, shared, retarget, given);
    }

    // 디버그 표시가 보일 것을 적는다. 다음 평가까지 에셋이 살아 있게 붙든다.
    void Remember(const RetargetChoice& retarget, const char* restReason) noexcept {
        restReason_ = restReason;
        if (shown_.Get() != retarget.made.Get()) {
            shown_ = retarget.made;
        }
    }

    bool IsPastLod(int32 limit) const noexcept {
        return limit != animation_nodes::EveryLod && lod_ > limit;
    }

    void ForgetMotion() noexcept {
        runner_.Forget();
        hasPrevious_ = false;
    }

    // 노드마다 한 번 알린다. 그래프를 시작하며 평가할 때는 아직 붙이거나 정하기 전일 수 있으므로,
    // 시간이 흐른 뒤에 본다. 원본은 노드의 설정이 정하므로 까닭은 하나뿐이다.
    void ReportNoSource(const AnimationEvaluateContext& context, const RetargetChoice& retarget,
                        const char* reason) noexcept {
        if (context.Options().isQuery || reportedNoSource_ || !(pendingSeconds_ > 0.0)) {
            return;
        }

        reportedNoSource_ = true;
        Log::Warning(LogPoseRetargetAnimation,
                     "The pose retarget node with {Retarget} does not run: {Problem}",
                     retarget.made->name.View(), reason);
    }

    SourcePose InputSource(const AnimationEvaluateContext& context, const Shared& shared,
                           const RetargetChoice& retarget,
                           const AnimationPoseBuffer& input) noexcept {
        if (!Connect(context, shared, retarget, {})) {
            return Resting(NotConnected);
        }

        const Span<const uint16> bones = context.Required().Evaluate();
        FillComponentSpace(context.Bones(), input.Local(), bones, inputComponent_.View());
        return {.component = inputComponent_.View(),
                .evaluated = bones,
                .curves = &input.Channels().curves};
    }

    SourcePose MeshSource(const AnimationEvaluateContext& context, const Settings& settings,
                          const Shared& shared, const RetargetChoice& retarget,
                          const PoseRetargetInput* given) noexcept {
        const bool takesGiven = settings.sourceMode == RetargetSourceMode::GivenMesh;
        const SkeletalMeshPoseView* pose = nullptr;
        if (takesGiven) {
            pose = given != nullptr && given->hasSource ? &given->source : nullptr;
        } else if (const auto* const parent =
                       context.Options().inputs.Find<ParentMeshPoseInput>()) {
            pose = &parent->pose;
        }

        if (pose == nullptr) {
            const char* const reason = takesGiven ? NoSourceMesh : NoParentMesh;
            ReportNoSource(context, retarget, reason);
            return Resting(reason);
        }

        // 메시를 읽는 중인 것은 잘못이 아니다.
        if (!pose->IsReady() || pose->component.IsEmpty()) {
            return Resting(SourceNotLoaded);
        }

        if (!Connect(context, shared, retarget, pose->mesh)) {
            return Resting(NotConnected);
        }

        return {.component = pose->component, .evaluated = pose->evaluated, .curves = pose->curves};
    }

    // 원본의 메시나 에셋이 바뀔 때만 다시 연결한다. mesh가 비어 있으면 자기 자세를 고치는 것이다.
    // 실패한 짝은 다시 시도하지 않는다.
    bool Connect(const AnimationEvaluateContext& context, const Shared& shared,
                 const RetargetChoice& retarget,
                 const SharedPtr<const SkinnedMeshShared>& mesh) noexcept {
        const bool keepsMesh = mesh.Get() == sourceMesh_.Get();
        if (keepsMesh && retarget.made.Get() == retarget_.Get()) {
            return isConnected_;
        }

        // 프로필만 바뀌었으면 고정한 발과 필터를 잇는다.
        const bool continues =
            isConnected_ && keepsMesh && retarget.asset == asset_ && !asset_.IsNull();
        const auto connected = Bind(context, shared, retarget, mesh, continues);
        isConnected_ = connected.IsOk();
        hasPrevious_ = hasPrevious_ && continues;
        sourceMesh_ = mesh;
        retarget_ = retarget.made;
        asset_ = retarget.asset;
        if (!connected) {
            Log::Warning(LogPoseRetargetAnimation,
                         "The pose retarget node with {Retarget} does not run: it could not be "
                         "connected to the source mesh ({Error})",
                         retarget_->name.View(), ErrorCodeName(connected.Error()));
        }

        return isConnected_;
    }

    Result<void> Bind(const AnimationEvaluateContext& context, const Shared& shared,
                      const RetargetChoice& retarget,
                      const SharedPtr<const SkinnedMeshShared>& mesh, bool continues) noexcept {
        NamePool& names = context.Binding().Data().program->Names();
        // 본은 이름으로 짝지으므로 두 메시의 이름이 같은 곳에 있어야 한다.
        if (mesh && mesh->names != nullptr && mesh->names != &names) {
            return Result<void>::Failure(ErrorCode::WrongContext);
        }

        auto binding = shared.FindBinding(retarget.made, mesh, context.Bones(), names);
        if (!binding) {
            return Result<void>::Failure(binding.Error());
        }

        return continues ? runner_.SwitchProfiles(Move(binding.Value()))
                         : runner_.Bind(Move(binding.Value()));
    }

    // 컴포넌트의 값이 앞이다. 이름이 같으면 러너가 앞의 것을 쓴다.
    Result<Span<const RetargetGameValue>> CollectValues(const PoseRetargetInput* given) noexcept {
        using Collected = Result<Span<const RetargetGameValue>>;
        if (given == nullptr || given->gameValues.IsEmpty()) {
            return Collected::Success(pinValues_.View());
        }

        if (pinValues_.IsEmpty()) {
            return Collected::Success(given->gameValues);
        }

        values_.Clear();
        const Span<const RetargetGameValue> lists[] = {given->gameValues, pinValues_.View()};
        for (const Span<const RetargetGameValue>& list : lists) {
            for (const RetargetGameValue& value : list) {
                if (auto added = values_.TryPushBack(value); !added) {
                    return Collected::Failure(added.Error());
                }
            }
        }

        return Collected::Success(values_.View());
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
             Span<const RetargetGameValue> values, const PoseRetargetInput* given,
             Span<Transform3f> pose) noexcept {
        RetargetInput input;
        input.source = source.component;
        input.sourceEvaluated = source.evaluated;
        input.curves = curves_.View();
        input.gameValues = values;
        input.lod = lod_ > 0 ? static_cast<uint32>(lod_) : 0;
        input.isIkEnabled = !IsPastLod(settings.ikMaxLod);
        // 물어보기만 하면 시간이 흐르지 않아 기억이 바뀌지 않는다.
        if (!context.Options().isQuery) {
            input.deltaSeconds = pendingSeconds_;
            input.componentMotion = TakeMotion(context.Options(), given);
        }

        const RetargetResult result = runner_.Run(input, pose, context.Required().Evaluate());
        if (result.rejectedStep != RetargetResult::None ||
            result.invalidSourceBone != RetargetResult::None || result.hasInvalidMotion) {
            context.ReportInvalid();
        }
    }

    // 앞 평가부터 메시가 발판 위에서 움직인 만큼이다. 시간이 흐르지 않은 평가의 것은 다음으로
    // 미룬다.
    Transform3d TakeMotion(const AnimationGraphEvaluation& options,
                           const PoseRetargetInput* given) noexcept {
        if (!(pendingSeconds_ > 0.0)) {
            return Transform3d::Identity();
        }

        pendingSeconds_ = 0.0;
        const Transform3d mesh = options.componentToWorld.ToTransform3d();
        const bool continues = hasPrevious_;
        // 발판을 따라왔다면 앞 평가의 메시가 지금 있을 자리다.
        Transform3d previous = previousMesh_;
        const ObjectHandle ground = given != nullptr ? given->ground : ObjectHandle{};
        const Transform3d groundToWorld =
            ground.IsNull() ? Transform3d::Identity() : given->groundToWorld;
        if (continues && !ground.IsNull() && ground == ground_) {
            previous = CarryWithGround(previous, previousGround_, groundToWorld);
        }

        previousMesh_ = mesh;
        ground_ = ground;
        previousGround_ = groundToWorld;
        hasPrevious_ = true;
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

    // from에 있던 발판이 to로 가면 그 위의 mesh가 가는 자리다. 발판의 크기는 보지 않는다.
    static Transform3d CarryWithGround(const Transform3d& mesh, const Transform3d& from,
                                       const Transform3d& to) noexcept {
        const Quatd turned = to.rotation * from.rotation.Conjugate();
        return Transform3d(
            turned * mesh.rotation,
            turned.RotateVector(mesh.translation - from.translation) + to.translation, mesh.scale);
    }

    // 에셋이 넘기라는 원본의 커브를 결과에 더한다. 입력 자세의 커브는 남는다.
    Result<void> WriteCurves(CurveSet& out) noexcept {
        auto mapped = MapRetargetCurves(retarget_->curves, curves_.View(), outputCurves_);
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
    // 마지막으로 연결한 원본의 메시와 에셋의 사본이다. 붙들어 두므로 주소로 비교한다. 입력 자세를
    // 옮길 때는 메시가 비어 있다.
    SharedPtr<const SkinnedMeshShared> sourceMesh_;
    SharedPtr<const RetargetTemplate> retarget_;
    ObjectHandle asset_;
    // 마지막 평가가 쓰려던 에셋과, 옮기지 않았으면 그 까닭이다(Describe).
    SharedPtr<const RetargetTemplate> shown_;
    const char* restReason_ = NotEvaluatedYet;
    // 입력 자세의 component 변환이다.
    Array<Transform3f> inputComponent_;
    // 마지막 갱신에서 읽은 핀의 값이다.
    Array<RetargetGameValue> pinValues_;
    // 컴포넌트의 값과 핀의 값을 이은 것이다.
    Array<RetargetGameValue> values_;
    Array<RetargetCurve> curves_;
    Array<RetargetCurve> outputCurves_;
    // 앞 평가의 메시와 발판의 자리다.
    Transform3d previousMesh_ = Transform3d::Identity();
    Transform3d previousGround_ = Transform3d::Identity();
    ObjectHandle ground_;
    // 마지막 평가 뒤에 갱신한 시간이다.
    double pendingSeconds_ = 0.0;
    int32 lod_ = 0;
    bool reportedNoSource_ = false;
    bool isConnected_ = false;
    bool hasPrevious_ = false;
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
    type.readsCurves = true;
    return type;
}

constexpr AnimationNodeType PoseRetargetType = MakeType();

} // namespace pose_retarget_node

const AnimationNodeType& PoseRetargetAnimationNodeType() noexcept {
    return pose_retarget_node::PoseRetargetType;
}

} // namespace rocks
