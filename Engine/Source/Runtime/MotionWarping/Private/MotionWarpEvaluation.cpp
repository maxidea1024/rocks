#include "MotionWarpFrame.h"
#include "MotionWarpPaceShare.h"
#include "MotionWarpPiece.h"

#include <Core/Assert.h>
#include <Core/Math/MathUtility.h>
#include <MotionWarping/MotionWarpEvaluation.h>
#include <Platform/PlatformMath.h>

namespace rocks {

namespace motion_warp_evaluation {

// 목표가 한 번에 이보다 멀리 옮겨지면 그 자리에서 다시 맞추기 시작한다(cm).
constexpr double TargetJump = 1.0;
// 목표가 한 번에 이보다 크게 돌아도 그렇다(도).
constexpr double TargetTurn = 1.0;
// 예상한 자리에서 이보다 멀리 있으면(cm) 막혔거나 옮겨진 것이다.
constexpr double Drift = 1.0;
// 이보다 짧은 이동에서는 가는 쪽을 새로 재지 않는다(cm).
constexpr double MinSteeringDistance = 2.0e-4;
constexpr double MillisecondsPerSecond = 1000.0;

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

// 이 구간이 지금 움직임을 정하는지다. 어느 성분인지는 부른 쪽이 본다.
bool ControlsMotion(const MotionWarpStep& step, float time) noexcept {
    return step.window.warp != nullptr && IsInside(step.window, time) &&
           (step.state.phase == MotionWarpWindowPhase::Active ||
            (step.state.phase == MotionWarpWindowPhase::Paused &&
             step.target.mode == MotionWarpTargetMode::Hold));
}

bool ControlsRotation(const MotionWarpStep& step, float time) noexcept {
    return ControlsMotion(step, time) && step.window.warp->warpRotation;
}

bool ControlsTranslation(const MotionWarpStep& step, float time) noexcept {
    return ControlsMotion(step, time) && step.window.warp->warpTranslation;
}

void ForgetTurn(MotionWarpWindowState& state) noexcept {
    state.turnToward = 0.0;
    state.turnedToward = 0.0;
    state.rotationLeft = 1.0;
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
        for (const MotionWarpStep& step : steps_) {
            if (step.state.turnedToward != 0.0) {
                frame_.StartTurnedToward(step.state.turnedToward);
                break;
            }
        }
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
        const MotionWarpEventSettings& settings = *step.window.warp;
        const auto isAutomatic = [](const MotionWarpPace& pace) noexcept {
            return pace.source == MotionWarpPaceSource::Automatic;
        };
        MotionWarpWindowState& state = step.state;
        state.startedAt = time;
        state.expectedLocation = frame_.Location();
        if (state.turnedToward != 0.0) {
            frame_.KeepTurnedToward();
        }

        ForgetTurn(state);
        if (settings.warpTranslation) {
            state.followsMotion =
                isAutomatic(settings.translationPace) &&
                FollowsMotion(step, settings.translationPace, input_.animation, frame_);
            state.followsSideways =
                settings.separatesSideways && isAutomatic(settings.sidewaysPace) &&
                FollowsMotion(step, settings.sidewaysPace, input_.animation, frame_);
            state.heading = settings.separatesSideways ? FindHeading(step, time) : Vec3d();
        }

        state.followsTurn = settings.warpRotation && UsesRotationPace(settings) &&
                            isAutomatic(settings.rotationPace) &&
                            FollowsTurn(step, input_.animation, frame_);
    }

    // time부터 구간의 끝까지 애니메이션이 가는 수평 방향이다. 가지 않으면 Actor의 앞이다.
    Vec3d FindHeading(const MotionWarpStep& step, float time) const noexcept {
        const Transform3f motion = input_.animation.ExtractMotion(time, step.window.end);
        const Vec3d moved = frame_.WithoutHeight(frame_.ToWorld(Vec3d(motion.translation)));
        const double length = moved.Length();
        return length < MinSteeringDistance ? frame_.HorizontalForward(frame_.ActorRotation())
                                            : moved * (1.0 / length);
    }

    // 이동을 구간의 끝보다 먼저 마치는 빠르기에서 막혔거나 옮겨졌는지다. 그대로 두면 벗어난 만큼을
    // 마치는 자리에서 한 번에 옮긴다.
    bool HasDrifted(const MotionWarpStep& step) const noexcept {
        const MotionWarpEventSettings& settings = *step.window.warp;
        const auto endsEarly = [&](const MotionWarpPace& pace) noexcept {
            return pace.source != MotionWarpPaceSource::None &&
                   FindPaceSpan(pace, step).end < step.window.end;
        };
        if (!settings.warpTranslation ||
            !(endsEarly(settings.translationPace) ||
              (settings.separatesSideways && endsEarly(settings.sidewaysPace)))) {
            return false;
        }

        const Vec3d drift = frame_.Location() - step.state.expectedLocation;
        return frame_.Measured(drift, settings.ignoreHeight).Length() > Drift;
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
            MotionWarpStep* const steering = FindSteering(time);
            const Transform3f motion = Warp(time, next);
            if (steering != nullptr) {
                Steer(*steering, time, next, motion);
            }

            frame_.Advance(motion);
            for (MotionWarpStep& step : steps_) {
                if (ControlsTranslation(step, time)) {
                    step.state.expectedLocation = frame_.Location();
                }
            }

            ReachEnds(steps_, next, observer_);
            time = next;
        }
    }

    // time에서 가는 쪽으로 몸을 돌리는 구간이다. 이동과 회전을 함께 정하는 구간만 돌릴 수 있다. 그
    // 밖의 구간이 돌려 둔 각은 바탕 방향에 넣는다.
    MotionWarpStep* FindSteering(float time) noexcept {
        MotionWarpStep* turning = nullptr;
        MotionWarpStep* moving = nullptr;
        for (MotionWarpStep& step : steps_) {
            turning = ControlsRotation(step, time) ? &step : turning;
            moving = ControlsTranslation(step, time) ? &step : moving;
        }

        const bool isSteering = turning != nullptr && turning == moving &&
                                turning->window.warp->turnsTowardMovement &&
                                turning->state.phase == MotionWarpWindowPhase::Active;
        MotionWarpStep* const steering = isSteering ? turning : nullptr;
        for (MotionWarpStep& step : steps_) {
            if (&step != steering) {
                ForgetTurn(step.state);
            }
        }

        if (steering == nullptr || steering->state.turnedToward != frame_.TurnedToward()) {
            frame_.KeepTurnedToward();
        }

        return steering;
    }

    // begin에서 end까지 warped만큼 가는 쪽으로 몸을 돌린다(3.8절). 회전의 오차를 고친 만큼 돌린
    // 각도 줄어서, 회전을 마칠 때 0이 된다.
    void Steer(MotionWarpStep& step, float begin, float end, const Transform3f& warped) noexcept {
        const MotionWarpEventSettings& settings = *step.window.warp;
        MotionWarpWindowState& state = step.state;
        const auto horizontal = [&](const Transform3f& motion) noexcept {
            return frame_.WithoutHeight(frame_.ToWorld(Vec3d(motion.translation)));
        };
        const MotionWarpPiece piece = PieceOf(step, begin, end);
        const Vec3d animated = horizontal(piece.motion);
        const Vec3d going = horizontal(warped);
        if (animated.Length() >= MinSteeringDistance && going.Length() >= MinSteeringDistance) {
            const double angle =
                math::Atan2(Dot(Cross(animated, going), frame_.Up()), Dot(animated, going));
            if (math::RadiansToDegrees(math::Abs(angle)) <= double{settings.maxTurnAngle}) {
                const double smoothing = double{settings.turnSmoothingMs} / MillisecondsPerSecond;
                const double kept =
                    smoothing > 0.0 ? platform::PlatformMath::Exp(-double{end - begin} / smoothing)
                                    : 0.0;
                state.turnToward = angle + (state.turnToward - angle) * kept;
            }
        }

        state.rotationLeft *= 1.0 - RotationShare(step, piece);
        state.turnedToward = state.turnToward * state.rotationLeft;
        frame_.SetTurnedToward(state.turnedToward);
    }

    // step의 구간에서 begin부터 end까지의 조각이다.
    MotionWarpPiece PieceOf(const MotionWarpStep& step, float begin, float end) const noexcept {
        return MotionWarpPiece{input_.animation,
                               frame_,
                               begin,
                               end,
                               input_.animation.ExtractMotion(begin, end),
                               input_.animation.ExtractMotion(begin, step.window.end)};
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
            if (step.window.warp == nullptr || step.state.phase != MotionWarpWindowPhase::Active) {
                continue;
            }

            const MotionWarpEventSettings& settings = *step.window.warp;
            const auto cutPace = [&](const MotionWarpPace& pace) noexcept {
                const MotionWarpPaceSpan span = FindPaceSpan(pace, step);
                cut(span.begin);
                cut(span.end);
            };
            if (settings.warpTranslation) {
                cutPace(settings.translationPace);
                if (settings.separatesSideways) {
                    cutPace(settings.sidewaysPace);
                }
            }

            if (settings.warpRotation && UsesRotationPace(settings)) {
                cutPace(settings.rotationPace);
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
            HasTargetJumped(step) || HasDrifted(step)) {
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
            turned = WarpRotation(*controller, FindWantedRotation(*controller, input_, frame_),
                                  PieceOf(*controller, begin, stop));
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
                result.translation =
                    WarpTranslation(step, step.goal->location, PieceOf(step, begin, end));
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
