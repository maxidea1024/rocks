#include "AdditiveBase.h"
#include <Animation/ClipSource.h>
#include <AnimationRuntime/AdditiveEvaluation.h>
#include <AnimationRuntime/ClipBinding.h>
#include <AnimationRuntime/RootMotion.h>
#include <AnimationRuntime/RootMotionAccumulator.h>
#include <Core/Assert.h>
#include <Core/Math/MathUtility.h>
#include <Platform/PlatformMath.h>

namespace rocks {

namespace {

// ExtractRootMotion이 한 번에 누적하는 조각 수 상한이다(반복 넘김 — 6.2절).
constexpr uint32 RootMotionMaxLoopPieces = 1024;

// root 트랙 표본(없으면 스켈레톤 기준 root)이다(UE ExtractRootTrackTransform — RequiredBones 없음).
Transform3f RootAt(const ClipBinding& binding, const ClipPlayback& playback, double seconds,
                   ClipInterpolation interpolation) noexcept {
    if (binding.RootTrack() < 0) {
        return binding.RootReference();
    }

    return SampleClipPlayback(playback, static_cast<uint32>(binding.RootTrack()), seconds,
                              interpolation);
}

} // namespace

Transform3f ExtractRootMotionFromRange(const ClipBinding& binding, const ClipPlayback& playback,
                                       double startSeconds, double endSeconds,
                                       const ClipPoseContext& context,
                                       const AdditiveClipInput* additive) noexcept {
    ROCKS_ASSERT(binding.TrackCount() == playback.tracks.Size());
    const bool asAdditive = additive != nullptr && IsValidAdditive(*additive);
    Transform3f start = asAdditive ? animation_runtime_detail::AdditiveRootSample(
                                         binding, playback, startSeconds, context, *additive)
                                   : RootAt(binding, playback, startSeconds, context.interpolation);
    Transform3f end = asAdditive ? animation_runtime_detail::AdditiveRootSample(
                                       binding, playback, endSeconds, context, *additive)
                                 : RootAt(binding, playback, endSeconds, context.interpolation);
    if (context.rootMotion.useNormalizedScale) {
        start.scale = Vec3::One();
        end.scale = Vec3::One();
    } else if (asAdditive) {
        // additive scale은 차이값이다(UE AnimSequence.cpp:1641–1645).
        start.scale = start.scale + Vec3::One();
        end.scale = end.scale + Vec3::One();
    }

    const Transform3f& rootToComponent = binding.RootToComponent();
    start = Transform3f::MultiplyDiscardShear(rootToComponent, start);
    end = Transform3f::MultiplyDiscardShear(rootToComponent, end);
    return end.RelativeToDiscardShear(start);
}

Transform3f ExtractRootMotion(const ClipBinding& binding, const ClipPlayback& playback,
                              const ClipPoseContext& context, double deltaSeconds, bool looping,
                              const AdditiveClipInput* additive) noexcept {
    // 유한하지 않은 delta는 호출자 계약 위반이다(UE는 끝나지 않는다).
    ROCKS_ASSERT(platform::PlatformMath::IsFinite(deltaSeconds));
    const double length = playback.Length();
    if (deltaSeconds == 0.0 || !(length > 0.0) || !platform::PlatformMath::IsFinite(deltaSeconds)) {
        return Transform3f::Identity();
    }

    // 범위 밖 시작 위치(길이가 다른 클립으로 바꾼 직후 등)는 [0, L]로 자른다. 자르지 않으면 반대쪽
    // 범위 밖에서 남은 이동이 늘어 끝나지 않는다(UE와 다른 점 — 6.2절).
    const double start =
        context.seconds < 0.0 ? 0.0 : (context.seconds > length ? length : context.seconds);
    const bool backwards = deltaSeconds < 0.0;
    double previous = start;
    double current = start;
    double remaining = deltaSeconds;
    RootMotionAccumulator motion;
    for (uint32 pieces = 0;; ++pieces) {
        // 넘김 수 상한: 프레임 delta가 클립 길이의 상한 배를 넘는 것은 호출자 계약 위반이다(남은
        // 이동이 길이에 비해 너무 커서 줄지 않는 경우도 여기서 끝난다).
        if (pieces > RootMotionMaxLoopPieces) {
            ROCKS_ASSERT(false);
            break;
        }

        // UE AdvanceTime(false, …): 범위를 넘으면 끝에 붙이고 끝났다고 본다.
        const double next = current + remaining;
        const bool finished = next < 0.0 || next > length;
        current = next < 0.0 ? 0.0 : (next > length ? length : next);
        motion.Accumulate(
            ExtractRootMotionFromRange(binding, playback, previous, current, context, additive));
        if (!finished || !looping) {
            break;
        }

        remaining -= current - previous;
        previous = backwards ? length : 0.0;
        current = previous;
    }

    return motion.Transform();
}

Transform3f ExtractRootMotion(const ClipBinding& binding, const ClipPlayback& playback,
                              const ClipPoseContext& context, const ClipTravel& travel,
                              const AdditiveClipInput* additive) noexcept {
    const auto between = [&](double from, double to) noexcept {
        return ExtractRootMotionFromRange(binding, playback, from, to, context, additive);
    };
    if (travel.loops == 0) {
        return travel.Moved() ? between(travel.startSeconds, travel.endSeconds)
                              : Transform3f::Identity();
    }

    const bool forward = travel.loops > 0;
    const double exit = forward ? playback.Length() : 0.0;
    const double entry = forward ? 0.0 : playback.Length();
    RootMotionAccumulator motion;
    motion.Accumulate(between(travel.startSeconds, exit));
    if (const int32 laps = math::Abs(travel.loops) - 1; laps > 0) {
        const Transform3f lap = between(entry, exit);
        for (int32 index = 0; index < laps; ++index) {
            motion.Accumulate(lap);
        }
    }

    motion.Accumulate(between(entry, travel.endSeconds));
    return motion.Transform();
}

} // namespace rocks
