#include "AnimationCompositionReader.h"

#include <AnimationRuntime/SharedAnimationClipReader.h>
#include <Core/Move.h>

namespace rocks::animation_composition_detail {

Result<void> FailAnimationCompositionRead(AnimationCompositionDiagnostic* failure,
                                          ErrorCode error) noexcept {
    if (failure != nullptr) {
        *failure = AnimationCompositionDiagnostic{};
        failure->error = error;
    }

    return Result<void>::Failure(error);
}

Result<void> ReadAnimationCompositionClips(ObjectRegistry& registry,
                                           const ObjectAccessContext& access,
                                           const Skeleton& skeleton,
                                           Span<const ObjectHandle> handles,
                                           Array<SharedAnimationClip>& clips,
                                           AnimationCompositionDiagnostic* failure) noexcept {
    SharedAnimationClipFailure clip;
    auto read = ReadSharedAnimationClips(registry, access, skeleton, handles, clips, clip);
    if (read) {
        return read;
    }

    // 어긴 클립 규칙이 없으면 할당이나 참조의 오류다.
    if (clip.clip.issue == ClipIssue::None) {
        return FailAnimationCompositionRead(failure, read.Error());
    }

    if (failure != nullptr) {
        *failure = AnimationCompositionDiagnostic{};
        failure->code = clip.clip.code;
        failure->error = read.Error();
        failure->issue = AnimationCompositionIssue::ClipPlayback;
        failure->clipIssue = clip.clip.issue;
        failure->index = clip.index;
    }

    return read;
}

Result<void> PlaceAnimationCompositionSegments(Span<const AnimationCompositionSegment> segments,
                                               Span<const SharedAnimationClip> clips,
                                               AnimationCompositionTrack& out) noexcept {
    if (auto reserved = out.segments.TryReserve(segments.Size()); !reserved) {
        return reserved;
    }

    for (const AnimationCompositionSegment& segment : segments) {
        const AnimationClipData& clip = *clips[segment.clip].data;
        AnimationCompositionPlacedSegment placed;
        placed.clip = segment.clip;
        placed.loopCount = segment.loopCount;
        placed.clipStartTime = segment.clipStartTime;
        placed.clipEndTime = segment.clipEndTime;
        placed.rate = static_cast<double>(clip.rateScale) * static_cast<double>(segment.playRate);
        placed.start = out.length;
        placed.length = AnimationCompositionSegmentLength(segment, clip.rateScale);
        out.length += placed.length;
        out.additiveType = clip.additiveType;
        // 자리를 이미 잡아 실패하지 않는다.
        (void)out.segments.TryPushBack(placed);
    }

    return Result<void>::Success();
}

void FitAnimationCompositionEvents(Span<ClipEvent> events, float length) noexcept {
    for (ClipEvent& event : events) {
        event.time = math::Min(event.time, length);
        event.duration = math::Min(event.duration, length - event.time);
        // 뺄셈의 반올림 때문에 끝이 다시 길이를 넘을 수 있다. 오차는 구간의 마지막 자리 안이다.
        if (static_cast<double>(event.time) + static_cast<double>(event.duration) >
            static_cast<double>(length)) {
            event.duration = math::NextDown(event.duration);
        }
    }
}

} // namespace rocks::animation_composition_detail
