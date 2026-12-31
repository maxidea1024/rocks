#include "MotionWarpNoticeRecorder.h"
#include "MotionWarpingState.h"

#include <Core/Move.h>
#include <MotionWarping/MotionWarpEvaluation.h>
#include <MotionWarping/MotionWarpThreshold.h>
#include <MotionWarpingWorld/MotionWarpingComponent.generated.h>
#include <MotionWarpingWorld/MotionWarpingComponent.h>
#include <World/Component.generated.h>
#include <World/Movement/RootMotionModifierContext.h>
#include <World/SceneComponent.generated.h>
#include <World/SceneComponent.h>
#include <World/World.h>

#include <Base/InitializerList.h>

// 목표의 규칙이다(Docs/Design/MotionWarping 2.4절).
namespace rocks {

namespace motion_warping_rules {

MotionWarpThreshold ThresholdOf(const MotionWarpCondition& condition) noexcept {
    MotionWarpThreshold threshold;
    threshold.measure = condition.measure;
    threshold.comparison = condition.comparison;
    threshold.value = condition.value;
    threshold.margin = condition.margin;
    return threshold;
}

bool IsSameCondition(const MotionWarpCondition& left, const MotionWarpCondition& right) noexcept {
    return left.measure == right.measure && left.comparison == right.comparison &&
           left.value == right.value && left.margin == right.margin &&
           left.measuresComponent == right.measuresComponent &&
           left.component.Handle() == right.component.Handle();
}

bool IsSameRule(const detail::MotionWarpTargetRule& rule, Name target, MotionWarpRuleEffect effect,
                Span<const MotionWarpCondition> conditions) noexcept {
    if (rule.target != target || rule.effect != effect ||
        rule.conditions.Size() != conditions.Size()) {
        return false;
    }

    for (usize index = 0; index < conditions.Size(); ++index) {
        if (!IsSameCondition(rule.conditions[index], conditions[index])) {
            return false;
        }
    }

    return true;
}

// 조건이 재는 자리다. 컴포넌트가 사라졌으면 비어 있다.
Optional<Vec3d> MeasuredLocation(World& world, const MotionWarpCondition& condition,
                                 const Vec3d& target) noexcept {
    if (!condition.measuresComponent) {
        return target;
    }

    Optional<Vec3d> location;
    (void)world.With<SceneComponent>(
        condition.component.Handle(), [&](const SceneComponent& scene) noexcept {
            if (scene.IsRegistered() && scene.GetState() != ComponentState::PendingDestroy) {
                location = scene.WorldLocation();
            }
        });
    return location;
}

} // namespace motion_warping_rules

Result<void>
MotionWarpingComponent::AddTargetRule(Name target, MotionWarpRuleEffect effect,
                                      Span<const MotionWarpCondition> conditions) noexcept {
    using namespace motion_warping_rules;
    if (target.IsNone() || conditions.IsEmpty()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    for (const MotionWarpCondition& condition : conditions) {
        const ObjectHandle component = condition.component.Handle();
        const bool isMeasurable =
            condition.measuresComponent ? IsUsableComponent(component) : component.IsNull();
        if (!isMeasurable || !IsUsableMotionWarpThreshold(ThresholdOf(condition))) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    }

    if (auto ensured = EnsureState(); !ensured) {
        return ensured;
    }

    for (const detail::MotionWarpTargetRule& known : state_->rules) {
        if (IsSameRule(known, target, effect, conditions)) {
            return Result<void>::Success();
        }
    }

    detail::MotionWarpTargetRule rule(*allocator_);
    rule.target = target;
    rule.effect = effect;
    if (auto copied = rule.conditions.TryAppend(conditions); !copied) {
        return copied;
    }

    return state_->rules.TryPushBack(Move(rule));
}

void MotionWarpingComponent::RemoveTargetRules(Name target) noexcept {
    (void)EraseTargetRules(target);
}

bool MotionWarpingComponent::EraseTargetRules(Name target) noexcept {
    bool isAnyErased = false;
    for (usize index = state_ ? state_->rules.Size() : 0; index > 0; --index) {
        if (state_->rules[index - 1].target == target) {
            (void)state_->rules.TryRemoveAt(index - 1);
            isAnyErased = true;
        }
    }

    return isAnyErased;
}

void MotionWarpingComponent::ApplyTargetRules(const Transform& actor, const Vec3d& up) noexcept {
    for (detail::MotionWarpTargetState& state : state_->targets) {
        state.ruleMode = MotionWarpTargetMode::Warp;
        state.disablesWindows = false;
        state.hasJustStopped = false;
    }

    if (state_->rules.IsEmpty()) {
        return;
    }

    // target을 쓰는, 이번 진행이 지나고 끄지 않은 구간마다 call(재생, 구간 번호)를 부른다.
    const auto visitWindows = [this](Name target, auto&& call) noexcept {
        for (const AnimationCompositionRootMotionSource& source : state_->advance.sources.View()) {
            detail::MotionWarpPlayback* const playback = FindPlayback(source.handle);
            if (playback == nullptr || !IsWarped(source)) {
                continue;
            }

            for (uint32 index = 0; index < playback->steps.Size(); ++index) {
                const MotionWarpStep& step = playback->steps[index];
                if (step.window.warp != nullptr && step.window.warp->target == target &&
                    detail::PassesOpenWindow(step, source)) {
                    call(*playback, index);
                }
            }
        }
    };

    MotionWarpViewpoint viewpoint;
    viewpoint.location = actor.ToTransform3d().translation;
    viewpoint.forward = actor.ToTransform3d().rotation.RotateVector(viewpoint.forward);
    viewpoint.up = up;
    bool isAnyStopped = false;
    for (usize index = 0; index < targets_.Size(); ++index) {
        MotionWarpTarget& target = targets_[index];
        bool isUsed = false;
        // 이미 지나던 구간이 있으면 앞 진행의 답에 이어 margin을 쓴다.
        bool isContinuing = false;
        visitWindows(target.name, [&](detail::MotionWarpPlayback& playback, uint32 step) noexcept {
            const MotionWarpWindowPhase phase = playback.steps[step].state.phase;
            isUsed = true;
            isContinuing = isContinuing || (phase != MotionWarpWindowPhase::Waiting &&
                                            phase != MotionWarpWindowPhase::Disabled);
        });
        if (!isUsed) {
            continue;
        }

        const MotionWarpRuleOutcome outcome = CheckTargetRules(index, viewpoint, isContinuing);
        detail::MotionWarpTargetState& state = state_->targets[index];
        if (outcome.stopsFollowing && target.follows) {
            state.hasJustStopped = IsFollowing(target);
            target.follows = false;
            isAnyStopped = true;
        }

        if (outcome.disablesWindows) {
            // 지나던 구간만 여기서 끈다. 이번에 들어서는 구간은 계산이 들어설 때 끈다.
            visitWindows(target.name,
                         [&](detail::MotionWarpPlayback& playback, uint32 step) noexcept {
                             detail::MotionWarpNoticeRecorder recorder(playback, state_->notices);
                             DisableMotionWarpWindow(playback.steps.View(), step, recorder);
                         });
        }

        state.disablesWindows = outcome.disablesWindows;
        state.ruleMode = outcome.mode;
    }

    if (isAnyStopped) {
        UpdateTargetEdges();
    }
}

MotionWarpRuleOutcome MotionWarpingComponent::CheckTargetRules(usize index,
                                                               const MotionWarpViewpoint& viewpoint,
                                                               bool isContinuing) noexcept {
    using namespace motion_warping_rules;
    MotionWarpRuleOutcome outcome;
    bool isRead = false;
    for (detail::MotionWarpTargetRule& rule : state_->rules) {
        if (rule.target != targets_[index].name) {
            continue;
        }

        if (!isRead && IsFollowing(targets_[index])) {
            ReadTarget(index);
            isRead = true;
        }

        const bool wasMet = isContinuing && rule.wasMet;
        rule.isMet = true;
        for (const MotionWarpCondition& condition : rule.conditions) {
            const Optional<Vec3d> location =
                MeasuredLocation(GetWorld(), condition, targets_[index].location);
            rule.isMet =
                rule.isMet && location &&
                MeetsMotionWarpThreshold(ThresholdOf(condition), viewpoint, *location, wasMet);
        }

        if (rule.isMet) {
            outcome.Add(rule.effect);
        }
    }

    return outcome;
}

} // namespace rocks
