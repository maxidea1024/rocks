#include "MotionWarpNoticeRecorder.h"
#include "MotionWarpingLog.h"
#include "MotionWarpingState.h"

#include <AnimationRuntime/Composition/AnimationCompositionBlendPhase.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <MotionWarping/CollectMotionWarpWindows.h>
#include <MotionWarping/MotionWarpEvaluation.h>
#include <MotionWarping/MotionWarpSettingsProblem.h>
#include <MotionWarping/MotionWarpWindowProblem.h>
#include <MotionWarpingWorld/MotionWarpingComponent.generated.h>
#include <MotionWarpingWorld/MotionWarpingComponent.h>
#include <World/Actor.generated.h>
#include <World/Actor.h>
#include <World/Component.generated.h>
#include <World/Primitives/PrimitiveComponent.generated.h>
#include <World/SceneComponent.generated.h>
#include <World/World.h>
#include <WorldIntegration/Components/AnimationMode.generated.h>
#include <WorldIntegration/Components/ComponentMovers.h>
#include <WorldIntegration/Components/KinematicBonesUpdateToPhysics.generated.h>
#include <WorldIntegration/Components/MeshComponent.generated.h>
#include <WorldIntegration/Components/PhysicsTransformUpdateMode.generated.h>
#include <WorldIntegration/Components/SkeletalMeshComponent.generated.h>
#include <WorldIntegration/Components/SkeletalMeshComponent.h>
#include <WorldIntegration/Components/SkinCacheUsage.generated.h>
#include <WorldIntegration/Components/SkinnedMeshComponent.generated.h>
#include <WorldIntegration/Components/VisibilityBasedPoseTick.generated.h>

#include <Base/InitializerList.h>

// 재생과 구간의 목록, 끊긴 재생을 알아채는 Tick이다(Docs/Design/MotionWarping 4.3절).
namespace rocks {

namespace motion_warping_playbacks {

const char* DescribeProblem(MotionWarpWindowProblem problem) noexcept {
    switch (problem) {
    case MotionWarpWindowProblem::None:
        break;
    case MotionWarpWindowProblem::NoRootMotion:
        return "root motion is not enabled on the animation it passes";
    case MotionWarpWindowProblem::EndsAfterMotion:
        return "it ends after the root motion stops at the blend out";
    }

    return "";
}

// 재생을 살필 때 메시에서 읽는 것이다.
struct PlaybackView {
    // 재생이 메시에 남아 있다. 블렌드 아웃 중이어도 그렇다.
    bool exists = false;
    // 재생이 아직 활성이다(로드를 기다리는 것도).
    bool isActive = false;
    bool isLoading = false;
    // 이동 쪽이 아직 가져가지 않은 움직임이 있다.
    bool isPending = false;
    float position = 0.0f;
};

} // namespace motion_warping_playbacks

detail::MotionWarpPlayback*
MotionWarpingComponent::FindPlayback(AnimationCompositionHandle handle) noexcept {
    for (detail::MotionWarpPlayback& playback : state_->playbacks) {
        if (playback.handle == handle) {
            return &playback;
        }
    }

    return nullptr;
}

Result<void> MotionWarpingComponent::EnsurePlayback(AnimationCompositionHandle handle,
                                                    ObjectHandle mesh) noexcept {
    if (FindPlayback(handle) != nullptr) {
        return Result<void>::Success();
    }

    detail::MotionWarpPlayback playback(*allocator_);
    playback.handle = handle;
    playback.mesh = mesh;
    if (auto added = state_->playbacks.TryPushBack(Move(playback)); !added) {
        return added;
    }

    FollowTicks(mesh);
    // 목표를 준 뒤에 이동 컴포넌트를 더했을 수 있다.
    UpdateTargetEdges();
    return SetTickEnabled(true);
}

void MotionWarpingComponent::CollectWindows(detail::MotionWarpPlayback& playback) noexcept {
    Array<MotionWarpWindow> windows(*allocator_);
    Array<MotionWarpStep> steps(*allocator_);
    Array<detail::MotionWarpWindowRecord> records(*allocator_);
    const auto collect = [&]() noexcept -> Result<void> {
        if (auto found = CollectMotionWarpWindows(*playback.data, usesClipWindows, windows);
            !found) {
            return found;
        }

        const usize count = windows.Size() + playback.steps.Size();
        if (auto reserved = steps.TryReserve(count); !reserved) {
            return reserved;
        }

        return records.TryReserve(count);
    };
    if (auto collected = collect(); !collected) {
        Log::Warning(LogMotionWarping,
                     "The warp windows of a composition on skeletal mesh component #{Mesh} are not "
                     "used: {Error}",
                     playback.mesh.slot, ErrorCodeName(collected.Error()));
        return;
    }

    for (const MotionWarpWindow& window : windows) {
        const MotionWarpWindowProblem problem =
            FindMotionWarpWindowProblem(*playback.data, window, playback.motionEnd);
        if (problem != MotionWarpWindowProblem::None) {
            Log::Warning(LogMotionWarping,
                         "The warp window {Start}s-{End}s of a composition on skeletal mesh "
                         "component #{Mesh} does not reach its target: {Reason}",
                         window.start, window.end, playback.mesh.slot,
                         motion_warping_playbacks::DescribeProblem(problem));
        }

        MotionWarpStep step;
        step.window = window;
        (void)steps.TryPushBack(step);
        (void)records.TryPushBack(detail::MotionWarpWindowRecord());
    }

    // 로드를 기다리는 동안 코드로 더한 구간이 뒤에 온다.
    for (usize index = 0; index < playback.steps.Size(); ++index) {
        (void)steps.TryPushBack(playback.steps[index]);
        (void)records.TryPushBack(Move(playback.records[index]));
    }

    playback.steps = Move(steps);
    playback.records = Move(records);
}

void MotionWarpingComponent::FollowTicks(ObjectHandle mesh) noexcept {
    World& world = GetWorld();
    ObjectHandle root;
    (void)world.With<Actor>(GetOwner(),
                            [&](const Actor& actor) noexcept { root = actor.RootComponent(); });
    Array<ObjectHandle> leaders(*allocator_);
    // 실패하면 끊긴 재생을 한 프레임 늦게 알아챌 뿐이다.
    (void)leaders.TryPushBack(mesh);
    (void)CollectComponentMovers(world, root, leaders);
    for (const ObjectHandle leader : leaders) {
        bool isFollowed = false;
        for (const ObjectHandle followed : state_->followed) {
            isFollowed = isFollowed || followed == leader;
        }

        if (!isFollowed && state_->followed.TryPushBack(leader)) {
            (void)world.AddTickPrerequisite({Handle()}, {leader}, TickEdgeSource::Framework);
        }
    }
}

Result<void>
MotionWarpingComponent::CopyActiveWindows(Array<MotionWarpWindowInfo>& out) const noexcept {
    if (!state_) {
        return Result<void>::Success();
    }

    const usize before = out.Size();
    for (const detail::MotionWarpPlayback& playback : state_->playbacks) {
        for (usize index = 0; index < playback.steps.Size(); ++index) {
            if (playback.steps[index].state.phase == MotionWarpWindowPhase::Waiting &&
                !playback.records[index].isStarting) {
                continue;
            }

            if (auto added = out.TryPushBack(detail::DescribeMotionWarpWindow(playback, index));
                !added) {
                (void)out.TryResize(before);
                return added;
            }
        }
    }

    return Result<void>::Success();
}

bool MotionWarpingComponent::IsInWindow(Name name) const noexcept {
    if (!state_ || name.IsNone()) {
        return false;
    }

    for (const detail::MotionWarpPlayback& playback : state_->playbacks) {
        for (usize index = 0; index < playback.steps.Size(); ++index) {
            const MotionWarpStep& step = playback.steps[index];
            const bool isPassing = step.state.phase != MotionWarpWindowPhase::Waiting ||
                                   playback.records[index].isStarting;
            if (isPassing && step.state.phase != MotionWarpWindowPhase::Disabled &&
                step.window.warp != nullptr && step.window.warp->target == name) {
                return true;
            }
        }
    }

    return false;
}

void MotionWarpingComponent::DisableActiveWindows() noexcept {
    if (!state_) {
        return;
    }

    for (detail::MotionWarpPlayback& playback : state_->playbacks) {
        detail::MotionWarpNoticeRecorder recorder(playback, state_->notices);
        for (uint32 index = 0; index < playback.steps.Size(); ++index) {
            if (playback.steps[index].state.phase == MotionWarpWindowPhase::Waiting) {
                // 아직 시작을 알리지 않은 구간은 끝도 알리지 않는다.
                if (playback.records[index].isStarting) {
                    DisableMotionWarpWindowAhead(playback.steps[index]);
                }
            } else {
                DisableMotionWarpWindow(playback.steps.View(), index, recorder);
            }
        }
    }

    SendNotices();
}

Result<ObjectHandle>
MotionWarpingComponent::FindPlayingMesh(AnimationCompositionHandle handle) const noexcept {
    ObjectHandle found;
    if (HasWorld() && !handle.IsNull()) {
        World& world = GetWorld();
        (void)world.With<Actor>(GetOwner(), [&](const Actor& actor) noexcept {
            for (const ObjectHandle component : actor.Components()) {
                (void)world.With<SkeletalMeshComponent>(
                    component, [&](const SkeletalMeshComponent& mesh) noexcept {
                        if (mesh.GetState() != ComponentState::PendingDestroy &&
                            mesh.FindAnimationComposition(handle)) {
                            found = component;
                        }
                    });
            }
        });
    }

    return found.IsNull() ? Result<ObjectHandle>::Failure(ErrorCode::StaleHandle)
                          : Result<ObjectHandle>::Success(found);
}

Result<detail::MotionWarpPlayback*>
MotionWarpingComponent::PrepareWindow(AnimationCompositionHandle handle, float start,
                                      float end) noexcept {
    using Prepared = Result<detail::MotionWarpPlayback*>;
    if (!math::IsFinite(start) || !math::IsFinite(end) || !(start >= 0.0f) || !(start < end)) {
        return Prepared::Failure(ErrorCode::InvalidArgument);
    }

    const auto mesh = FindPlayingMesh(handle);
    if (!mesh) {
        return Prepared::Failure(mesh.Error());
    }

    if (!IsRegistered() || !IsEnabled()) {
        return Prepared::Failure(ErrorCode::InvalidArgument);
    }

    if (auto ensured = EnsureState(); !ensured) {
        return Prepared::Failure(ensured.Error());
    }

    if (auto ensured = EnsurePlayback(handle, mesh.Value()); !ensured) {
        return Prepared::Failure(ensured.Error());
    }

    detail::MotionWarpPlayback* const playback = FindPlayback(handle);
    const usize count = playback->steps.Size() + 1;
    if (auto reserved = playback->steps.TryReserve(count); !reserved) {
        return Prepared::Failure(reserved.Error());
    }

    if (auto reserved = playback->records.TryReserve(count); !reserved) {
        return Prepared::Failure(reserved.Error());
    }

    return Prepared::Success(playback);
}

Result<void> MotionWarpingComponent::AddWindow(AnimationCompositionHandle handle, float start,
                                               float end,
                                               MotionWarpEventSettings&& settings) noexcept {
    if (FindMotionWarpSettingsProblem(settings, nullptr) != nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto owned = UniquePtr<MotionWarpEventSettings>::TryMake(*allocator_, Move(settings));
    if (!owned) {
        return Result<void>::Failure(owned.Error());
    }

    const auto playback = PrepareWindow(handle, start, end);
    if (!playback) {
        return Result<void>::Failure(playback.Error());
    }

    MotionWarpStep step;
    step.window.start = start;
    step.window.end = end;
    detail::MotionWarpWindowRecord record;
    record.warp = Move(owned.Value());
    step.window.warp = record.warp.Get();
    (void)playback.Value()->steps.TryPushBack(step);
    (void)playback.Value()->records.TryPushBack(Move(record));
    return Result<void>::Success();
}

Result<void>
MotionWarpingComponent::AddWindow(AnimationCompositionHandle handle, float start, float end,
                                  const RootMotionScaleEventSettings& settings) noexcept {
    if (FindMotionWarpSettingsProblem(settings) != nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto owned = UniquePtr<RootMotionScaleEventSettings>::TryMake(*allocator_, settings);
    if (!owned) {
        return Result<void>::Failure(owned.Error());
    }

    const auto playback = PrepareWindow(handle, start, end);
    if (!playback) {
        return Result<void>::Failure(playback.Error());
    }

    MotionWarpStep step;
    step.window.start = start;
    step.window.end = end;
    detail::MotionWarpWindowRecord record;
    record.scale = Move(owned.Value());
    step.window.scale = record.scale.Get();
    (void)playback.Value()->steps.TryPushBack(step);
    (void)playback.Value()->records.TryPushBack(Move(record));
    return Result<void>::Success();
}

void MotionWarpingComponent::InterruptAll() noexcept {
    if (!state_) {
        return;
    }

    for (detail::MotionWarpPlayback& playback : state_->playbacks) {
        detail::MotionWarpNoticeRecorder recorder(playback, state_->notices);
        InterruptMotionWarpWindows(playback.steps.View(), recorder);
    }

    state_->playbacks.Clear();
    (void)SetTickEnabled(false);
    SendNotices();
}

bool MotionWarpingComponent::SettlePlayback(detail::MotionWarpPlayback& playback) noexcept {
    motion_warping_playbacks::PlaybackView view;
    detail::MotionWarpNoticeRecorder recorder(playback, state_->notices);
    (void)GetWorld().With<SkeletalMeshComponent>(
        playback.mesh, [&](const SkeletalMeshComponent& mesh) noexcept {
            // 없앤 메시는 프레임이 끝날 때까지 등록되어 있다.
            if (!mesh.IsRegistered() || mesh.GetState() == ComponentState::PendingDestroy) {
                return;
            }

            // 이동이 멈춰 있으면 메시가 프레임마다 앞의 움직임을 버리고 새것을 갖는다. 두
            // 번째부터는 기다리지 않는다.
            const bool hasPending = mesh.HasPendingRootMotion();
            playback.isWaitingForMove = playback.isWaitingForMove && hasPending;
            view.isPending = hasPending && !playback.isWaitingForMove;
            const auto status = mesh.FindAnimationComposition(playback.handle);
            if (status) {
                view.exists = true;
                view.isActive =
                    status->loading || status->phase == AnimationCompositionBlendPhase::In;
                view.isLoading = status->loading;
                view.position = status->position;
            }

            // 이동이 움직임을 버린 진행이다. 고친 진행의 번호는 이미 적혀 있다.
            if (view.isPending || mesh.RootMotionSourcesSerial() == playback.settledSerial) {
                return;
            }

            playback.settledSerial = mesh.RootMotionSourcesSerial();
            for (const AnimationCompositionRootMotionSource& source : mesh.RootMotionSources()) {
                if (source.handle == playback.handle) {
                    SettleMotionWarpWindows(playback.steps.View(), source.ranges, recorder);
                }
            }
        });
    if (view.isPending) {
        playback.isWaitingForMove = true;
        return false; // 이동이 가져가면서 구간을 지난다
    }

    if (!view.isActive) {
        // 블렌드 아웃 중에도 메시가 이 재생의 움직임을 내놓을 수 있어 기록을 남긴다.
        InterruptMotionWarpWindows(playback.steps.View(), recorder);
        return !view.exists;
    }

    if (!view.isLoading) {
        // 움직임 없이 자리만 옮겼다.
        AnimationCompositionRange here;
        here.begin = view.position;
        here.end = view.position;
        SettleMotionWarpWindows(playback.steps.View(),
                                Span<const AnimationCompositionRange>(&here, 1), recorder);
    }

    return false;
}

void MotionWarpingComponent::OnTick(const TickContext& context) noexcept {
    (void)context;
    if (!state_) {
        return;
    }

    for (usize index = state_->playbacks.Size(); index > 0; --index) {
        if (SettlePlayback(state_->playbacks[index - 1])) {
            (void)state_->playbacks.TryRemoveAt(index - 1);
        }
    }

    if (state_->playbacks.IsEmpty()) {
        (void)SetTickEnabled(false);
    }

    SendNotices();
}

} // namespace rocks
