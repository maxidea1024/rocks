#include "AnimationCompositionReader.h"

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
    shared_animation_clip_detail::ClipReadFailure clip;
    auto read = shared_animation_clip_detail::ReadSharedAnimationClips(registry, access, skeleton,
                                                                       handles, clips, clip);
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

} // namespace rocks::animation_composition_detail
