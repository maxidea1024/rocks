#include "MotionWarpDrawSource.h"
#include "MotionWarpNoticeRecorder.h"
#include "MotionWarpPlacement.h"
#include "MotionWarpingLog.h"
#include "MotionWarpingSettings.h"
#include "MotionWarpingState.h"

#include <AnimationRuntime/RootMotionAccumulator.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Core/ScopeExit.h>
#include <MotionWarping/MotionWarpCompositionAnimation.h>
#include <MotionWarping/MotionWarpEvaluation.h>
#include <MotionWarping/MotionWarpRuleOutcome.h>
#include <MotionWarping/MotionWarpWindowProblem.h>
#include <MotionWarpingWorld/MotionWarpingComponent.generated.h>
#include <MotionWarpingWorld/MotionWarpingComponent.h>
#include <World/Actor.generated.h>
#include <World/Actor.h>
#include <World/Component.generated.h>
#include <World/Movement/RootMotionModifierContext.h>
#include <World/Primitives/PrimitiveComponent.generated.h>
#include <World/SceneComponent.generated.h>
#include <World/SceneComponent.h>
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

// 한 번의 진행을 고친다(Docs/Design/MotionWarping 4.2, 4.3절).
namespace rocks {

bool detail::PassesOpenWindow(const MotionWarpStep& step,
                              const AnimationCompositionRootMotionSource& source) noexcept {
    return step.state.phase == MotionWarpWindowPhase::Disabled
               ? EntersMotionWarpWindow(step, source.ranges)
               : PassesMotionWarpWindow(step.window, source.ranges);
}

namespace motion_warping_update {

// 높이를 쓰지 않는 이동으로 구간을 지났을 때 이만큼(cm) 넘게 어긋나면 경고한다.
constexpr double HeightTolerance = 1.0;

Transform WorldTransformOf(const SceneComponent& scene) noexcept {
    return Transform(scene.WorldQuaternion(), scene.WorldLocation(), scene.WorldScale3D());
}

// 재생의 연결이 이 메시로 만든 것인지다. 메시를 바꾼 프레임에는 다를 수 있다.
bool FitsMesh(const AnimationCompositionRootMotionSource& source,
              const SkinnedMeshShared* mesh) noexcept {
    const Array<ClipBinding>& clips = source.binding->clips;
    return mesh != nullptr && !clips.IsEmpty() && clips[0].BoneCount() == mesh->bones.BoneCount();
}

// 구간이 높이를 목표에 맞추려 하는지다. 방향을 나눴으면 높이는 옆 방향의 빠르기를 따른다.
bool CorrectsHeight(const MotionWarpEventSettings& settings) noexcept {
    const MotionWarpPace& pace =
        settings.separatesSideways ? settings.sidewaysPace : settings.translationPace;
    return settings.warpTranslation && !settings.ignoreHeight &&
           pace.source != MotionWarpPaceSource::None;
}

} // namespace motion_warping_update

bool MotionWarpingComponent::CopyAdvance(ObjectHandle mesh) noexcept {
    detail::MotionWarpAdvance& advance = state_->advance;
    advance.Clear();
    advance.mesh = mesh;
    bool isCopied = false;
    (void)GetWorld().With<SkeletalMeshComponent>(
        mesh, [&](const SkeletalMeshComponent& value) noexcept {
            advance.shared = value.LoadedSkinnedMeshShared();
            advance.mode = value.RootMotionMode();
            advance.serial = value.RootMotionSourcesSerial();
            Result<void> copied = Result<void>::Success();
            for (const AnimationCompositionRootMotionSource& source : value.RootMotionSources()) {
                copied = EnsurePlayback(source.handle, mesh);
                if (copied) {
                    AnimationCompositionPlaySource play;
                    play.data = source.data.AsSharedPtr();
                    play.binding = source.binding.AsSharedPtr();
                    copied = advance.sources.TryAppend(source.handle, play, source.ranges,
                                                       source.isActive, source.motion);
                }

                if (!copied) {
                    Log::Warning(LogMotionWarping,
                                 "Root motion of skeletal mesh component #{Mesh} was not warped "
                                 "this frame: {Error}",
                                 mesh.slot, ErrorCodeName(copied.Error()));
                    return;
                }

                detail::MotionWarpPlayback& playback = *FindPlayback(source.handle);
                if (const auto status = value.FindAnimationComposition(source.handle)) {
                    playback.motionEnd = FindMotionWarpMotionEnd(
                        *source.data,
                        static_cast<double>(source.data->rateScale) *
                            static_cast<double>(status->playRate) *
                            static_cast<double>(value.GlobalAnimRateScale()),
                        status->autoBlendOut);
                } else if (!playback.data) {
                    playback.motionEnd = source.data->length;
                }

                if (!playback.data) {
                    playback.data = source.data.AsSharedPtr();
                    CollectWindows(playback);
                }
            }

            isCopied = true;
        });
    return isCopied;
}

bool MotionWarpingComponent::MarkPassingWindows() noexcept {
    detail::MotionWarpAdvance& advance = state_->advance;
    const bool replacesAll = advance.mode == RootMotionMode::Everything;
    if (!replacesAll && advance.mode != RootMotionMode::AnimationCompositionsOnly) {
        return false;
    }

    // 재생의 자리를 옮겨 벗어난 구간을 먼저 끝낸다. 같은 구간에 다시 들어서면 새로 시작하는 것으로
    // 보인다.
    for (const AnimationCompositionRootMotionSource& source : advance.sources.View()) {
        detail::MotionWarpPlayback& playback = *FindPlayback(source.handle);
        if (!source.ranges.IsEmpty()) {
            AnimationCompositionRange here;
            here.begin = source.ranges[0].begin;
            here.end = here.begin;
            detail::MotionWarpNoticeRecorder recorder(playback, state_->notices);
            SettleMotionWarpWindows(playback.steps.View(),
                                    Span<const AnimationCompositionRange>(&here, 1), recorder);
        }
    }

    if (replacesAll) {
        // 구간을 지나는 활성 재생 가운데 가장 늦게 시작한 것이 전체를 대신한다.
        for (const AnimationCompositionRootMotionSource& source : advance.sources.View()) {
            for (const MotionWarpStep& step : FindPlayback(source.handle)->steps) {
                if (source.isActive && source.handle.id > advance.replacing.id &&
                    detail::PassesOpenWindow(step, source)) {
                    advance.replacing = source.handle;
                }
            }
        }
    }

    bool isAnyPassing = false;
    bool isAnyStarting = false;
    for (const AnimationCompositionRootMotionSource& source : advance.sources.View()) {
        if (replacesAll && !(source.handle == advance.replacing)) {
            continue;
        }

        detail::MotionWarpPlayback& playback = *FindPlayback(source.handle);
        for (usize index = 0; index < playback.steps.Size(); ++index) {
            const MotionWarpStep& step = playback.steps[index];
            if (detail::PassesOpenWindow(step, source)) {
                isAnyPassing = true;
                const bool isStarting = step.state.phase == MotionWarpWindowPhase::Waiting;
                playback.records[index].isStarting = isStarting;
                isAnyStarting = isAnyStarting || isStarting;
            }
        }
    }

    if (isAnyStarting) {
        // 목표를 다른 것에 옮겨 붙였을 수 있다.
        UpdateTargetEdges();
    }

    return isAnyPassing;
}

void MotionWarpingComponent::ClearStartingMarks() noexcept {
    for (detail::MotionWarpPlayback& playback : state_->playbacks) {
        for (detail::MotionWarpWindowRecord& record : playback.records) {
            record.isStarting = false;
        }
    }
}

void MotionWarpingComponent::SettleAdvance() noexcept {
    for (const AnimationCompositionRootMotionSource& source : state_->advance.sources.View()) {
        if (detail::MotionWarpPlayback* const playback = FindPlayback(source.handle)) {
            detail::MotionWarpNoticeRecorder recorder(*playback, state_->notices);
            SettleMotionWarpWindows(playback->steps.View(), source.ranges, recorder);
            playback->settledSerial = state_->advance.serial;
            playback->isWaitingForMove = false;
        }
    }
}

void MotionWarpingComponent::ReadTargetsForWindows(detail::MotionWarpPlayback& playback) noexcept {
    for (MotionWarpStep& step : playback.steps) {
        step.target = {};
        const usize index =
            step.window.warp != nullptr ? TargetIndex(step.window.warp->target) : targets_.Size();
        if (index == targets_.Size()) {
            continue;
        }

        const bool follows = IsFollowing(targets_[index]);
        if (follows) {
            ReadTarget(index);
        }

        const detail::MotionWarpTargetState& state = state_->targets[index];
        step.target.exists = true;
        step.target.follows = follows || state.hasJustStopped;
        step.target.disablesEntry = state.disablesWindows;
        step.target.mode = StricterMotionWarpMode(targets_[index].mode, state.ruleMode);
        step.target.location = targets_[index].location;
        step.target.rotation = state.rotation;
    }
}

bool MotionWarpingComponent::IsWarped(
    const AnimationCompositionRootMotionSource& source) const noexcept {
    const detail::MotionWarpAdvance& advance = state_->advance;
    const bool isUsed =
        advance.mode != RootMotionMode::Everything || source.handle == advance.replacing;
    return isUsed && motion_warping_update::FitsMesh(source, advance.shared.Get());
}

void MotionWarpingComponent::WarnMissedHeights(detail::MotionWarpPlayback& playback,
                                               const Vec3d& mesh,
                                               const RootMotionModifierContext& context) noexcept {
    for (usize index = 0; index < playback.steps.Size(); ++index) {
        const MotionWarpStep& step = playback.steps[index];
        detail::MotionWarpWindowRecord& record = playback.records[index];
        const bool isReached = record.isReached;
        record.isReached = false;
        if (!isReached || context.appliesHeight || record.warnedHeight || !step.goal ||
            !motion_warping_update::CorrectsHeight(*step.window.warp)) {
            continue;
        }

        const double missed = Dot(step.goal->location - mesh, context.up);
        if (math::Abs(missed) > motion_warping_update::HeightTolerance) {
            record.warnedHeight = true;
            Log::Warning(
                LogMotionWarping,
                "The warp window {Start}s-{End}s on skeletal mesh component #{Mesh} ended "
                "{Distance}cm away from the height of its target because the movement mode "
                "does not use the height of root motion",
                step.window.start, step.window.end, playback.mesh.slot, math::Abs(missed));
        }
    }
}

Transform3f MotionWarpingComponent::WarpAdvance(const RootMotionModifierContext& context,
                                                const Transform3f& unchanged) noexcept {
    World& world = GetWorld();
    detail::MotionWarpPlacement placement;
    ObjectHandle root;
    (void)world.With<Actor>(GetOwner(),
                            [&](const Actor& actor) noexcept { root = actor.RootComponent(); });
    const auto readsTransform = [&](ObjectHandle scene, Transform& out) noexcept {
        return world
            .With<SceneComponent>(scene,
                                  [&](const SceneComponent& value) noexcept {
                                      out = motion_warping_update::WorldTransformOf(value);
                                  })
            .IsOk();
    };
    const detail::MotionWarpAdvance& advance = state_->advance;
    if (!readsTransform(advance.mesh, placement.component) ||
        !readsTransform(root, placement.actor)) {
        SettleAdvance();
        return unchanged;
    }

    const detail::MotionWarpPlacement before = placement;
    // 규칙이 이번에 끄는 구간의 경로도 앞 진행에서 이어진다.
    const bool startsPath = !IsAnyWindowOpen();
    ApplyTargetRules(placement.actor, context.up);
    const bool replacesAll = advance.mode == RootMotionMode::Everything;
    // 바꾼 재생이 없으면 받은 움직임을 그대로 돌려준다. 구간의 경계에서 나눠 뽑은 것을 다시 이으면
    // 반올림이 달라진다.
    bool isChanged = false;
    RootMotionAccumulator total;
    for (const AnimationCompositionRootMotionSource& source : advance.sources.View()) {
        detail::MotionWarpPlayback* const playback = FindPlayback(source.handle);
        Transform3f motion = source.motion;
        motion.translation = motion.translation * static_cast<float>(context.translationScale);
        if (playback != nullptr) {
            detail::MotionWarpNoticeRecorder recorder(*playback, state_->notices);
            playback->settledSerial = advance.serial;
            playback->isWaitingForMove = false;
            const bool isUsed = !replacesAll || source.handle == advance.replacing;
            if (!IsWarped(source)) {
                SettleMotionWarpWindows(playback->steps.View(), source.ranges, recorder);
            } else {
                ReadTargetsForWindows(*playback);
                const MotionWarpCompositionAnimation animation(advance.shared->bones, *source.data,
                                                               *source.binding, playback->motionEnd,
                                                               state_->boneScratch);
                MotionWarpInput input{animation, source.ranges, placement.component,
                                      placement.actor};
                input.up = context.up;
                input.appliesHeight = context.appliesHeight;
                input.translationScale = context.translationScale;
                const Transform3f warped = WarpRootMotion(input, playback->steps.View(), recorder);
                bool isSourceChanged = false;
                for (const MotionWarpStep& step : playback->steps) {
                    isSourceChanged = isSourceChanged || step.changesMotion;
                }

                motion = isSourceChanged ? warped : motion;
                isChanged = isChanged || isSourceChanged;
            }

            if (!isUsed) {
                continue;
            }
        } else if (replacesAll) {
            continue;
        }

        placement.Move(motion, context);
        total.Accumulate(motion);
        if (playback != nullptr) {
            WarnMissedHeights(*playback, placement.MeshLocation(), context);
        }
    }

    const Transform3f warped = isChanged && total.HasRootMotion() ? total.Transform() : unchanged;
    if (IsDrawingWarps()) {
        drawing_->BeginAdvance(before, unchanged, warped, context, startsPath);
        DrawTargets(context);
    }

    return warped;
}

bool MotionWarpingComponent::IsAnyWindowOpen() noexcept {
    for (const AnimationCompositionRootMotionSource& source : state_->advance.sources.View()) {
        const detail::MotionWarpPlayback* const playback = FindPlayback(source.handle);
        if (playback == nullptr) {
            continue;
        }

        for (const MotionWarpStep& step : playback->steps) {
            if (step.state.phase != MotionWarpWindowPhase::Waiting &&
                step.state.phase != MotionWarpWindowPhase::Disabled) {
                return true;
            }
        }
    }

    return false;
}

void MotionWarpingComponent::DrawTargets(const RootMotionModifierContext& context) noexcept {
    const detail::MotionWarpAdvance& advance = state_->advance;
    for (const AnimationCompositionRootMotionSource& source : advance.sources.View()) {
        const detail::MotionWarpPlayback* const playback = FindPlayback(source.handle);
        // 대신한 재생이 따로 있으면 다른 재생은 이번에 맞추지 않았다.
        const bool isUsed =
            advance.mode != RootMotionMode::Everything || source.handle == advance.replacing;
        if (playback == nullptr || !isUsed) {
            continue;
        }

        for (const MotionWarpStep& step : playback->steps) {
            const MotionWarpEventSettings* const settings = step.window.warp;
            if (settings == nullptr || step.state.phase == MotionWarpWindowPhase::Waiting ||
                step.state.phase == MotionWarpWindowPhase::Disabled) {
                continue;
            }

            detail::MotionWarpDrawnTarget target;
            target.name = settings->target;
            target.phase = step.state.phase;
            if (const usize index = TargetIndex(settings->target); index < targets_.Size()) {
                target.isPausedByRule =
                    state_->targets[index].ruleMode != MotionWarpTargetMode::Warp;
            }

            target.mesh = playback->mesh;
            target.location = step.target.location;
            target.rotation = step.target.rotation;
            if (settings->warpTranslation && step.goal) {
                target.goal = step.goal->location;
            }

            if (settings->ignoreHeight || !context.appliesHeight) {
                target.ignoredHeight = context.up;
            }

            drawing_->AddTarget(target);
        }
    }
}

Transform3f MotionWarpingComponent::ModifyRootMotion(const RootMotionModifierContext& context,
                                                     const Transform3f& motion) noexcept {
    Transform3f unchanged = motion;
    unchanged.translation = motion.translation * static_cast<float>(context.translationScale);
    if (auto ensured = EnsureState(); !ensured) {
        return unchanged;
    }

    if (state_->isModifying) {
        Log::Warning(LogMotionWarping,
                     "Root motion of motion warping component #{Component} was not warped because "
                     "it was requested inside a warp event handler",
                     Handle().slot);
        return unchanged;
    }

    state_->isModifying = true;
    ROCKS_ON_SCOPE_EXIT {
        state_->advance.Clear();
        state_->isModifying = false;
    };
    for (detail::MotionWarpTargetRule& rule : state_->rules) {
        rule.wasMet = rule.isMet;
        rule.isMet = false;
    }

    if (!CopyAdvance(context.provider)) {
        return unchanged;
    }

    Transform3f warped = unchanged;
    if (IsMotionWarpingEnabled() && MarkPassingWindows()) {
        World& world = GetWorld();
        beforeUpdate.Broadcast(EventContext{world.Objects(), world.Access(), Handle()},
                               WeakObjectRef<MotionWarpingComponent>(Handle()));
        ClearStartingMarks();
        // 처리기가 이 컴포넌트를 끄거나 없앴으면 재생의 기록도 없다.
        if (!HasWorld() || !IsRegistered() || !IsEnabled() ||
            GetState() == ComponentState::PendingDestroy) {
            SettleAdvance();
        } else {
            warped = WarpAdvance(context, unchanged);
        }
    } else {
        SettleAdvance();
        if (drawing_) {
            drawing_->EndPath();
        }
    }

    SendNotices();
    return warped;
}

} // namespace rocks
