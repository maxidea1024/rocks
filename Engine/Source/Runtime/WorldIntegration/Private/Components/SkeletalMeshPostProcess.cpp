#include "SkeletalMeshPostProcess.h"

#include "SkeletalMeshAnimationInputs.h"
#include "SkeletalMeshAnimationSource.h"
#include "SkinnedMeshNameText.h"

#include <Animation/AnimationClip.generated.h>
#include <AnimationGraph/AnimationGraph.generated.h>
#include <AnimationGraph/AnimationGraphEvaluation.h>
#include <AnimationGraph/AnimationGraphEventStep.h>
#include <AnimationGraph/AnimationGraphProgram.h>
#include <AnimationGraph/AnimationGraphStep.h>
#include <AnimationGraph/AnimationPathTarget.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <EngineAssets/ComponentAssetLoader.h>
#include <EngineAssets/ComponentAssetSlots.h>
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

// SkeletalMeshComponent의 후처리 그래프다(Docs/Design/AnimationGraph 19.9절). 주 재생이 만든 pose를
// 컴포지션과 관성 블렌드 뒤에 한 번 더 고친다.
//
// 구간 이벤트의 끝을 받은 처리기가 후처리를 또 바꿀 수 있다. 그래서 바꾸는 함수는 상태를 먼저 다
// 바꾸고 처리기를 부르며, 돌아온 뒤에는 그때의 상태를 다시 보고 이어 간다.
namespace rocks {

namespace skeletal_mesh_post_process {

constexpr LogCategory LogSkeletalMeshPostProcess{"WorldIntegration.SkeletalMeshPostProcess"};

// 주 재생과 같은 시드에서 다른 난수열이 나오게 한다.
constexpr uint64 RandomSeedSalt = 0x506f737450726f63ull;

} // namespace skeletal_mesh_post_process

SkeletalMeshPostProcess::SkeletalMeshPostProcess(Allocator& allocator) noexcept
    : playback(allocator, SkeletalMeshGraphRole::PostProcess), inputLocal(allocator),
      inputChannels(allocator), events(allocator),
      eventRandom(SkeletalMeshComponent::ClipEventRandomSeed ^
                  skeletal_mesh_post_process::RandomSeedSalt) {
}

Result<void> SkeletalMeshPostProcess::KeepInput(Span<const Transform3f> local,
                                                const PoseChannels& channels) noexcept {
    inputLocal.Clear();
    if (auto copied = inputLocal.TryAppend(local); !copied) {
        return copied;
    }

    return inputChannels.TryAssign(channels);
}

// --- 설정 ---

Result<void>
SkeletalMeshComponent::SetPostProcessGraph(const SoftObjectRef<AnimationGraph>& graph) noexcept {
    if (auto valid = graph.Validate(); !valid) {
        return valid;
    }

    if (postProcessGraph_ == graph) {
        // 편집이 같은 값을 써 두었으면 미룬 일을 여기서 끝낸다. 이미 맞으면 하는 일이 없다.
        RefreshPostProcess();
        return Result<void>::Success();
    }

    // 쓰기 전에 실패하면 아무것도 바꾸지 않는다. 그래프를 쓴 뒤의 통지 오류는 나머지를 마치고
    // 돌려준다.
    if (auto ready = CheckNotifyAccess(); !ready) {
        return ready;
    }

    const Optional<AssetId> before = ChosenPostProcessGraph();
    auto assigned = TryStoreOnly(&SkeletalMeshComponent::AssignPostProcessGraph, graph);
    if (!(postProcessGraph_ == graph)) {
        return assigned;
    }

    const Optional<AssetId> after = ChosenPostProcessGraph();
    if (!before || !after || !(*before == *after)) {
        ForgetPostProcessValues();
    }

    RefreshPostProcess();
    return assigned;
}

void SkeletalMeshComponent::SetPostProcessEnabled(bool isEnabled) noexcept {
    if (postProcessEnabled_ == isEnabled) {
        return;
    }

    ChangeFieldNow(EditEffect::Rebuild, &SkeletalMeshComponent::AssignPostProcessEnabled,
                   isEnabled);
    RefreshPostProcess();
}

Result<void> SkeletalMeshComponent::SetPostProcessMaxLod(int32 lod) noexcept {
    if (lod < -1) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    ChangeField(&SkeletalMeshComponent::AssignPostProcessMaxLod, lod);
    return Result<void>::Success();
}

// --- 읽기 ---

bool SkeletalMeshComponent::IsPostProcessPlaying() const noexcept {
    return postProcess_ && postProcess_->playback.IsPlaying();
}

const AnimationGraphShared* SkeletalMeshComponent::LoadedPostProcessGraph() const noexcept {
    return postProcess_ ? postProcess_->playback.Data().Get() : nullptr;
}

bool SkeletalMeshComponent::IsPostProcessLoadPending() const noexcept {
    // 끄거나 다른 것으로 바꿔 자리를 놓았으면 고른 레이어를 기억해도 기다리는 로드가 없다.
    if (!postProcess_ || postProcess_->held.IsNull() || !HasWorld() || !IsRegistered()) {
        return false;
    }

    const auto* loader = GetWorld().GetSubsystem<ComponentAssetLoader>();
    return postProcess_->playback.HasPendingLayers() ||
           (loader != nullptr && loader->IsPending(Handle(), ComponentPostProcessGraphAssetSlot));
}

// --- 쓸 그래프 ---

Optional<AssetId> SkeletalMeshComponent::ChosenPostProcessGraph() const noexcept {
    if (!postProcessGraph_.IsNull()) {
        return Optional<AssetId>(postProcessGraph_.asset);
    }

    if (const SkinnedMeshShared* const mesh = LoadedSkinnedMesh()) {
        return Optional<AssetId>(mesh->postProcessGraph);
    }

    return GetSkinnedAsset().IsNull() ? Optional<AssetId>(AssetId{}) : Optional<AssetId>();
}

bool SkeletalMeshComponent::AllowsPostProcess() const noexcept {
    if (!postProcessEnabled_ || !LeaderPoseComponent().IsNull()) {
        return false;
    }

    // 같은 그래프를 두 번 적용하지 않는다(UE와 같다).
    const Optional<AssetId> chosen = ChosenPostProcessGraph();
    return !chosen || !PlaysAsGraph() || animationGraph_.IsNull() ||
           !(*chosen == animationGraph_.asset);
}

bool SkeletalMeshComponent::AllowsPostProcessLod() const noexcept {
    const SkinnedMeshShared* const mesh = LoadedSkinnedMesh();
    const int32 lod = PredictedLod();
    const auto allows = [lod](int32 last) noexcept { return last < 0 || lod <= last; };
    return mesh != nullptr && allows(postProcessMaxLod_) && allows(mesh->postProcessMaxLod);
}

bool SkeletalMeshComponent::RunsPostProcess() const noexcept {
    return IsPostProcessPlaying() && postProcess_->isUpdated && !forceRefPose_ &&
           AllowsPostProcessLod();
}

// --- 게임이 준 값 ---

NamePool* SkeletalMeshComponent::AnimationNames() const noexcept {
    const SkinnedMeshShared* const mesh = LoadedSkinnedMesh();
    if (mesh != nullptr && mesh->names != nullptr) {
        return mesh->names;
    }

    return HasWorld() ? GetWorld().Objects().Names() : nullptr;
}

bool SkeletalMeshComponent::IsPostProcessPath(Name path) const noexcept {
    NamePool* const names = AnimationNames();
    return names != nullptr && IsPostProcessAnimationPath(*names, path);
}

SkeletalMeshGraphPlayback* SkeletalMeshComponent::FindPlayback(Name path) const noexcept {
    // 후처리를 쓰지 않는 컴포넌트는 글자를 읽지 않는다.
    if (postProcess_ && IsPostProcessPath(path)) {
        return &postProcess_->playback;
    }

    return graphPlayback_.Get();
}

const SkeletalMeshGraphPlayback* SkeletalMeshComponent::FindPlaying(Name path) const noexcept {
    const SkeletalMeshGraphPlayback* const playback = FindPlayback(path);
    return playback != nullptr && playback->IsPlaying() ? playback : nullptr;
}

Result<void> SkeletalMeshComponent::EnsurePostProcess() noexcept {
    if (postProcess_) {
        return Result<void>::Success();
    }

    Allocator& allocator = clipLocal_.GetAllocator();
    auto made = UniquePtr<SkeletalMeshPostProcess>::TryMake(allocator, allocator);
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    postProcess_ = Move(made.Value());
    return Result<void>::Success();
}

Result<void> SkeletalMeshComponent::OpenPostProcessValues() noexcept {
    const Optional<AssetId> chosen = ChosenPostProcessGraph();
    if (chosen && chosen->IsNull()) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    if (auto ensured = EnsurePostProcess(); !ensured) {
        return ensured;
    }

    SyncPostProcessValues();
    return Result<void>::Success();
}

void SkeletalMeshComponent::SyncPostProcessValues() noexcept {
    const Optional<AssetId> chosen = ChosenPostProcessGraph();
    if (!postProcess_ || !chosen) {
        return;
    }

    if (chosen->IsNull() && postProcess_->valuesFor.IsNull() &&
        postProcess_->playback.HasRequests()) {
        // 메시를 로드하기 전에 받은 것이다.
        Log::Warning(skeletal_mesh_post_process::LogSkeletalMeshPostProcess,
                     "Skinned mesh {Mesh} has no post process animation graph; the parameters, "
                     "layers and transition requests given to it were dropped",
                     GetSkinnedAsset().asset);
        ForgetPostProcessValues();
    } else if (!postProcess_->valuesFor.IsNull() && !(postProcess_->valuesFor == *chosen)) {
        ForgetPostProcessValues();
    }

    postProcess_->valuesFor = *chosen;
}

void SkeletalMeshComponent::ForgetPostProcessValues() noexcept {
    if (!postProcess_) {
        return;
    }

    postProcess_->valuesFor = AssetId{};
    SkeletalMeshGraphPlayback& playback = postProcess_->playback;
    playback.ForgetParameters();
    playback.ForgetTransitionRequests();
    playback.Layers().Clear();
    RefreshPostProcessLayerLoads();
}

void SkeletalMeshComponent::ReportUnusedPostProcessParameters() const noexcept {
    const SkinnedMeshShared* const mesh = LoadedSkinnedMesh();
    const Optional<AssetId> chosen = ChosenPostProcessGraph();
    if (mesh == nullptr || !chosen || !chosen->IsNull()) {
        return;
    }

    for (const AnimationGraphParameterValue& value : initialParameters_) {
        if (IsPostProcessPath(value.name)) {
            Log::Warning(skeletal_mesh_post_process::LogSkeletalMeshPostProcess,
                         "Skinned mesh {Mesh} does not use the initial value of parameter {Name}: "
                         "it has no post process animation graph",
                         GetSkinnedAsset().asset, MeshNameText(*mesh, value.name).View());
        }
    }
}

// --- 수명 ---

void SkeletalMeshComponent::RefreshPostProcess(bool isRegistering) noexcept {
    SyncPostProcessValues();
    const auto wanted = [&]() noexcept {
        const bool canHold = (IsRegistered() || isRegistering) && AllowsPostProcess();
        const Optional<AssetId> chosen = canHold ? ChosenPostProcessGraph() : Optional<AssetId>();
        return chosen ? *chosen : AssetId{};
    };
    // 경로만 바뀌어도 로드할지가 달라지므로 다시 정한다.
    const auto isPart = [&]() noexcept { return postProcessGraph_.objectPath.ByteCount() != 0; };
    if (postProcess_ && !postProcess_->held.IsNull() &&
        (!(postProcess_->held == wanted()) || postProcess_->heldIsPart != isPart())) {
        // 처리기가 이 함수를 다시 불렀으면 그때의 상태에 이미 맞다.
        ClosePostProcess(true);
    }

    const AssetId graph = wanted();
    if (graph.IsNull()) {
        return;
    }

    if (auto ensured = EnsurePostProcess(); !ensured) {
        Log::Error(skeletal_mesh_post_process::LogSkeletalMeshPostProcess,
                   "Post process animation graph {Asset} could not be played on skinned mesh "
                   "{Mesh}: {Error}",
                   graph, GetSkinnedAsset().asset, ErrorCodeName(ensured.Error()));
        return;
    }

    if (postProcess_->held.IsNull()) {
        postProcess_->held = graph;
        postProcess_->heldIsPart = isPart();
        SyncPostProcessValues();
        if (postProcess_->heldIsPart) {
            Log::Warning(skeletal_mesh_post_process::LogSkeletalMeshPostProcess,
                         "Post process animation graph {Asset} is not loaded: sub-object paths are "
                         "not supported",
                         graph);
        } else {
            RequestGraphAsset(graph, ComponentPostProcessGraphAssetSlot);
        }

        RefreshPostProcessLayerLoads();
    }

    StartPostProcess();
}

void SkeletalMeshComponent::ClosePostProcess(bool broadcastEnded) noexcept {
    SkeletalMeshPostProcess& post = *postProcess_;
    // 다르면 앞 그래프의 요청은 이미 버렸고, 남은 것은 처리기가 새 메시나 새 그래프에 준 것이다.
    if (post.valuesFor == post.held) {
        post.playback.ForgetTransitionRequests();
    }

    post.held = AssetId{};
    // OnUnregister에서는 World가 이미 등록 표지를 내렸으므로 World 연결로 판단한다.
    if (HasWorld()) {
        if (auto* loader = GetWorld().GetSubsystem<ComponentAssetLoader>()) {
            loader->Release(Handle(), ComponentPostProcessGraphAssetSlot);
        }
    }

    // 고른 것은 기억하고 자료와 로드 자리만 놓는다.
    post.playback.Layers().ForgetData();
    RefreshPostProcessLayerLoads();
    post.isUpdated = false;
    if (!post.playback.Data()) {
        return;
    }

    // 자료를 놓은 뒤에 끝을 낸다. 처리기가 새 그래프를 시작해도 그것을 지우지 않는다.
    const SkeletalMeshAnimationSource source = post.playback.Source();
    post.playback.Release();
    EndClipEvents(source, post.events, broadcastEnded);
}

Result<void> SkeletalMeshComponent::ApplyLoadedPostProcessGraph(
    AssetId requested, SharedPtr<const AnimationGraphShared> shared) noexcept {
    // 늦게 끝난 옛 요청이 새 그래프에 옛 자료를 붙이지 않게 지금 것과 대조한다.
    if (!postProcess_ || !shared || requested.IsNull() || !(postProcess_->held == requested) ||
        postProcess_->heldIsPart) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    SkeletalMeshPostProcess& post = *postProcess_;
    if (!(post.playback.Data() == shared)) {
        const SkeletalMeshAnimationSource previous = post.playback.Source();
        StopPostProcess();
        post.playback.SetData(requested, Move(shared));
        post.slotReported = false;
        post.inertiaReported = false;
        if (previous.graph) {
            EndClipEvents(previous, post.events, true);
        }
    }

    StartPostProcess();
    return Result<void>::Success();
}

bool SkeletalMeshComponent::CanStartPostProcess() const noexcept {
    const SkinnedMeshShared* const mesh = LoadedSkinnedMesh();
    return postProcess_ && !postProcess_->held.IsNull() && enableAnimation_ && mesh != nullptr &&
           postProcess_->playback.CanStart(*mesh) && !postProcess_->playback.WaitsForLayers();
}

void SkeletalMeshComponent::StartPostProcess() noexcept {
    if (!CanStartPostProcess()) {
        return;
    }

    // 같은 자료로 다시 시작할 때 앞 재생의 구간이 이어지지 않게 먼저 끝낸다. 처리기가 상태를
    // 바꾸거나 직접 시작했을 수 있다.
    EndStoppedPostProcessEvents();
    if (!CanStartPostProcess()) {
        return;
    }

    const SharedPtr<const SkinnedMeshShared>& mesh = LoadedSkinnedMeshShared();
    SkeletalMeshPostProcess& post = *postProcess_;
    SkeletalMeshGraphPlayback& playback = post.playback;
    if (const usize inputs = playback.Data()->program->InputPoses().Size(); inputs != 1) {
        playback.Fail(*mesh, ErrorCode::Unsupported);
        Log::Error(skeletal_mesh_post_process::LogSkeletalMeshPostProcess,
                   "Animation graph {Asset} cannot post process skinned mesh {Mesh}: it has "
                   "{Count} input poses instead of one",
                   playback.Asset(), GetSkinnedAsset().asset, static_cast<uint64>(inputs));
        return;
    }

    const uint64 seed =
        animationRandomSeed_ != 0 ? animationRandomSeed_ : Hash<ObjectHandle>{}(Handle());
    auto started = playback.Start(mesh, initialParameters_.View(),
                                  seed ^ skeletal_mesh_post_process::RandomSeedSalt);
    if (started && AllowsPostProcessLod()) {
        constexpr double StartSeconds = 0.0;
        constexpr bool IsStarting = true;
        started = UpdatePostProcess(StartSeconds, IsStarting);
    }

    // 시작하며 버린 레이어의 자리를 놓는다.
    RefreshPostProcessLayerLoads();
    if (!started) {
        post.isUpdated = false;
        playback.Fail(*mesh, started.Error());
        Log::Error(skeletal_mesh_post_process::LogSkeletalMeshPostProcess,
                   "Post process animation graph {Asset} could not be played on skinned mesh "
                   "{Mesh}: {Error}",
                   playback.Asset(), GetSkinnedAsset().asset, ErrorCodeName(started.Error()));
        return;
    }

    // 주 재생을 시작할 때와 같다. useRefPoseOnInitAnim이면 다음 Tick부터 보인다.
    if (RunsPostProcess() && !useRefPoseOnInitAnim_ && !noSkeletonUpdate_ &&
        LeaderPoseComponent().IsNull()) {
        EvaluateAnimationPose();
    }
}

void SkeletalMeshComponent::StopPostProcess() noexcept {
    if (postProcess_) {
        postProcess_->playback.Stop();
        postProcess_->isUpdated = false;
    }
}

void SkeletalMeshComponent::EndStoppedPostProcessEvents() noexcept {
    if (postProcess_ && postProcess_->playback.Data() && !postProcess_->playback.IsPlaying()) {
        EndClipEvents(postProcess_->playback.Source(), postProcess_->events, true);
    }
}

// --- 갱신 ---

bool SkeletalMeshComponent::AdvancePostProcess(double deltaSeconds) noexcept {
    if (!IsPostProcessPlaying() || !AllowsPostProcessLod()) {
        return false;
    }

    constexpr bool IsStarting = false;
    if (auto updated = UpdatePostProcess(deltaSeconds, IsStarting); !updated) {
        Log::Warning(skeletal_mesh_post_process::LogSkeletalMeshPostProcess,
                     "Post process animation graph {Asset} was not updated this frame: {Error}",
                     postProcess_->playback.Asset(), ErrorCodeName(updated.Error()));
        return false;
    }

    return true;
}

Result<void> SkeletalMeshComponent::UpdatePostProcess(double deltaSeconds,
                                                      bool isStarting) noexcept {
    SkeletalMeshPostProcess& post = *postProcess_;
    const AnimationGraphEventStep events{post.eventRandom, IsOnDedicatedServer(), PredictedLod()};
    // 컴포지션은 주 재생의 것이고, 이동은 주 재생만 낸다.
    AnimationGraphStep step;
    step.deltaSeconds = deltaSeconds * static_cast<double>(globalAnimRateScale_);
    step.worldSeconds = AnimationClockSeconds();
    step.worldDeltaSeconds = deltaSeconds;
    step.lod = PredictedLod();
    step.events = &events;
    auto updated = post.playback.Update(step);
    post.isUpdated = updated.IsOk();
    if (!updated) {
        return updated;
    }

    post.playback.ReportUpdateWarnings(*LoadedSkinnedMesh());
    AnimationGraphInstance& instance = post.playback.Instance();
    if (!post.slotReported && !instance.SlotShares().IsEmpty()) {
        post.slotReported = true;
        Log::Warning(skeletal_mesh_post_process::LogSkeletalMeshPostProcess,
                     "Post process animation graph {Asset} has a Slot node; animation compositions "
                     "play before the post process and do not show in it",
                     post.playback.Asset());
    }

    if (!post.inertiaReported && !instance.InertialRequests().IsEmpty()) {
        post.inertiaReported = true;
        Log::Warning(skeletal_mesh_post_process::LogSkeletalMeshPostProcess,
                     "Post process animation graph {Asset} asked for an inertial blend but has no "
                     "Inertialization node to do it; the pose switches at once",
                     post.playback.Asset());
    }

    instance.ClearInertialRequests();
    auto kept = isStarting ? post.playback.KeepStartEvents() : post.playback.KeepEvents();
    if (!kept) {
        // 시간은 이미 흘렀으므로 갱신은 성공이다.
        Log::Warning(skeletal_mesh_post_process::LogSkeletalMeshPostProcess,
                     "Post process animation graph {Asset} events of this frame were dropped: "
                     "{Error}",
                     post.playback.Asset(), ErrorCodeName(kept.Error()));
    }

    return Result<void>::Success();
}

void SkeletalMeshComponent::SendPostProcessEvents(bool sendsClipEvents, bool endsActive) noexcept {
    SkeletalMeshPostProcess& post = *postProcess_;
    if (IsRegistered() && endsActive && sendsClipEvents) {
        EndClipEvents(post.playback.Source(), post.events, true);
    } else if (IsRegistered() && !endsActive) {
        SendGraphEvents(post.playback, post.events, sendsClipEvents);
    }

    // 내지 않기로 한 것은 다음 프레임에도 내지 않는다.
    post.playback.ClearEvents();
}

// --- 평가 ---

void SkeletalMeshComponent::ApplyPostProcess(const SkinnedMeshShared& mesh) noexcept {
    if (!postProcess_) {
        return;
    }

    SkeletalMeshPostProcess& post = *postProcess_;
    post.isShown = false;
    if (!RunsPostProcess()) {
        return;
    }

    auto applied = post.KeepInput(clipLocal_.View(), clipChannels_);
    if (applied) {
        constexpr bool IsQuery = false;
        const ActorCollisionQuery collision(GetWorld(), GetOwner());
        AnimationGraphEvaluation options =
            MakeGraphEvaluation(mesh, clipRequired_, collision, IsQuery);
        options.input.local = post.inputLocal.View();
        options.input.channels = &post.inputChannels;
        AnimationInputStorage storage;
        if (CollectAnimationInputs(*this, post.playback.Instance(), storage, options.inputs)) {
            WaitForAnimationInputs(storage.waits);
        }

        applied = post.playback.Evaluate(clipRequired_, options, clipLocal_.View(), clipChannels_);
    }

    post.isShown = applied.IsOk();
    if (!applied) {
        Log::Warning(skeletal_mesh_post_process::LogSkeletalMeshPostProcess,
                     "Post process animation graph {Asset} was not applied to the pose: {Error}",
                     post.playback.Asset(), ErrorCodeName(applied.Error()));
    }
}

Result<void> SkeletalMeshComponent::QueryPostProcess(const SkinnedMeshShared& mesh,
                                                     const RequiredBones& required,
                                                     Span<Transform3f> local,
                                                     PoseChannels& channels) noexcept {
    // 평가가 끝난 뒤에야 local과 channels에 쓰므로 입력과 출력이 같은 것이어도 된다.
    constexpr bool IsQuery = true;
    const ActorCollisionQuery collision(GetWorld(), GetOwner());
    AnimationGraphEvaluation options = MakeGraphEvaluation(mesh, required, collision, IsQuery);
    options.input.local = local;
    options.input.channels = &channels;
    AnimationInputStorage storage;
    (void)CollectAnimationInputs(*this, postProcess_->playback.Instance(), storage, options.inputs);
    return postProcess_->playback.Evaluate(required, options, local, channels);
}

} // namespace rocks
