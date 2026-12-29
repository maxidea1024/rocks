#include "SkeletalMeshAnimationCompositions.h"
#include "SkeletalMeshAnimationSource.h"
#include "SkeletalMeshGraphPlayback.h"
#include "SkeletalMeshPostProcess.h"

#include <AnimationGraph/AnimationGraphInstance.h>
#include <AnimationGraph/AnimationPathName.h>
#include <AnimationGraph/Trace/AnimationGraphTrace.h>
#include <Base/Compiler.h>
#include <Core/Math/MathUtility.h>
#include <Core/Text/NamePool.h>
#include <Object/ObjectAccessContext.h>
#include <World/World.h>
#include <WorldIntegration/Components/SkeletalMeshComponent.h>

// 편집기가 재생을 진행하고, 들여다보고, 바꾸는
// 부분이다(Docs/Design/AnimationGraph 21.5.2절, 21.7절).
namespace rocks {

#if ROCKS_WITH_EDITOR_DATA
namespace skeletal_mesh_animation_debug {

// 후처리 그래프 자신의 경로인지다. IsPostProcessAnimationPath는 그 안의 이름만 참이다.
bool IsPostProcessRoot(NamePool& names, Name path) noexcept {
    const StringView root = AnimationPostProcessPathName;
    const auto text = names.Acquire(path);
    return text && text.Value().View().ByteCount() == root.ByteCount() &&
           text.Value().View().StartsWith(root, StringComparison::IgnoreAsciiCase);
}

} // namespace skeletal_mesh_animation_debug
#endif

const SkeletalMeshGraphPlayback*
SkeletalMeshComponent::FindRunning(SkeletalMeshGraphRole role) const noexcept {
    if (role == SkeletalMeshGraphRole::Main) {
        return IsAnimationGraphPlaying() ? graphPlayback_.Get() : nullptr;
    }

    return IsPostProcessPlaying() && AllowsPostProcessLod() ? &postProcess_->playback : nullptr;
}

void SkeletalMeshComponent::VisitAnimationDebugViews(
    SkeletalMeshGraphRole role, const AnimationDebugVisitor& visitor) const noexcept {
    if (const SkeletalMeshGraphPlayback* const playback = FindRunning(role)) {
        playback->Instance().VisitDebugViews(visitor);
    }
}

Result<void> SkeletalMeshComponent::CollectAnimationTrace(SkeletalMeshGraphRole role,
                                                          AnimationGraphTrace& out) const noexcept {
    const SkeletalMeshGraphPlayback* const playback = FindRunning(role);
    if (playback == nullptr) {
        out.Clear();
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    return playback->Instance().CollectTrace(out);
}

Optional<AnimationValueSlot>
SkeletalMeshComponent::TracedAnimationValue(SkeletalMeshGraphRole role, uint32 graph,
                                            AnimationValueRef value) const noexcept {
    const SkeletalMeshGraphPlayback* const playback = FindRunning(role);
    return playback != nullptr ? playback->Instance().TracedValue(graph, value)
                               : Optional<AnimationValueSlot>();
}

double SkeletalMeshComponent::AnimationClockSeconds() const noexcept {
    const World& world = GetWorld();
    const bool isEdited = world.Kind() == WorldKind::Editor || world.Kind() == WorldKind::Preview;
    return isEdited ? tickedSeconds_ : world.Clock().GameTimeSeconds();
}

#if ROCKS_WITH_EDITOR_DATA
Result<void> SkeletalMeshComponent::AdvanceInEditor(double deltaSeconds) noexcept {
    if (!HasWorld() || !IsRegistered()) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    World& world = GetWorld();
    if (world.Kind() != WorldKind::Editor && world.Kind() != WorldKind::Preview) {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    if (!math::IsFinite(deltaSeconds) || deltaSeconds < 0.0) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (IsAdvancingAnimation() || isAdvancingInEditor_) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    // pose 확정 알림의 처리기가 다시 부르지 못하게 한다.
    isAdvancingInEditor_ = true;
    // 이벤트의 처리기가 Tick에서와 같은 문맥에서 돈다.
    ObjectAccessScope scope(world.Access());
    // 앞의 Tick이 end physics로 미룬 마무리다.
    if (poseFinalizeDeferred_) {
        FinalizeDeferredPose();
    }

    TickContext context;
    context.deltaSeconds = deltaSeconds;
    context.unscaledDeltaSeconds = deltaSeconds;
    context.frameIndex = world.LastStep().frameIndex;
    TickSkeletalPose(context);
    // 재생하는 것이 없거나 평가가 실패한 프레임에도 덮는다.
    ShowDebugCurves();
    ApplyMorphTargets(context.frameIndex);
    isAdvancingInEditor_ = false;
    return Result<void>::Success();
}

Result<void> SkeletalMeshComponent::DebugRestartAnimation(SkeletalMeshGraphRole role) noexcept {
    // 애니메이션을 끄면 멈춘 인스턴스가 남아 있다. 멈추기만 하고 다시 시작하지 못한다.
    if (!enableAnimation_ || FindRunning(role) == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    if (IsAdvancingAnimation() || isAdvancingInEditor_) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    // pose 확정 알림의 처리기가 다시 부르지 못하게 한다.
    isAdvancingInEditor_ = true;
    ObjectAccessScope scope(GetWorld().Access());
    const bool isMain = role == SkeletalMeshGraphRole::Main;
    SkeletalMeshGraphPlayback& playback = isMain ? *graphPlayback_ : postProcess_->playback;
    playback.ForgetTransitionRequests();
    // 새 판을 받을 때처럼 자료와 준 값, 고른 레이어는 남는다. 구간의 끝을 받은 처리기가 그래프를
    // 바꾸면 아래의 시작은 그때의 상태를 따른다.
    if (isMain) {
        ForgetInertialPose();
        const SkeletalMeshAnimationSource previous = AnimationSource();
        playback.Stop();
        EndClipEvents(previous, clipEvents_, true);
        StartAnimationGraph();
    } else {
        // 구간의 끝은 StartPostProcess가 낸다.
        StopPostProcess();
        StartPostProcess();
    }

    isAdvancingInEditor_ = false;
    const ErrorCode error = playback.StartError();
    return error == ErrorCode::None ? Result<void>::Success() : Result<void>::Failure(error);
}

SkeletalMeshGraphPlayback* SkeletalMeshComponent::FindDebugged(Name path) const noexcept {
    NamePool* const names = AnimationNames();
    const bool isPostProcess =
        IsPostProcessPath(path) ||
        (names != nullptr && skeletal_mesh_animation_debug::IsPostProcessRoot(*names, path));
    const SkeletalMeshGraphRole role =
        isPostProcess ? SkeletalMeshGraphRole::PostProcess : SkeletalMeshGraphRole::Main;
    if (FindRunning(role) == nullptr) {
        return nullptr;
    }

    return isPostProcess ? &postProcess_->playback : graphPlayback_.Get();
}

AnimationLayerState SkeletalMeshComponent::DebugAnimationLayer(Name path) const noexcept {
    // 후처리가 없는 컴포넌트에서 후처리의 경로를 물으면 주 그래프에 그런 노드가 없다고 답한다.
    const SkeletalMeshGraphPlayback* const playback = FindPlayback(path);
    return playback != nullptr ? playback->DebugLayer(path) : AnimationLayerState{};
}

Result<bool>
SkeletalMeshComponent::DebugCapturePoses(SkeletalMeshGraphRole role,
                                         Span<const AnimationPoseCaptureKey> keys) noexcept {
    if (FindRunning(role) == nullptr) {
        return Result<bool>::Failure(ErrorCode::NotReady);
    }

    SkeletalMeshGraphPlayback& playback =
        role == SkeletalMeshGraphRole::Main ? *graphPlayback_ : postProcess_->playback;
    return playback.Instance().DebugCapturePoses(keys);
}

const AnimationCapturedPose*
SkeletalMeshComponent::DebugCapturedPose(SkeletalMeshGraphRole role,
                                         const AnimationPoseCaptureKey& key) const noexcept {
    const SkeletalMeshGraphPlayback* const playback = FindRunning(role);
    return playback != nullptr ? playback->Instance().DebugCapturedPose(key) : nullptr;
}

Result<void> SkeletalMeshComponent::DebugSetAnimationState(Name machine, Name state) noexcept {
    SkeletalMeshGraphPlayback* const playback = FindDebugged(machine);
    return playback != nullptr ? playback->Instance().DebugSetState(machine, state)
                               : Result<void>::Failure(ErrorCode::NotReady);
}

Result<void> SkeletalMeshComponent::DebugSetPlaybackPosition(Name graph, const ContentHash& program,
                                                             uint32 node,
                                                             double position) noexcept {
    SkeletalMeshGraphPlayback* const playback = FindDebugged(graph);
    return playback != nullptr
               ? playback->Instance().DebugSetPlaybackPosition(graph, program, node, position)
               : Result<void>::Failure(ErrorCode::NotReady);
}
#endif

} // namespace rocks
