#include "MotionWarpFrame.h"
#include "MotionWarpPiece.h"

#include <Core/Assert.h>
#include <Core/Math/MathUtility.h>
#include <MotionWarping/MotionWarpEvaluation.h>

namespace rocks {

namespace motion_warp_evaluation {

// 목표가 한 번에 이보다 멀리 옮겨지면 그 자리에서 다시 맞추기 시작한다(cm).
constexpr double TargetJump = 1.0;

bool IsInside(const MotionWarpWindow& window, float time) noexcept {
    return time >= window.start && time < window.end;
}

bool IsPassing(const MotionWarpStep& step) noexcept {
    return step.state.phase != MotionWarpWindowPhase::Waiting;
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
                PlayForward(range.begin, range.end);
            }
        }

        return frame_.Motion();
    }

private:
    void End(uint32 index, MotionWarpWindowEnd reason) noexcept {
        MotionWarpWindowState& state = steps_[index].state;
        const bool wasDisabled = state.phase == MotionWarpWindowPhase::Disabled;
        state = MotionWarpWindowState();
        if (!wasDisabled) {
            observer_.OnWindowEnded(index, reason);
        }
    }

    // time에서 맞추기 시작한다. 이동을 나누는 방법도 여기서 정한다.
    void Restart(MotionWarpStep& step, float time) noexcept {
        step.state.startedAt = time;
        step.state.targetLocation = step.target.location;
        if (step.window.warp != nullptr && step.window.warp->warpTranslation) {
            step.state.followsMotion = FollowsMotion(step, input_.animation, frame_, time);
        }
    }

    // 재생이 time으로 옮겨 갔다. 벗어난 구간을 끝내고, 뒤로 갔으면 거기서 다시 시작한다.
    void MoveTo(float time) noexcept {
        for (uint32 index = 0; index < steps_.Size(); ++index) {
            MotionWarpStep& step = steps_[index];
            if (!IsPassing(step)) {
                continue;
            }

            if (!IsInside(step.window, time)) {
                End(index, MotionWarpWindowEnd::Left);
            } else if (time < step.state.startedAt) {
                Restart(step, time);
            }
        }
    }

    void PlayBackward(float begin, float end) noexcept {
        MoveTo(begin);
        Transform3f motion = input_.animation.ExtractMotion(begin, end);
        motion.translation = motion.translation * static_cast<float>(input_.translationScale);
        frame_.Advance(motion);
        MoveTo(end);
    }

    void PlayForward(float begin, float end) noexcept {
        MoveTo(begin);
        for (float time = begin; time < end;) {
            const float next = PreparePiece(time, end);
            frame_.Advance(Warp(time, next));
            for (uint32 index = 0; index < steps_.Size(); ++index) {
                if (IsPassing(steps_[index]) && next >= steps_[index].window.end) {
                    End(index, MotionWarpWindowEnd::Reached);
                }
            }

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

        if (before == MotionWarpWindowPhase::Waiting) {
            observer_.OnWindowBegan(index);
            step.state = MotionWarpWindowState();
            step.state.startedAt = time;
            step.state.rootFromPoint = FindRootFromPoint(index);
        }

        step.state.phase = PhaseOf(step);
        if (step.state.phase != MotionWarpWindowPhase::Active || step.window.warp == nullptr) {
            return;
        }

        const bool jumped = !step.target.follows &&
                            Distance(step.target.location, step.state.targetLocation) > TargetJump;
        if (before != MotionWarpWindowPhase::Active || jumped) {
            Restart(step, time);
        }

        step.state.targetLocation = step.target.location;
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

    Transform3f FindRootFromPoint(uint32 index) noexcept {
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
        const Quatd pointRotation = NormalizedRotation(Quatd(point.rotation));
        const Quatd rotation = pointRotation.Conjugate() * Quatd(root.rotation);
        const Vec3d offset = Vec3d(root.translation) - Vec3d(point.translation);
        return Transform3f(Quat(NormalizedRotation(rotation)),
                           Vec3(pointRotation.UnrotateVector(offset)), Vec3::One());
    }

    // 한 조각의 애니메이션 움직임을 지나는 구간의 차례대로 고친다.
    Transform3f Warp(float begin, float end) noexcept {
        const Transform3f motion = input_.animation.ExtractMotion(begin, end);
        Transform3f result(motion.rotation, motion.translation, Vec3::One());
        bool isTranslationWarped = false;
        for (MotionWarpStep& step : steps_) {
            if (!IsPassing(step) || !IsInside(step.window, begin)) {
                continue;
            }

            if (step.window.warp == nullptr) {
                if (step.state.phase == MotionWarpWindowPhase::Active) {
                    result.translation = result.translation * step.window.scale->scale;
                }

                continue;
            }

            const MotionWarpEventSettings& settings = *step.window.warp;
            if (step.state.phase == MotionWarpWindowPhase::Paused &&
                step.target.mode == MotionWarpTargetMode::Hold) {
                result.translation = settings.warpTranslation ? Vec3() : result.translation;
                result.rotation = settings.warpRotation ? Quat::Identity() : result.rotation;
                continue;
            }

            if (step.state.phase != MotionWarpWindowPhase::Active) {
                continue;
            }

            const MotionWarpPiece piece{input_.animation,
                                        frame_,
                                        begin,
                                        end,
                                        motion,
                                        input_.animation.ExtractMotion(begin, step.window.end)};
            const MotionWarpGoal goal = FindMotionWarpGoal(step, input_.animation, frame_);
            if (settings.warpTranslation) {
                result.translation = WarpTranslation(step, goal, piece);
                isTranslationWarped = true;
            }

            if (settings.warpRotation) {
                result.rotation = WarpRotation(step, goal, piece);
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
    for (const MotionWarpStep& step : steps) {
        ROCKS_ASSERT(step.window.start < step.window.end);
        ROCKS_ASSERT((step.window.warp != nullptr) != (step.window.scale != nullptr));
    }

    return motion_warp_evaluation::Evaluation(input, steps, observer).Run();
}

void SettleMotionWarpWindows(Span<MotionWarpStep> steps, bool isPlaying, float position,
                             MotionWarpObserver& observer) noexcept {
    for (uint32 index = 0; index < steps.Size(); ++index) {
        MotionWarpStep& step = steps[index];
        if (!motion_warp_evaluation::IsPassing(step) ||
            (isPlaying && motion_warp_evaluation::IsInside(step.window, position))) {
            continue;
        }

        const bool wasDisabled = step.state.phase == MotionWarpWindowPhase::Disabled;
        step.state = MotionWarpWindowState();
        if (wasDisabled) {
            continue;
        }

        if (!isPlaying) {
            observer.OnWindowEnded(index, MotionWarpWindowEnd::Interrupted);
        } else {
            observer.OnWindowEnded(index, position < step.window.start
                                              ? MotionWarpWindowEnd::Left
                                              : MotionWarpWindowEnd::Reached);
        }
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

} // namespace rocks
