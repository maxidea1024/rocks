#include "MotionWarpNoticeRecorder.h"
#include "MotionWarpingLog.h"
#include "MotionWarpingState.h"

#include <AnimationRuntime/RootMotionAccumulator.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Core/ScopeExit.h>
#include <MotionWarping/MotionWarpCompositionAnimation.h>
#include <MotionWarping/MotionWarpEvaluation.h>
#include <MotionWarping/MotionWarpWindowProblem.h>
#include <MotionWarpingWorld/MotionWarpingComponent.generated.h>
#include <MotionWarpingWorld/MotionWarpingComponent.h>
#include <World/Actor.generated.h>
#include <World/Actor.h>
#include <World/Component.generated.h>
#include <World/Movement/RootMotionModifierContext.h>
#include <World/Movement/RootMotionMove.h>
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

#include <Base/InitializerList.h>

// 한 번의 진행을 고친다(Docs/Design/MotionWarping 4.2, 4.3절).
namespace rocks {

namespace motion_warping_update {

// 높이를 쓰지 않는 이동으로 구간을 지났을 때 이만큼(cm) 넘게 어긋나면 경고한다.
constexpr double HeightTolerance = 1.0;

Transform WorldTransformOf(const SceneComponent& scene) noexcept {
    return Transform(scene.WorldQuaternion(), scene.WorldLocation(), scene.WorldScale3D());
}

// 움직이기 직전의 자리다. 재생이 여럿이면 앞의 움직임을 반영하며 나아간다.
struct Placement {
    Transform component;
    Transform actor;

    void Move(const Transform3f& motion, const RootMotionModifierContext& context) noexcept {
        RootMotionMove move = ConvertRootMotionToWorld(component, actor, motion);
        if (!context.appliesHeight) {
            move.translation = move.translation - context.up * Dot(move.translation, context.up);
        }

        // Actor가 움직이면 붙어 있는 메시도 함께 움직인다.
        const Vec3d pivot = actor.ToTransform3d().translation;
        for (Transform* placed : {&component, &actor}) {
            const Transform3d before = placed->ToTransform3d();
            const Vec3d arm = move.rotation.RotateVector(before.translation - pivot);
            *placed = Transform(move.rotation * before.rotation, pivot + move.translation + arm,
                                before.scale);
        }
    }
};

// 재생의 연결이 이 메시로 만든 것인지다. 메시를 바꾼 프레임에는 다를 수 있다.
bool FitsMesh(const AnimationCompositionRootMotionSource& source,
              const SkinnedMeshShared* mesh) noexcept {
    const Array<ClipBinding>& clips = source.binding->clips;
    return mesh != nullptr && !clips.IsEmpty() && clips[0].BoneCount() == mesh->bones.BoneCount();
}

// 움직임을 바꾸는 구간인지다. 목표가 없거나 애니메이션을 따르는 구간은 바꾸지 않는다.
bool ChangesMotion(const MotionWarpStep& step,
                   Span<const AnimationCompositionRange> ranges) noexcept {
    if (step.state.phase == MotionWarpWindowPhase::Disabled ||
        !PassesMotionWarpWindow(step.window, ranges)) {
        return false;
    }

    return step.window.scale != nullptr ||
           (step.target.exists && step.target.mode != MotionWarpTargetMode::KeepAnimation);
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

    const auto passes = [](const MotionWarpStep& step,
                           const AnimationCompositionRootMotionSource& source) noexcept {
        return step.state.phase != MotionWarpWindowPhase::Disabled &&
               PassesMotionWarpWindow(step.window, source.ranges);
    };
    if (replacesAll) {
        // 구간을 지나는 활성 재생 가운데 가장 늦게 시작한 것이 전체를 대신한다.
        for (const AnimationCompositionRootMotionSource& source : advance.sources.View()) {
            for (const MotionWarpStep& step : FindPlayback(source.handle)->steps) {
                if (source.isActive && source.handle.id > advance.replacing.id &&
                    passes(step, source)) {
                    advance.replacing = source.handle;
                }
            }
        }
    }

    bool isAnyPassing = false;
    for (const AnimationCompositionRootMotionSource& source : advance.sources.View()) {
        if (replacesAll && !(source.handle == advance.replacing)) {
            continue;
        }

        detail::MotionWarpPlayback& playback = *FindPlayback(source.handle);
        for (usize index = 0; index < playback.steps.Size(); ++index) {
            const MotionWarpStep& step = playback.steps[index];
            if (passes(step, source)) {
                isAnyPassing = true;
                playback.records[index].isStarting =
                    step.state.phase == MotionWarpWindowPhase::Waiting;
            }
        }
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

        const bool follows =
            targets_[index].follows && !targets_[index].component.Handle().IsNull();
        if (follows) {
            ReadTarget(index);
        }

        step.target.exists = true;
        step.target.follows = follows;
        step.target.mode = targets_[index].mode;
        step.target.location = targets_[index].location;
        step.target.rotation = state_->targets[index].rotation;
    }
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
            !step.window.warp->warpTranslation || step.window.warp->ignoreHeight) {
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
    motion_warping_update::Placement placement;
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

    const bool replacesAll = advance.mode == RootMotionMode::Everything;
    bool isChanged = !replacesAll;
    RootMotionAccumulator total;
    for (const AnimationCompositionRootMotionSource& source : advance.sources.View()) {
        detail::MotionWarpPlayback* const playback = FindPlayback(source.handle);
        Transform3f motion = source.motion;
        motion.translation = motion.translation * static_cast<float>(context.translationScale);
        if (playback != nullptr) {
            detail::MotionWarpNoticeRecorder recorder(*playback, state_->notices);
            playback->settledSerial = advance.serial;
            const bool isUsed = !replacesAll || source.handle == advance.replacing;
            if (!isUsed || !motion_warping_update::FitsMesh(source, advance.shared.Get())) {
                SettleMotionWarpWindows(playback->steps.View(), source.ranges, recorder);
            } else {
                ReadTargetsForWindows(*playback);
                for (const MotionWarpStep& step : playback->steps) {
                    isChanged =
                        isChanged || motion_warping_update::ChangesMotion(step, source.ranges);
                }

                const MotionWarpCompositionAnimation animation(advance.shared->bones, *source.data,
                                                               *source.binding, playback->motionEnd,
                                                               state_->boneScratch);
                MotionWarpInput input{animation, source.ranges, placement.component,
                                      placement.actor};
                input.up = context.up;
                input.appliesHeight = context.appliesHeight;
                input.translationScale = context.translationScale;
                motion = WarpRootMotion(input, playback->steps.View(), recorder);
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
            WarnMissedHeights(*playback, placement.component.ToTransform3d().translation, context);
        }
    }

    return isChanged && total.HasRootMotion() ? total.Transform() : unchanged;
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
    if (!CopyAdvance(context.provider)) {
        return unchanged;
    }

    Transform3f warped = unchanged;
    if (MarkPassingWindows()) {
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
    }

    SendNotices();
    return warped;
}

} // namespace rocks
