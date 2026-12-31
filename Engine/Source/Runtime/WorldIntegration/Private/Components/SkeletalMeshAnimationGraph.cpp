#include <Animation/AnimationClip.generated.h>
#include <Animation/RootMotionMode.h>
#include <AnimationGraph/AnimationGraph.generated.h>
#include <AnimationGraph/AnimationGraphEvaluation.h>
#include <AnimationGraph/AnimationGraphEventStep.h>
#include <AnimationGraph/AnimationGraphProgram.h>
#include <AnimationGraph/AnimationGraphStep.h>
#include <AnimationGraph/AnimationPathTarget.h>
#include <AnimationRuntime/PoseChannels.h>
#include <AnimationRuntime/PoseInertializerFrame.h>
#include <AnimationRuntime/RootMotionAccumulator.h>
#include <Base/Compiler.h>
#include <Core/Assert.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <World/Component.generated.h>
#include <World/Physics/ActorCollisionQuery.h>
#include <World/Primitives/PrimitiveComponent.generated.h>
#include <World/SceneComponent.generated.h>
#include <World/World.h>
#include <WorldIntegration/Components/AnimationMode.generated.h>
#include <WorldIntegration/Components/KinematicBonesUpdateToPhysics.generated.h>
#include <WorldIntegration/Components/MeshComponent.generated.h>
#include <WorldIntegration/Components/PhysicsTransformUpdateMode.generated.h>
#include <WorldIntegration/Components/SkeletalMeshComponent.generated.h>
#include <WorldIntegration/Components/SkeletalMeshComponent.h>
#include <WorldIntegration/Components/SkinCacheUsage.generated.h>
#include <WorldIntegration/Components/SkinnedMeshComponent.generated.h>
#include <WorldIntegration/Components/VisibilityBasedPoseTick.generated.h>

#include "SkeletalMeshAnimationCompositions.h"
#include "SkeletalMeshAnimationInputs.h"
#include "SkeletalMeshAnimationSource.h"
#include "SkeletalMeshGraphPlayback.h"
#include "SkeletalMeshInertialPose.h"
#include "SkeletalMeshPostProcess.h"

// SkeletalMeshComponent의 애니메이션 그래프다(Docs/Design/AnimationGraph 9·15장). 로드는
// SkeletalMeshAnimationGraphLoad.cpp에, 이벤트를 내는 것은 SkeletalMeshClipEvents.cpp에 있다.
//
// 구간 이벤트의 끝을 받은 처리기가 그래프, 모드, 메시를 또 바꿀 수 있다. 그래서 바꾸는 함수는
// 상태를 먼저 다 바꾸고 처리기를 부르며, 돌아온 뒤에는 그때의 상태를 다시 보고 이어 간다.
namespace rocks {

namespace skeletal_mesh_animation_graph {

constexpr LogCategory LogSkeletalMeshAnimationGraph{"WorldIntegration.SkeletalMeshAnimationGraph"};

// 이름이 있고 수가 모두 유한한지다.
bool IsValid(const AnimationGraphParameterValue& value) noexcept {
    return !value.name.IsNone() && math::IsFinite(value.value.x) && math::IsFinite(value.value.y) &&
           math::IsFinite(value.value.z);
}

AnimationGraphParameterValue MakeValue(Name name, AnimationValueType type) noexcept {
    AnimationGraphParameterValue value;
    value.name = name;
    value.type = type;
    return value;
}

} // namespace skeletal_mesh_animation_graph

// --- 그래프 ---

Result<void>
SkeletalMeshComponent::SetAnimationGraph(const SoftObjectRef<AnimationGraph>& graph) noexcept {
    if (auto valid = graph.Validate(); !valid) {
        return valid;
    }

    // 편집이 같은 값을 써 두고 아직 맞추지 않았으면 여기서 함께 끝낸다.
    const bool changesValue = !(animationGraph_ == graph);
    const bool changesGraph = changesValue || graphEditWaits_;
    if (!changesGraph && animationMode_ == rocks::AnimationMode::AnimationGraph) {
        return Result<void>::Success();
    }

    // 쓰기 전에 실패하면 아무것도 바꾸지 않는다. 그래프를 쓴 뒤의 통지 오류는 나머지를 마치고
    // 돌려준다.
    if (auto ready = CheckNotifyAccess(); !ready) {
        return ready;
    }

    auto assigned = Result<void>::Success();
    if (changesValue) {
        assigned = TryStoreOnly(&SkeletalMeshComponent::AssignAnimationGraph, graph);
        if (!(animationGraph_ == graph)) {
            return assigned;
        }
    }

    ChangeFieldNow(EditEffect::Rebuild, &SkeletalMeshComponent::AssignAnimationMode,
                   rocks::AnimationMode::AnimationGraph);
    if (changesGraph) {
        DropAnimationGraph();
    }

    RefreshMainPlayback();
    ShowPoseWithoutGraph();
    return assigned;
}

void SkeletalMeshComponent::DropAnimationGraph() noexcept {
    graphEditWaits_ = false;
    if (graphPlayback_) {
        graphPlayback_->ForgetParameters();
        graphPlayback_->ForgetTransitionRequests();
        graphPlayback_->Layers().Clear();
    }

    if (holdsGraph_) {
        CloseAnimationGraph(true);
    }
}

void SkeletalMeshComponent::ShowPoseWithoutGraph() noexcept {
    // 처리기가 또 바꿨을 수 있으므로 지금 상태를 본다.
    if (IsRegistered() && PlaysAsGraph() && animationGraph_.IsNull()) {
        ShowRemainingPose();
    }
}

bool SkeletalMeshComponent::IsAnimationGraphPlaying() const noexcept {
    return graphPlayback_ && graphPlayback_->IsPlaying();
}

const AnimationGraphShared* SkeletalMeshComponent::LoadedAnimationGraph() const noexcept {
    return graphPlayback_ ? graphPlayback_->Data().Get() : nullptr;
}

Result<void> SkeletalMeshComponent::EnsureGraphPlayback() noexcept {
    if (graphPlayback_) {
        return Result<void>::Success();
    }

    Allocator& allocator = clipLocal_.GetAllocator();
    auto made = UniquePtr<SkeletalMeshGraphPlayback>::TryMake(allocator, allocator);
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    graphPlayback_ = Move(made.Value());
    return Result<void>::Success();
}

// --- 파라미터 ---

Result<void> SkeletalMeshComponent::SetInitialAnimationParameters(
    Span<const AnimationGraphParameterValue> values) noexcept {
    for (usize index = 0; index < values.Size(); ++index) {
        if (!skeletal_mesh_animation_graph::IsValid(values[index])) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        for (usize other = 0; other < index; ++other) {
            if (values[other].name == values[index].name) {
                return Result<void>::Failure(ErrorCode::InvalidArgument);
            }
        }
    }

    Array<AnimationGraphParameterValue> copy(initialParameters_.GetAllocator());
    if (auto copied = copy.TryAppend(values); !copied) {
        return copied;
    }

    auto assigned = TryStoreOnly(&SkeletalMeshComponent::AssignInitialParameters, copy);
    if (graphPlayback_) {
        graphPlayback_->OnInitialParametersChanged();
    }

    if (postProcess_) {
        postProcess_->playback.OnInitialParametersChanged();
    }

    return assigned;
}

Result<void>
SkeletalMeshComponent::SetParameterValue(const AnimationGraphParameterValue& value) noexcept {
    if (!skeletal_mesh_animation_graph::IsValid(value)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 그래프가 바로 선언한 이름은 경로가 아니다. 프레임마다 글자를 읽지 않게 먼저 본다.
    const bool isDeclared = graphPlayback_ && graphPlayback_->DeclaresParameter(value.name);
    if (!isDeclared && IsPostProcessPath(value.name)) {
        auto opened = OpenPostProcessValues();
        return opened ? postProcess_->playback.SetParameter(value) : Move(opened);
    }

    if (animationGraph_.IsNull()) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    if (auto ensured = EnsureGraphPlayback(); !ensured) {
        return ensured;
    }

    return graphPlayback_->SetParameter(value);
}

#if ROCKS_WITH_EDITOR_DATA
Result<void> SkeletalMeshComponent::DebugReplaceAnimationParameters(
    Span<const AnimationGraphParameterValue> values) noexcept {
    NamePool* const names = AnimationNames();
    if (names == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    // 다 받을 수 있을 때만 바꾼다. 그래서 할당하는 일을 먼저 끝낸다.
    Allocator& allocator = clipLocal_.GetAllocator();
    Array<AnimationGraphParameterValue> main(allocator);
    Array<AnimationGraphParameterValue> post(allocator);
    for (usize index = 0; index < values.Size(); ++index) {
        const AnimationGraphParameterValue& value = values[index];
        if (!skeletal_mesh_animation_graph::IsValid(value)) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        for (usize other = 0; other < index; ++other) {
            if (values[other].name == value.name && values[other].type == value.type) {
                return Result<void>::Failure(ErrorCode::InvalidArgument);
            }
        }

        auto& list = IsPostProcessAnimationPath(*names, value.name) ? post : main;
        if (auto kept = list.TryPushBack(value); !kept) {
            return kept;
        }
    }

    if (auto ensured = EnsureGraphPlayback(); !ensured) {
        return ensured;
    }

    if (!post.IsEmpty()) {
        if (auto ensured = EnsurePostProcess(); !ensured) {
            return ensured;
        }
    }

    const SkinnedMeshShared* const mesh = LoadedSkinnedMesh();
    graphPlayback_->ReplaceParameters(Move(main), mesh);
    if (postProcess_) {
        // 앞의 후처리 그래프에 준 것을 버린 뒤에 넣어야 새 값이 함께 사라지지 않는다.
        SyncPostProcessValues();
        postProcess_->playback.ReplaceParameters(Move(post), mesh);
    }

    return Result<void>::Success();
}
#endif

Result<void> SkeletalMeshComponent::SetAnimationParameter(Name name, bool value) noexcept {
    auto parameter = skeletal_mesh_animation_graph::MakeValue(name, AnimationValueType::Bool);
    parameter.value.boolValue = value;
    return SetParameterValue(parameter);
}

Result<void> SkeletalMeshComponent::SetAnimationParameter(Name name, int32 value) noexcept {
    auto parameter = skeletal_mesh_animation_graph::MakeValue(name, AnimationValueType::Int);
    parameter.value.intValue = value;
    return SetParameterValue(parameter);
}

Result<void> SkeletalMeshComponent::SetAnimationParameter(Name name, float value) noexcept {
    auto parameter = skeletal_mesh_animation_graph::MakeValue(name, AnimationValueType::Float);
    parameter.value.x = value;
    return SetParameterValue(parameter);
}

Result<void> SkeletalMeshComponent::SetAnimationParameter(Name name, Vec2 value) noexcept {
    auto parameter = skeletal_mesh_animation_graph::MakeValue(name, AnimationValueType::Vec2);
    parameter.value.x = value.x;
    parameter.value.y = value.y;
    return SetParameterValue(parameter);
}

Result<void> SkeletalMeshComponent::SetAnimationParameter(Name name, Vec3 value) noexcept {
    auto parameter = skeletal_mesh_animation_graph::MakeValue(name, AnimationValueType::Vec3);
    parameter.value.x = value.x;
    parameter.value.y = value.y;
    parameter.value.z = value.z;
    return SetParameterValue(parameter);
}

Result<void> SkeletalMeshComponent::SetAnimationParameter(Name name, Name value) noexcept {
    auto parameter = skeletal_mesh_animation_graph::MakeValue(name, AnimationValueType::Name);
    parameter.value.name = value;
    return SetParameterValue(parameter);
}

Optional<AnimationGraphValue>
SkeletalMeshComponent::FindParameterValue(Name name, AnimationValueType type) const noexcept {
    const bool isDeclared = graphPlayback_ && graphPlayback_->DeclaresParameter(name);
    const bool isPostProcess = !isDeclared && IsPostProcessPath(name);
    const Optional<AssetId> postProcess =
        isPostProcess ? ChosenPostProcessGraph() : Optional<AssetId>();
    if (isPostProcess ? postProcess && postProcess->IsNull() : animationGraph_.IsNull()) {
        return {};
    }

    const SkeletalMeshGraphPlayback* const playback =
        isPostProcess ? (postProcess_ ? &postProcess_->playback : nullptr) : graphPlayback_.Get();
    if (playback != nullptr) {
        return playback->FindParameter(name, type, initialParameters_.View());
    }

    // 이름이 같은 것이 둘이면 재생처럼 뒤의 것을 쓴다.
    const AnimationGraphParameterValue* found = nullptr;
    for (const AnimationGraphParameterValue& initial : initialParameters_) {
        if (initial.name == name) {
            found = &initial;
        }
    }

    return found != nullptr && found->type == type ? Optional<AnimationGraphValue>(found->value)
                                                   : Optional<AnimationGraphValue>();
}

Optional<bool> SkeletalMeshComponent::AnimationParameterBool(Name name) const noexcept {
    const auto found = FindParameterValue(name, AnimationValueType::Bool);
    return found ? Optional<bool>(found->boolValue) : Optional<bool>();
}

Optional<int32> SkeletalMeshComponent::AnimationParameterInt(Name name) const noexcept {
    const auto found = FindParameterValue(name, AnimationValueType::Int);
    return found ? Optional<int32>(found->intValue) : Optional<int32>();
}

Optional<float> SkeletalMeshComponent::AnimationParameterFloat(Name name) const noexcept {
    const auto found = FindParameterValue(name, AnimationValueType::Float);
    return found ? Optional<float>(found->x) : Optional<float>();
}

Optional<Vec2> SkeletalMeshComponent::AnimationParameterVec2(Name name) const noexcept {
    const auto found = FindParameterValue(name, AnimationValueType::Vec2);
    return found ? Optional<Vec2>(Vec2(found->x, found->y)) : Optional<Vec2>();
}

Optional<Vec3> SkeletalMeshComponent::AnimationParameterVec3(Name name) const noexcept {
    const auto found = FindParameterValue(name, AnimationValueType::Vec3);
    return found ? Optional<Vec3>(Vec3(found->x, found->y, found->z)) : Optional<Vec3>();
}

Optional<Name> SkeletalMeshComponent::AnimationParameterName(Name name) const noexcept {
    const auto found = FindParameterValue(name, AnimationValueType::Name);
    return found ? Optional<Name>(found->name) : Optional<Name>();
}

// --- 상태 기계(16.11절) ---

Optional<Name> SkeletalMeshComponent::CurrentAnimationState(Name machine) const noexcept {
    const SkeletalMeshGraphPlayback* const playing = FindPlaying(machine);
    return playing != nullptr ? playing->Instance().CurrentState(machine) : Optional<Name>();
}

Optional<float> SkeletalMeshComponent::AnimationStateWeight(Name machine,
                                                            Name state) const noexcept {
    const SkeletalMeshGraphPlayback* const playing = FindPlaying(machine);
    return playing != nullptr ? playing->Instance().StateWeight(machine, state) : Optional<float>();
}

Optional<double> SkeletalMeshComponent::AnimationStateSeconds(Name machine) const noexcept {
    const SkeletalMeshGraphPlayback* const playing = FindPlaying(machine);
    return playing != nullptr ? playing->Instance().StateSeconds(machine) : Optional<double>();
}

// --- 전이 요청(17.2절) ---

Result<void> SkeletalMeshComponent::RequestAnimationTransition(
    Name name, const AnimationTransitionRequestOptions& options) noexcept {
    if (name.IsNone() || !options.IsValid()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 재생하기 전의 요청은 첫 갱신의 시각을 쓴다.
    const auto request = [&](SkeletalMeshGraphPlayback& playback, Name asked) noexcept {
        const double now = playback.IsPlaying() ? AnimationClockSeconds() : 0.0;
        return playback.RequestTransition(asked, options, now);
    };
    if (NamePool* const names = AnimationNames()) {
        auto taken = TakePostProcessAnimationPath(*names, name);
        if (!taken) {
            return Result<void>::Failure(taken.Error());
        }

        if (const Optional<Name>& asked = taken.Value(); asked) {
            if (asked->IsNone()) {
                return Result<void>::Failure(ErrorCode::InvalidArgument);
            }

            if (!AllowsPostProcess()) {
                return Result<void>::Failure(ErrorCode::NotReady);
            }

            auto opened = OpenPostProcessValues();
            return opened ? request(postProcess_->playback, *asked) : Move(opened);
        }
    }

    if (!PlaysAsGraph() || animationGraph_.IsNull()) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    if (auto ensured = EnsureGraphPlayback(); !ensured) {
        return ensured;
    }

    return request(*graphPlayback_, name);
}

void SkeletalMeshComponent::ClearAnimationTransitionRequests(Name name) noexcept {
    if (NamePool* const names = AnimationNames(); names != nullptr && postProcess_) {
        // 할당하지 않으므로, 실패는 그런 이름의 요청이 있을 수 없다는 뜻뿐이다.
        const auto found = FindPostProcessAnimationPath(*names, name);
        if (!found) {
            return;
        }

        if (found.Value()) {
            postProcess_->playback.ClearTransitionRequests(*found.Value());
            return;
        }
    }

    if (graphPlayback_) {
        graphPlayback_->ClearTransitionRequests(name);
    }
}

// --- 수명(15.5절) ---

void SkeletalMeshComponent::OpenAnimationGraph() noexcept {
    if (!holdsGraph_) {
        if (graphEditWaits_) {
            // 편집한 그래프를 지금 여므로 미룬 효과가 할 일이 없다.
            DropAnimationGraph();
        }

        holdsGraph_ = true;
        RequestGraphLoad();
        RefreshAnimationLayerLoads();
    }

    StartAnimationGraph();
}

void SkeletalMeshComponent::CloseAnimationGraph(bool broadcastEnded) noexcept {
    holdsGraph_ = false;
    ReleaseGraphLoad();
    if (graphPlayback_) {
        graphPlayback_->ForgetTransitionRequests();
        // 고른 것은 기억하고 자료와 로드 자리만 놓는다.
        graphPlayback_->Layers().ForgetData();
        RefreshAnimationLayerLoads();
    }

    if (!graphPlayback_ || !graphPlayback_->Data()) {
        return;
    }

    // 자료를 놓은 뒤에 끝을 낸다. 처리기가 새 그래프를 시작해도 그것을 지우지 않는다.
    const SkeletalMeshAnimationSource source = AnimationSource();
    graphPlayback_->Release();
    if (animationCompositions_) {
        animationCompositions_->OnAnimationGraphChanged(*this);
    }

    EndClipEvents(source, clipEvents_, broadcastEnded);
}

Result<void> SkeletalMeshComponent::ApplyLoadedAnimationGraph(
    AssetId requested, SharedPtr<const AnimationGraphShared> shared) noexcept {
    // 늦게 끝난 옛 요청이 새 그래프에 옛 자료를 붙이지 않게 지금 참조와 대조한다.
    if (!holdsGraph_ || !shared || requested.IsNull() || animationGraph_.asset != requested ||
        animationGraph_.objectPath.ByteCount() != 0) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (auto ensured = EnsureGraphPlayback(); !ensured) {
        return ensured;
    }

    if (!(graphPlayback_->Data() == shared)) {
        const SkeletalMeshAnimationSource previous = AnimationSource();
        graphPlayback_->Stop();
        graphPlayback_->SetData(requested, Move(shared));
        if (previous.graph) {
            EndClipEvents(previous, clipEvents_, true);
        }
    }

    StartAnimationGraph();
    return Result<void>::Success();
}

void SkeletalMeshComponent::StartAnimationGraph() noexcept {
    const SharedPtr<const SkinnedMeshShared>& mesh = LoadedSkinnedMeshShared();
    if (!holdsGraph_ || !enableAnimation_ || !mesh || !graphPlayback_ ||
        !graphPlayback_->CanStart(*mesh) || graphPlayback_->WaitsForLayers()) {
        return;
    }

    // 새 인스턴스의 관성 노드는 이을 pose를 모르므로, 그래프를 바꾼 프레임에 시작한 컴포지션의
    // 관성은 컴포넌트가 지금 보이는 pose에서 잇는다.
    TakeCompositionInertialRequests();
    const uint64 seed =
        animationRandomSeed_ != 0 ? animationRandomSeed_ : Hash<ObjectHandle>{}(Handle());
    auto started = graphPlayback_->Start(mesh, initialParameters_.View(), seed);
    if (started) {
        constexpr double StartSeconds = 0.0;
        constexpr bool IsStarting = true;
        started = UpdateAnimationGraph(StartSeconds, IsStarting);
    }

    // 시작하며 버린 레이어의 자리를 놓는다.
    RefreshAnimationLayerLoads();

    if (!started) {
        graphPlayback_->Fail(*mesh, started.Error());
        Log::Error(skeletal_mesh_animation_graph::LogSkeletalMeshAnimationGraph,
                   "Animation graph {Asset} could not be played on skinned mesh {Mesh}: {Error}",
                   animationGraph_.asset, GetSkinnedAsset().asset, ErrorCodeName(started.Error()));
        if (animationCompositions_) {
            animationCompositions_->CheckPlayingSlots(*this);
        }

        ShowRemainingPose();
        return;
    }

    // 요청이 온 프레임부터 섞을 수 있게 그 전부터 pose를 기억한다.
    if (graphPlayback_->Instance().UsesComponentInertia()) {
        if (auto ensured = EnsureInertialPose(); !ensured) {
            Log::Warning(skeletal_mesh_animation_graph::LogSkeletalMeshAnimationGraph,
                         "Animation graph {Asset} may switch its pose without an inertial blend: "
                         "{Error}",
                         animationGraph_.asset, ErrorCodeName(ensured.Error()));
        }
    }

    if (animationCompositions_) {
        animationCompositions_->OnAnimationGraphChanged(*this);
    }

    // UE InitAnim: 바로 진행 0으로 평가한다. useRefPoseOnInitAnim이면 다음 Tick부터 평가한다.
    if (!useRefPoseOnInitAnim_ && !noSkeletonUpdate_ && LeaderPoseComponent().IsNull()) {
        EvaluateAnimationPose();
    }
}

bool SkeletalMeshComponent::WaitsForAnimationGraph() const noexcept {
    if (!holdsGraph_ || IsAnimationGraphPlaying()) {
        return false;
    }

    const SkinnedMeshShared* mesh = LoadedSkinnedMesh();
    return IsAnimationGraphLoadPending() || (graphPlayback_ && graphPlayback_->Data() &&
                                             (mesh == nullptr || graphPlayback_->CanStart(*mesh)));
}

void SkeletalMeshComponent::EndStoppedGraphEvents() noexcept {
    if (graphPlayback_ && graphPlayback_->Data() && !graphPlayback_->IsPlaying()) {
        EndClipEvents(true);
    }
}

// --- 갱신(15.6절) ---

Result<void> SkeletalMeshComponent::UpdateAnimationGraph(double deltaSeconds,
                                                         bool isStarting) noexcept {
    const AnimationGraphEventStep events{clipEventRandom_, IsOnDedicatedServer(), PredictedLod()};
    const bool isEverything = rootMotionMode_ == rocks::RootMotionMode::Everything;
    AnimationGraphStep step;
    step.deltaSeconds = deltaSeconds * static_cast<double>(globalAnimRateScale_);
    step.worldSeconds = AnimationClockSeconds();
    step.worldDeltaSeconds = deltaSeconds;
    step.lod = PredictedLod();
    step.compositions = animationCompositions_ ? &animationCompositions_->Player() : nullptr;
    step.extractRootMotion = isEverything && !isStarting;
    const bool usesRootMotion = rootMotionMode_ != rocks::RootMotionMode::None;
    // 자세의 속성으로 움직이는 메시도 root가 캡슐과 함께 가지 않게 고정한다.
    step.lockRoot = isEverything || rootMotionMode_ == rocks::RootMotionMode::Discard ||
                    (usesRootMotion && attributeRootMotion_ != rocks::AttributeRootMotion::Off);
    step.lockSlotRoot = usesRootMotion;
    step.events = &events;
    if (auto updated = graphPlayback_->Update(step); !updated) {
        return updated;
    }

    graphPlayback_->ReportUpdateWarnings(*LoadedSkinnedMesh());
    // 시작할 때는 StartAnimationGraph가 같은 일을 한다.
    if (graphPlayback_->TakePlacedLayers() && !isStarting) {
        OnAnimationLayersPlaced();
    }

    // Slot 노드가 읽었거나, 그래프에 보이지 않아 섞을 것이 없는 요청이다.
    if (animationCompositions_) {
        animationCompositions_->ClearInertialRequests();
    }

    AnimationGraphInstance& instance = graphPlayback_->Instance();
    for (const AnimationInertialRequest& request : instance.InertialRequests()) {
        RequestInertialBlend(request);
    }

    instance.ClearInertialRequests();
    auto kept = isStarting ? graphPlayback_->KeepStartEvents() : graphPlayback_->KeepEvents();
    if (!kept) {
        // 시간은 이미 흘렀으므로 갱신은 성공이다.
        Log::Warning(skeletal_mesh_animation_graph::LogSkeletalMeshAnimationGraph,
                     "Animation graph {Asset} events of this frame were dropped: {Error}",
                     animationGraph_.asset, ErrorCodeName(kept.Error()));
    }

    return Result<void>::Success();
}

Result<void> SkeletalMeshComponent::EvaluateAnimationGraph(const SkinnedMeshShared& mesh,
                                                           const RequiredBones& required,
                                                           bool isQuery, Span<Transform3f> local,
                                                           PoseChannels& channels) noexcept {
    const ActorCollisionQuery collision(GetWorld(), GetOwner());
    AnimationGraphEvaluation options = MakeGraphEvaluation(mesh, required, collision, isQuery);
    AnimationInputStorage storage;
    if (CollectAnimationInputs(*this, graphPlayback_->Instance(), storage, options.inputs) &&
        !isQuery) {
        WaitForAnimationInputs(storage.waits);
    }

    return graphPlayback_->Evaluate(required, options, local, channels);
}

void SkeletalMeshComponent::WaitForAnimationInputs(
    const AnimationTickPrerequisites& inputs) noexcept {
    if (inputs.IsIncomplete() && !warnedTooManyInputs_) {
        warnedTooManyInputs_ = true;
        Log::Warning(skeletal_mesh_animation_graph::LogSkeletalMeshAnimationGraph,
                     "Skinned mesh {Mesh} waits for only {Count} of the components that its "
                     "animation graph reads; the others can be one frame late",
                     GetSkinnedAsset().asset, AnimationTickPrerequisites::MaxComponents);
    }

    World& world = GetWorld();
    const TickPoint self{Handle()};
    AnimationTickPrerequisites linkedInputs;
    for (const ObjectHandle old : waitedInputs_.Components()) {
        if (!inputs.Contains(old)) {
            (void)world.RemoveTickPrerequisite(self, TickPoint{old}, TickEdgeSource::Framework);
        }
    }

    for (const ObjectHandle added : inputs.Components()) {
        if (waitedInputs_.Contains(added)) {
            (void)linkedInputs.Add(added);
            continue;
        }

        const auto linked =
            world.AddTickPrerequisite(self, TickPoint{added}, TickEdgeSource::Framework);
        if (linked) {
            (void)linkedInputs.Add(added);
            continue;
        }

        // 걸지 못한 것은 다음 평가에서 다시 건다. Tick하지 않는 컴포넌트는 기다릴 것이 없고, Tick을
        // 켜면 그때 걸린다.
        if (linked.Error() != ErrorCode::InvalidArgument) {
            Log::Warning(skeletal_mesh_animation_graph::LogSkeletalMeshAnimationGraph,
                         "Skinned mesh {Mesh} could not wait for component #{Component} that its "
                         "animation graph reads: {Error}",
                         GetSkinnedAsset().asset, added.slot, ErrorCodeName(linked.Error()));
        }
    }

    waitedInputs_ = linkedInputs;
}

bool SkeletalMeshComponent::ReadsAnimationInputs() const noexcept {
    return (IsAnimationGraphPlaying() && graphPlayback_->Instance().UsesInputs()) ||
           (RunsPostProcess() && postProcess_->playback.Instance().UsesInputs());
}

void SkeletalMeshComponent::OnDetachingFromParent() noexcept {
    SkinnedMeshComponent::OnDetachingFromParent();
    // 옛 부모가 이 메시에 붙으면 부착의 순서가 이 간선과 순환한다.
    const ObjectHandle parent = FindParentMesh(*this);
    if (!waitedInputs_.Contains(parent)) {
        return;
    }

    AnimationTickPrerequisites kept;
    for (const ObjectHandle input : waitedInputs_.Components()) {
        if (input != parent) {
            (void)kept.Add(input);
        }
    }

    WaitForAnimationInputs(kept);
}

bool SkeletalMeshComponent::PoseReadsCurves() const noexcept {
    return (IsAnimationGraphPlaying() && graphPlayback_->Instance().ReadsCurves()) ||
           (RunsPostProcess() && postProcess_->playback.Instance().ReadsCurves());
}

AnimationGraphEvaluation SkeletalMeshComponent::MakeGraphEvaluation(const SkinnedMeshShared& mesh,
                                                                    const RequiredBones& required,
                                                                    const CollisionQuery& collision,
                                                                    bool isQuery) noexcept {
    AnimationGraphEvaluation options;
    options.collision = &collision;
    options.isQuery = isQuery;
    options.attributeModes = AttributeModes();
    options.evaluatesCurves = allowAnimCurveEvaluation_ && (!isQuery || PoseReadsCurves());
    const PoseInertializerFrame frame = SkeletalMeshInertialPose::MakeFrame(*this, mesh, required);
    // world의 자리를 쓰는 노드(IK)와 순간 이동에 끊기는 노드(Control Rig)는 물어볼 때도 본다.
    options.componentToWorld = frame.componentToWorld;
    options.teleportDistance = frame.teleportDistance;
    if (!isQuery) {
        options.attachParent = frame.attachParent;
    } else if (HasCurrentRequiredBones()) {
        options.shownBones = clipRequired_.Evaluate();
    }

    return options;
}

// --- root motion(15.9절) ---

Optional<Transform3f>
SkeletalMeshComponent::CollectGraphRootMotion(bool compositionsAdvanced) noexcept {
    const AnimationGraphInstance& instance = graphPlayback_->Instance();
    RootMotionAccumulator motion;
    if (animationAdvance_.movesGraph) {
        motion = instance.BlendedRootMotion();
    }

    // 컴포지션의 시간이 흐르지 않았으면 재생의 움직임은 앞 진행의 것이다. 그래프를 갱신하지 않은
    // 프레임에는 마지막으로 성공한 갱신의 비율을 쓴다.
    if (compositionsAdvanced) {
        if (auto added = animationCompositions_->AddGraphRootMotion(instance.SlotShares(), motion);
            !added) {
            Log::Warning(skeletal_mesh_animation_graph::LogSkeletalMeshAnimationGraph,
                         "Root motion on skinned mesh {Mesh} was dropped this frame: {Error}",
                         GetSkinnedAsset().asset, ErrorCodeName(added.Error()));
            return {};
        }
    }

    if (!motion.HasRootMotion()) {
        return {};
    }

    motion.MakeUpToFullWeight();
    return motion.Transform();
}

} // namespace rocks
