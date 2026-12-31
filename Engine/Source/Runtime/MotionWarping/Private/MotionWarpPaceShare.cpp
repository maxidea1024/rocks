#include "MotionWarpPaceShare.h"

#include <AnimationRuntime/Composition/AnimationCompositionWeight.h>
#include <Core/Math/MathUtility.h>

// 이 조각에서 고칠 비율을 구한다(Docs/Design/MotionWarping 3.3, 3.4, 3.8절).
namespace rocks {

namespace motion_warp_pace_share {

// 이보다 짧은 이동은 없는 것으로 본다(cm — UE RootMotionThreshold).
constexpr double MinTranslation = 2.0e-4;
// 이보다 작은 각은 돌지 않은 것으로 본다(도).
constexpr double MinTurn = 1.0e-3;
// Automatic이 따라가려면 이만큼(도) 넘게 돌아야 한다.
constexpr double MinFollowedTurn = 1.0;
// 순이동이 지나간 길이의 이 비율보다 짧으면 움직임을 따라 나누지 않는다. 돈 각도 그렇다.
constexpr double MinStraightness = 0.25;
constexpr uint32 PathSamples = 16;

float At(const MotionWarpPaceSpan& span, uint32 sample) noexcept {
    return sample == PathSamples
               ? span.end
               : span.begin + (span.end - span.begin) * static_cast<float>(sample) /
                                  static_cast<float>(PathSamples);
}

double TurnedDegrees(const Quatd& rotation) noexcept {
    return math::RadiansToDegrees(AngularDistance(Quatd::Identity(), rotation));
}

// span을 고르게 나눈 자리마다 끊어 time부터 span의 끝까지 읽는다. middle에서도 끊는다. 이동은
// World에서 재고, 앞에서 돈 만큼 돌려 준다. visit(끝난 자리, 이동, 회전)을 차례로 부른다.
template <class Visit>
void VisitMotion(const MotionWarpAnimation& animation, const MotionWarpFrame& frame,
                 const MotionWarpPaceSpan& span, float time, float middle, bool ignoresHeight,
                 Visit&& visit) noexcept {
    Quatd turned = Quatd::Identity();
    const auto read = [&](float next) noexcept {
        const Transform3f motion = animation.ExtractMotion(time, next);
        const Vec3d moved = frame.ToWorld(turned.RotateVector(Vec3d(motion.translation)));
        const Quatd rotation = NormalizedRotation(Quatd(motion.rotation));
        visit(next, frame.Measured(moved, ignoresHeight), rotation);
        turned = NormalizedRotation(turned * rotation);
        time = next;
    };
    for (uint32 sample = 1; sample <= PathSamples; ++sample) {
        const float next = At(span, sample);
        if (time < middle && middle < next) {
            read(middle);
        }

        if (next > time) {
            read(next);
        }
    }
}

double Eased(const MotionWarpPace& pace, const MotionWarpPaceSpan& span, float time) noexcept {
    const float passed = (time - span.begin) / (span.end - span.begin);
    return math::Clamp(double{EvaluateBlendEasing(pace.easing, passed, &pace.curve)}, 0.0, 1.0);
}

double EasedShare(const MotionWarpPace& pace, const MotionWarpPaceSpan& span,
                  const MotionWarpPiece& piece) noexcept {
    const double before = Eased(pace, span, piece.begin);
    return before >= 1.0
               ? 1.0
               : math::Clamp((Eased(pace, span, piece.end) - before) / (1.0 - before), 0.0, 1.0);
}

double TimeShare(const MotionWarpPaceSpan& span, const MotionWarpPiece& piece) noexcept {
    return double{piece.end - piece.begin} / double{span.end - piece.begin};
}

// 지나갈 길이나 돌 각 가운데 이 조각의 비율이다.
double TraveledShare(const MotionWarpPaceSpan& span, const MotionWarpPiece& piece, bool ofTurn,
                     bool ignoresHeight) noexcept {
    double passed = 0.0;
    double left = 0.0;
    VisitMotion(piece.animation, piece.frame, span, piece.begin, piece.end, ignoresHeight,
                [&](float next, const Vec3d& moved, const Quatd& rotation) noexcept {
                    (next <= piece.end ? passed : left) +=
                        ofTurn ? TurnedDegrees(rotation) : moved.Length();
                });
    const double total = passed + left;
    return total < (ofTurn ? MinTurn : MinTranslation) ? TimeShare(span, piece) : passed / total;
}

// 구간의 이동을 따라 나눈다(3.3절). UE의 WarpTranslation과 같다.
double FollowedShare(const MotionWarpStep& step, const MotionWarpPaceSpan& span,
                     const MotionWarpPiece& piece) noexcept {
    const bool ignoresHeight = step.window.warp->ignoreHeight;
    const auto measured = [&](const Transform3f& motion) noexcept {
        return piece.frame.Measured(piece.frame.ToWorld(Vec3d(motion.translation)), ignoresHeight);
    };
    const Vec3d remaining = measured(span.end == step.window.end
                                         ? piece.remaining
                                         : piece.animation.ExtractMotion(piece.begin, span.end));
    const double squared = remaining.LengthSquared();
    if (squared < MinTranslation * MinTranslation) {
        // 애니메이션이 먼저 멈췄다. 남은 시간에 나눈다.
        return TimeShare(span, piece);
    }

    return math::Clamp(Dot(measured(piece.motion), remaining) / squared, 0.0, 1.0);
}

// 빠르기가 정하지 않고 자리만으로 정해지는 비율이다. 없으면 pace.source를 본다.
Optional<double> FixedShare(const MotionWarpPace& pace, const MotionWarpPaceSpan& span,
                            const MotionWarpPiece& piece) noexcept {
    if (pace.source == MotionWarpPaceSource::None) {
        return 0.0;
    }

    if (piece.end >= span.end) {
        return 1.0;
    }

    return piece.end <= span.begin ? Optional<double>(0.0) : Optional<double>();
}

} // namespace motion_warp_pace_share

MotionWarpPaceSpan FindPaceSpan(const MotionWarpPace& pace, const MotionWarpStep& step) noexcept {
    const float startedAt = step.state.startedAt;
    const float length = step.window.end - startedAt;
    const auto at = [&](float ratio) noexcept {
        return ratio >= 1.0f ? step.window.end : startedAt + length * ratio;
    };
    return {at(pace.startRatio), at(pace.endRatio)};
}

bool UsesRotationPace(const MotionWarpEventSettings& settings) noexcept {
    return settings.rotationMethod == MotionWarpRotationMethod::Slerp ||
           settings.rotationMethod == MotionWarpRotationMethod::ClampedSlerp;
}

double TranslationShare(const MotionWarpStep& step, const MotionWarpPace& pace, bool follows,
                        const MotionWarpPiece& piece) noexcept {
    using namespace motion_warp_pace_share;
    const MotionWarpPaceSpan span = FindPaceSpan(pace, step);
    if (const Optional<double> fixed = FixedShare(pace, span, piece)) {
        return *fixed;
    }

    switch (pace.source) {
    case MotionWarpPaceSource::PathLength:
    case MotionWarpPaceSource::TurnedAngle:
        return TraveledShare(span, piece, pace.source == MotionWarpPaceSource::TurnedAngle,
                             step.window.warp->ignoreHeight);
    case MotionWarpPaceSource::Automatic:
        return follows ? FollowedShare(step, span, piece) : EasedShare(pace, span, piece);
    case MotionWarpPaceSource::Easing:
    case MotionWarpPaceSource::None:
        break;
    }

    return EasedShare(pace, span, piece);
}

bool SpreadsDisplacement(const MotionWarpStep& step, const MotionWarpPace& pace,
                         const MotionWarpPiece& piece) noexcept {
    const MotionWarpPaceSpan span = FindPaceSpan(pace, step);
    // 시작한 자리의 조각에는 밀려난 것이 없다.
    return pace.source != MotionWarpPaceSource::None && span.end < step.window.end &&
           piece.begin >= span.begin && piece.begin > step.state.startedAt;
}

double RotationShare(const MotionWarpStep& step, const MotionWarpPiece& piece) noexcept {
    using namespace motion_warp_pace_share;
    const MotionWarpEventSettings& settings = *step.window.warp;
    const MotionWarpPace& pace = settings.rotationPace;
    const MotionWarpPaceSpan span = FindPaceSpan(pace, step);
    if (const Optional<double> fixed = FixedShare(pace, span, piece)) {
        return *fixed;
    }

    const bool followsTurn =
        pace.source == MotionWarpPaceSource::TurnedAngle ||
        (pace.source == MotionWarpPaceSource::Automatic && step.state.followsTurn);
    return followsTurn || pace.source == MotionWarpPaceSource::PathLength
               ? TraveledShare(span, piece, followsTurn, settings.ignoreHeight)
               : EasedShare(pace, span, piece);
}

bool FollowsMotion(const MotionWarpStep& step, const MotionWarpPace& pace,
                   const MotionWarpAnimation& animation, const MotionWarpFrame& frame) noexcept {
    using namespace motion_warp_pace_share;
    const MotionWarpPaceSpan span = FindPaceSpan(pace, step);
    Vec3d net;
    double length = 0.0;
    VisitMotion(animation, frame, span, span.begin, span.begin, step.window.warp->ignoreHeight,
                [&](float, const Vec3d& moved, const Quatd&) noexcept {
                    net = net + moved;
                    length += moved.Length();
                });
    const double distance = net.Length();
    return distance > MinTranslation && distance >= length * MinStraightness;
}

bool FollowsTurn(const MotionWarpStep& step, const MotionWarpAnimation& animation,
                 const MotionWarpFrame& frame) noexcept {
    using namespace motion_warp_pace_share;
    const MotionWarpPaceSpan span = FindPaceSpan(step.window.warp->rotationPace, step);
    Quatd net = Quatd::Identity();
    double sum = 0.0;
    VisitMotion(animation, frame, span, span.begin, span.begin, false,
                [&](float, const Vec3d&, const Quatd& rotation) noexcept {
                    net = NormalizedRotation(net * rotation);
                    sum += TurnedDegrees(rotation);
                });
    const double turned = TurnedDegrees(net);
    return turned > MinFollowedTurn && turned >= sum * MinStraightness;
}

} // namespace rocks
