#include "MotionWarpFrame.h"
#include "MotionWarpPiece.h"

#include <Core/Assert.h>
#include <Core/Math/MathUtility.h>
#include <MotionWarping/MotionWarpEvaluation.h>

namespace rocks {

namespace motion_warp_evaluation {

// 목표가 한 번에 이보다 멀리 옮겨지면 그 자리에서 다시 맞추기 시작한다(cm).
constexpr double TargetJump = 1.0;
// 목표가 한 번에 이보다 크게 돌아도 그렇다(도).
constexpr double TargetTurn = 1.0;

bool IsInside(const MotionWarpWindow& window, float time) noexcept {
    return time >= window.start && time < window.end;
}

bool IsPassing(const MotionWarpStep& step) noexcept {
    return step.state.phase != MotionWarpWindowPhase::Waiting && !step.state.isDisabledAhead;
}

void End(Span<MotionWarpStep> steps, uint32 index, MotionWarpWindowEnd reason,
         MotionWarpObserver& observer) noexcept {
    const bool wasDisabled = steps[index].state.phase == MotionWarpWindowPhase::Disabled;
    steps[index].state = MotionWarpWindowState();
    if (!wasDisabled) {
        observer.OnWindowEnded(index, reason);
    }
}

// range를 재생한다. 들어서기 전에 끈 구간도 지나가면 벗어날 때 다시 켜진다.
void EnterDisabledWindows(Span<MotionWarpStep> steps,
                          const AnimationCompositionRange& range) noexcept {
    for (MotionWarpStep& step : steps) {
        if (step.state.isDisabledAhead &&
            PassesMotionWarpWindow(step.window, Span<const AnimationCompositionRange>(&range, 1))) {
            step.state.isDisabledAhead = false;
        }
    }
}

// 재생이 time으로 옮겨 갔다. 벗어난 구간을 끝낸다.
void LeaveWindows(Span<MotionWarpStep> steps, float time, MotionWarpObserver& observer) noexcept {
    for (uint32 index = 0; index < steps.Size(); ++index) {
        if (IsPassing(steps[index]) && !IsInside(steps[index].window, time)) {
            End(steps, index, MotionWarpWindowEnd::Left, observer);
        }
    }
}

// time까지 앞으로 재생했다. 끝에 닿은 구간을 끝낸다.
void ReachEnds(Span<MotionWarpStep> steps, float time, MotionWarpObserver& observer) noexcept {
    for (uint32 index = 0; index < steps.Size(); ++index) {
        if (IsPassing(steps[index]) && time >= steps[index].window.end) {
            End(steps, index, MotionWarpWindowEnd::Reached, observer);
        }
    }
}

// 이 구간이 지금 회전을 정하는지다.
bool ControlsRotation(const MotionWarpStep& step, float time) noexcept {
    if (step.window.warp == nullptr || !step.window.warp->warpRotation || !IsPassing(step) ||
        !IsInside(step.window, time)) {
        return false;
    }

    return step.state.phase == MotionWarpWindowPhase::Active ||
           (step.state.phase == MotionWarpWindowPhase::Paused &&
            step.target.mode == MotionWarpTargetMode::Hold);
}

// 목표가 한 번에 옮겨지거나 돌았는지다. 따라가는 목표는 매 진행 바뀌므로 보지 않는다.
bool HasTargetJumped(const MotionWarpStep& step) noexcept {
    if (step.target.follows) {
        return false;
    }

    return Distance(step.target.location, step.state.targetLocation) > TargetJump ||
           math::RadiansToDegrees(
               AngularDistance(step.target.rotation, step.state.targetRotation)) > TargetTurn;
}

// 한 번의 진행이다.
class Evaluation {
public:
    Evaluation(const MotionWarpInput& input, Span<MotionWarpStep> steps,
               MotionWarpObserver& observer) noexcept
        : input_(input), steps_(steps), observer_(observer), frame_(input) {
    }

    Transform3f Run() noexcept {
        for (const AnimationCompositionRange& range : input_.ranges) {
            if (range.end < range.begin) {
                PlayBackward(range.begin, range.end);
            } else {
                LeaveWindows(steps_, range.begin, observer_);
                EnterDisabledWindows(steps_, range);
                PlayForward(range.begin, range.end);
            }
        }

        return frame_.Motion();
    }

private:
    // time에서 맞추기 시작한다. 이동을 나누는 방법도 여기서 정한다.
    void Restart(MotionWarpStep& step, float time) noexcept {
        step.state.startedAt = time;
        if (step.window.warp->warpTranslation) {
            step.state.followsMotion = FollowsMotion(step, input_.animation, frame_, time);
        }
    }

    void PlayBackward(float begin, float end) noexcept {
        LeaveWindows(steps_, begin, observer_);
        Transform3f motion = input_.animation.ExtractMotion(begin, end);
        motion.translation = motion.translation * static_cast<float>(input_.translationScale);
        frame_.Advance(motion);
        LeaveWindows(steps_, end, observer_);
    }

    void PlayForward(float begin, float end) noexcept {
        for (float time = begin; time < end;) {
            const float next = PreparePiece(time, end);
            frame_.Advance(Warp(time, next));
            ReachEnds(steps_, next, observer_);
            time = next;
        }
    }

    // time에서 지나는 구간의 상태를 맞추고, 조각을 끝낼 자리를 고른다.
    float PreparePiece(float time, float end) noexcept {
        float next = end;
        const auto cut = [&](float at) noexcept {
            if (at > time && at < next) {
                next = at;
            }
        };
        for (uint32 index = 0; index < steps_.Size(); ++index) {
            MotionWarpStep& step = steps_[index];
            cut(step.window.start);
            cut(step.window.end);
            if (!IsInside(step.window, time)) {
                continue;
            }

            Enter(index, time);
            if (step.window.warp != nullptr && step.window.warp->warpRotation &&
                step.state.phase == MotionWarpWindowPhase::Active) {
                cut(MotionWarpRotationDeadline(step));
            }
        }

        return next;
    }

    void Enter(uint32 index, float time) noexcept {
        MotionWarpStep& step = steps_[index];
        const MotionWarpWindowPhase before = step.state.phase;
        if (before == MotionWarpWindowPhase::Disabled) {
            return;
        }

        const bool isStarting = before == MotionWarpWindowPhase::Waiting;
        if (isStarting) {
            step.state = MotionWarpWindowState();
            if (step.window.warp != nullptr && step.target.disablesEntry) {
                step.state.phase = MotionWarpWindowPhase::Disabled;
                return;
            }

            step.state.startedAt = time;
            step.state.pointInRoot = FindPointInRoot(index);
        }

        step.state.phase = PhaseOf(step);
        if (isStarting) {
            observer_.OnWindowBegan(index);
        }

        if (step.state.phase != MotionWarpWindowPhase::Active || step.window.warp == nullptr) {
            return;
        }

        // 시작한 자리보다 앞으로 돌아왔으면 거기서 다시 시작한다.
        if (before != MotionWarpWindowPhase::Active || time < step.state.startedAt ||
            HasTargetJumped(step)) {
            Restart(step, time);
        }

        step.state.targetLocation = step.target.location;
        step.state.targetRotation = step.target.rotation;
    }

    static MotionWarpWindowPhase PhaseOf(const MotionWarpStep& step) noexcept {
        if (step.window.warp == nullptr) {
            return MotionWarpWindowPhase::Active;
        }

        if (!step.target.exists) {
            return MotionWarpWindowPhase::NoTarget;
        }

        return step.target.mode == MotionWarpTargetMode::Warp ? MotionWarpWindowPhase::Active
                                                              : MotionWarpWindowPhase::Paused;
    }

    Transform3f FindPointInRoot(uint32 index) noexcept {
        const MotionWarpWindow& window = steps_[index].window;
        if (window.warp == nullptr || window.warp->pointSource == MotionWarpPointSource::None) {
            return Transform3f::Identity();
        }

        Transform3f point = window.warp->pointTransform;
        if (window.warp->pointSource == MotionWarpPointSource::Bone) {
            const Optional<Transform3f> bone =
                input_.animation.BoneTransform(window.warp->pointBone, window.end);
            if (!bone) {
                observer_.OnPointBoneMissing(index);
                return Transform3f::Identity();
            }

            point = *bone;
        }

        // scale은 쓰지 않는다. 메시의 World scale은 자리를 구할 때 곱한다.
        const Transform3f root = input_.animation.RootTransform(window.end);
        const Quatd rootRotation = NormalizedRotation(Quatd(root.rotation));
        const Quatd rotation = rootRotation.Conjugate() * Quatd(point.rotation);
        const Vec3d offset = Vec3d(point.translation) - Vec3d(root.translation);
        return Transform3f(Quat(NormalizedRotation(rotation)),
                           Vec3(rootRotation.UnrotateVector(offset)), Vec3::One());
    }

    // begin에서 end까지 도는 회전이다. 회전을 정하는 구간 가운데 뒤의 것이 이긴다. 그 구간이 끝난
    // 뒤에는 애니메이션을 따른다. 조각은 구간에 걸치지 않으므로, end가 조각의 끝이면 이 조각의
    // 회전이고 구간의 끝이면 그때까지 돌 회전을 미리 본 것이다. 마지막 조각에서는 둘이 같다.
    Quat TurnBetween(float begin, float end) noexcept {
        MotionWarpStep* controller = nullptr;
        for (MotionWarpStep& step : steps_) {
            controller = ControlsRotation(step, begin) ? &step : controller;
        }

        if (controller == nullptr) {
            return input_.animation.ExtractMotion(begin, end).rotation;
        }

        const float windowEnd = controller->window.end;
        const float stop = math::Min(end, windowEnd);
        Quat turned = Quat::Identity();
        if (controller->state.phase == MotionWarpWindowPhase::Active) {
            const MotionWarpPiece piece{frame_, begin, stop,
                                        input_.animation.ExtractMotion(begin, stop),
                                        input_.animation.ExtractMotion(begin, windowEnd)};
            turned =
                WarpRotation(*controller, FindWantedRotation(*controller, input_, frame_), piece);
        }

        return stop < end ? turned * input_.animation.ExtractMotion(stop, end).rotation : turned;
    }

    // 한 조각의 애니메이션 움직임을 지나는 구간의 차례대로 고친다.
    Transform3f Warp(float begin, float end) noexcept {
        const Transform3f motion = input_.animation.ExtractMotion(begin, end);
        Transform3f result(TurnBetween(begin, end), motion.translation, Vec3::One());
        bool isTranslationWarped = false;
        for (MotionWarpStep& step : steps_) {
            if (!IsPassing(step) || !IsInside(step.window, begin)) {
                continue;
            }

            if (step.window.warp == nullptr) {
                if (step.state.phase == MotionWarpWindowPhase::Active) {
                    result.translation = result.translation * step.window.scale->scale;
                    step.changesMotion = true;
                }

                continue;
            }

            const MotionWarpEventSettings& settings = *step.window.warp;
            if (step.state.phase == MotionWarpWindowPhase::Paused &&
                step.target.mode == MotionWarpTargetMode::Hold) {
                result.translation = settings.warpTranslation ? Vec3() : result.translation;
                step.changesMotion = true;
                continue;
            }

            if (step.state.phase != MotionWarpWindowPhase::Active) {
                continue;
            }

            step.changesMotion = true;
            step.goal =
                FindMotionWarpGoal(step, input_, frame_, TurnBetween(begin, step.window.end));
            if (settings.warpTranslation) {
                const MotionWarpPiece piece{frame_, begin, end, motion,
                                            input_.animation.ExtractMotion(begin, step.window.end)};
                result.translation = WarpTranslation(step, step.goal->location, piece);
                isTranslationWarped = true;
            }
        }

        if (!isTranslationWarped) {
            result.translation = result.translation * static_cast<float>(input_.translationScale);
        }

        return result;
    }

    const MotionWarpInput& input_;
    Span<MotionWarpStep> steps_;
    MotionWarpObserver& observer_;
    MotionWarpFrame frame_;
};

} // namespace motion_warp_evaluation

Transform3f WarpRootMotion(const MotionWarpInput& input, Span<MotionWarpStep> steps,
                           MotionWarpObserver& observer) noexcept {
    for (MotionWarpStep& step : steps) {
        step.goal.Reset();
        step.changesMotion = false;
        ROCKS_ASSERT(!step.target.exists ||
                     (step.target.location.IsFinite() && step.target.rotation.IsFinite()));
        ROCKS_ASSERT(step.window.start < step.window.end);
        ROCKS_ASSERT((step.window.warp != nullptr) != (step.window.scale != nullptr));
    }

    return motion_warp_evaluation::Evaluation(input, steps, observer).Run();
}

void SettleMotionWarpWindows(Span<MotionWarpStep> steps,
                             Span<const AnimationCompositionRange> ranges,
                             MotionWarpObserver& observer) noexcept {
    for (const AnimationCompositionRange& range : ranges) {
        motion_warp_evaluation::LeaveWindows(steps, range.begin, observer);
        motion_warp_evaluation::EnterDisabledWindows(steps, range);
        if (range.end < range.begin) {
            motion_warp_evaluation::LeaveWindows(steps, range.end, observer);
        } else {
            motion_warp_evaluation::ReachEnds(steps, range.end, observer);
        }
    }
}

void InterruptMotionWarpWindows(Span<MotionWarpStep> steps, MotionWarpObserver& observer) noexcept {
    for (uint32 index = 0; index < steps.Size(); ++index) {
        if (motion_warp_evaluation::IsPassing(steps[index])) {
            motion_warp_evaluation::End(steps, index, MotionWarpWindowEnd::Interrupted, observer);
        }
    }
}

void DisableMotionWarpWindowAhead(MotionWarpStep& step) noexcept {
    if (step.state.phase == MotionWarpWindowPhase::Waiting) {
        step.state = MotionWarpWindowState();
        step.state.phase = MotionWarpWindowPhase::Disabled;
        step.state.isDisabledAhead = true;
    }
}

void DisableMotionWarpWindow(Span<MotionWarpStep> steps, uint32 step,
                             MotionWarpObserver& observer) noexcept {
    MotionWarpWindowState& state = steps[step].state;
    if (state.phase != MotionWarpWindowPhase::Waiting &&
        state.phase != MotionWarpWindowPhase::Disabled) {
        state.phase = MotionWarpWindowPhase::Disabled;
        observer.OnWindowEnded(step, MotionWarpWindowEnd::Disabled);
    }
}

bool PassesMotionWarpWindow(const MotionWarpWindow& window,
                            Span<const AnimationCompositionRange> ranges) noexcept {
    for (const AnimationCompositionRange& range : ranges) {
        if (range.begin < window.end && range.end > window.start && range.begin < range.end) {
            return true;
        }
    }

    return false;
}

bool EntersMotionWarpWindow(const MotionWarpStep& step,
                            Span<const AnimationCompositionRange> ranges) noexcept {
    using namespace motion_warp_evaluation;
    // 미리 끈 구간은 처음 들어설 때까지 자리와 상관없이 꺼져 있다.
    bool isAhead = step.state.isDisabledAhead;
    bool isInside = step.state.phase != MotionWarpWindowPhase::Waiting;
    for (const AnimationCompositionRange& range : ranges) {
        isInside = isInside && (isAhead || IsInside(step.window, range.begin));
        if (PassesMotionWarpWindow(step.window, Span<const AnimationCompositionRange>(&range, 1))) {
            if (!isInside) {
                return true;
            }

            isAhead = false;
        }

        isInside = isInside && (isAhead || IsInside(step.window, range.end));
    }

    return false;
}

} // namespace rocks
