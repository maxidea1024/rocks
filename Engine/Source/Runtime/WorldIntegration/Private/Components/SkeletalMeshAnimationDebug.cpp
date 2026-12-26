#include "SkeletalMeshAnimationCompositions.h"
#include "SkeletalMeshGraphPlayback.h"
#include "SkeletalMeshPostProcess.h"

#include <AnimationGraph/AnimationGraphInstance.h>
#include <AnimationGraph/Trace/AnimationGraphTrace.h>
#include <Core/Math/MathUtility.h>
#include <Object/ObjectAccessContext.h>
#include <World/World.h>
#include <WorldIntegration/Components/SkeletalMeshComponent.h>

// 편집기가 재생을 진행하고, 들여다보고, 바꾸는
// 부분이다(Docs/Design/AnimationGraph 21.5.2절, 21.7절).
namespace rocks {

const SkeletalMeshGraphPlayback*
SkeletalMeshComponent::FindRunning(SkeletalMeshGraphRole role) const noexcept {
    if (role == SkeletalMeshGraphRole::Main) {
        return IsAnimationGraphPlaying() ? graphPlayback_.Get() : nullptr;
    }

    return IsPostProcessPlaying() && AllowsPostProcessLod() ? &postProcess_->playback : nullptr;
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

    if (IsAdvancingAnimation()) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    // 이벤트의 처리기가 Tick에서와 같은 문맥에서 돈다.
    ObjectAccessScope scope(world.Access());
    TickContext context;
    context.deltaSeconds = deltaSeconds;
    context.unscaledDeltaSeconds = deltaSeconds;
    context.frameIndex = world.LastStep().frameIndex;
    TickSkeletalPose(context);
    RefreshMorphTargets();
    return Result<void>::Success();
}

Result<void> SkeletalMeshComponent::DebugSetAnimationState(Name machine, Name state) noexcept {
    SkeletalMeshGraphPlayback* const playback = FindPlayback(machine);
    if (playback == nullptr || !playback->IsPlaying()) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    return playback->Instance().DebugSetState(machine, state);
}

Result<void> SkeletalMeshComponent::DebugSetPlaybackPosition(Name graph, const ContentHash& program,
                                                             uint32 node,
                                                             double position) noexcept {
    SkeletalMeshGraphPlayback* const playbacks[] = {
        postProcess_ ? &postProcess_->playback : nullptr, graphPlayback_.Get()};
    ErrorCode error = ErrorCode::NotReady;
    for (SkeletalMeshGraphPlayback* const playback : playbacks) {
        if (playback == nullptr || !playback->IsPlaying()) {
            continue;
        }

        if (playback->Instance().FindGraph(graph) != nullptr) {
            return playback->Instance().DebugSetPlaybackPosition(graph, program, node, position);
        }

        error = ErrorCode::NotFound;
    }

    return Result<void>::Failure(error);
}
#endif

} // namespace rocks
