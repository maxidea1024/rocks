#include "AnimationCompositionReader.h"

#include <Animation/AnimationClip.generated.h>
#include <Animation/Skeleton.generated.h>
#include <AssetRuntime/Package.generated.h>
#include <AssetRuntime/Package.h>
#include <Core/Move.h>

namespace rocks::animation_composition_detail {
namespace animation_composition_reader {

// 읽을 클립 하나다.
struct PendingClip {
    ObjectHandle clip;
    // 진단이 가리킬 에셋 클립 번호다. 기준 클립이면 그것을 쓰는 가산 클립이다.
    uint32 owner = 0;
};

// 읽는 동안 함께 다니는 값이다.
struct ReadContext {
    ObjectRegistry& registry;
    const ObjectAccessContext& access;
    const Skeleton& skeleton;
    Array<PendingClip> pending;
    AnimationCompositionDiagnostic* failure = nullptr;
};

// 클립을 읽은 오류를 진단에 옮긴다. 어긴 클립 규칙이 없으면 할당이나 참조의 오류다.
Result<void> FailClip(AnimationCompositionDiagnostic* failure, const ClipDiagnostic& clip,
                      uint32 index, ErrorCode error) noexcept {
    if (clip.issue == ClipIssue::None) {
        return FailAnimationCompositionRead(failure, error);
    }

    if (failure != nullptr) {
        *failure = AnimationCompositionDiagnostic{};
        failure->code = clip.code;
        failure->error = error;
        failure->issue = AnimationCompositionIssue::ClipPlayback;
        failure->clipIssue = clip.issue;
        failure->index = index;
    }

    return Result<void>::Failure(error);
}

// base의 번호다. 목록에 없으면 뒤에 더한다.
Result<uint32> FindOrAddBaseClip(Array<PendingClip>& pending, ObjectHandle base,
                                 uint32 owner) noexcept {
    for (uint32 index = 0; index < pending.Size(); ++index) {
        if (pending[index].clip == base) {
            return Result<uint32>::Success(index);
        }
    }

    const uint32 added = static_cast<uint32>(pending.Size());
    if (auto pushed = pending.TryPushBack({base, owner}); !pushed) {
        return Result<uint32>::Failure(pushed.Error());
    }

    return Result<uint32>::Success(added);
}

// pending의 클립 하나를 읽어 clips 뒤에 붙인다. readBase가 참이면 기준 클립을 pending에 더한다.
// 기준 클립은 그대로의 pose만 쓰므로 그 클립의 기준 클립은 읽지 않는다.
Result<void> ReadClip(ReadContext& context, const PendingClip& source, bool readBase,
                      Array<AnimationCompositionClip>& clips) noexcept {
    ClipDiagnostic clipFailure;
    Allocator& allocator = clips.GetAllocator();
    auto data = SharedPtr<AnimationClipData>::TryMake(allocator, allocator);
    if (!data) {
        return FailAnimationCompositionRead(context.failure, data.Error());
    }

    ObjectHandle base;
    auto package = context.registry.GetOutermost(context.access, source.clip);
    if (!package) {
        return FailAnimationCompositionRead(context.failure, package.Error());
    }

    const auto readData = [&](const AnimationClip& clip) noexcept {
        base = readBase ? AnimationClipBaseClip(clip) : ObjectHandle{};
        return WithObject<Package>(context.registry, context.access, package.Value(),
                                   [&](const Package& value) noexcept {
                                       return ReadAnimationClipData(clip, context.skeleton, value,
                                                                    *data.Value(), &clipFailure);
                                   });
    };
    if (auto done =
            WithObject<AnimationClip>(context.registry, context.access, source.clip, readData);
        !done) {
        return FailClip(context.failure, clipFailure, source.owner, done.Error());
    }

    AnimationCompositionClip read;
    read.data = Move(data.Value());
    if (!base.IsNull()) {
        auto index = FindOrAddBaseClip(context.pending, base, source.owner);
        if (!index) {
            return FailAnimationCompositionRead(context.failure, index.Error());
        }

        read.baseClip = index.Value();
    }

    if (auto pushed = clips.TryPushBack(Move(read)); !pushed) {
        return FailAnimationCompositionRead(context.failure, pushed.Error());
    }

    return Result<void>::Success();
}

} // namespace animation_composition_reader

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
                                           Array<AnimationCompositionClip>& clips,
                                           AnimationCompositionDiagnostic* failure) noexcept {
    using namespace animation_composition_reader;
    ReadContext context{registry, access, skeleton, Array<PendingClip>(clips.GetAllocator()),
                        failure};
    for (uint32 index = 0; index < handles.Size(); ++index) {
        if (auto pushed = context.pending.TryPushBack({handles[index], index}); !pushed) {
            return FailAnimationCompositionRead(failure, pushed.Error());
        }
    }

    // 읽는 동안 기준 클립이 뒤에 붙는다.
    for (uint32 index = 0; index < context.pending.Size(); ++index) {
        const PendingClip source = context.pending[index];
        if (auto read = ReadClip(context, source, index < handles.Size(), clips); !read) {
            return read;
        }
    }

    return Result<void>::Success();
}

Result<void> PlaceAnimationCompositionSegments(Span<const AnimationCompositionSegment> segments,
                                               Span<const AnimationCompositionClip> clips,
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
