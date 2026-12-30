#include "AnimationObjectAccess.h"

#include <Animation/AnimationClip.generated.h>
#include <Animation/ClipSource.h>
#include <Animation/Skeleton.generated.h>
#include <AnimationRuntime/SharedAnimationClipReader.h>
#include <AssetRuntime/Package.generated.h>
#include <AssetRuntime/Package.h>
#include <Core/Move.h>

namespace rocks {
namespace shared_animation_clip_reader {

using animation_runtime_detail::WithObject;

// 읽을 클립 하나다.
struct PendingClip {
    ObjectHandle clip;
    // 진단이 가리킬 목록의 번호다. 기준 클립이면 그것을 쓰는 가산 클립이다.
    uint32 owner = 0;
};

// 읽는 동안 함께 다니는 값이다.
struct ReadContext {
    ObjectRegistry& registry;
    const ObjectAccessContext& access;
    const Skeleton& skeleton;
    Array<PendingClip> pending;
    SharedAnimationClipFailure& failure;
};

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
                      Array<SharedAnimationClip>& clips) noexcept {
    Allocator& allocator = clips.GetAllocator();
    auto data = SharedPtr<AnimationClipData>::TryMake(allocator, allocator);
    if (!data) {
        return Result<void>::Failure(data.Error());
    }

    ObjectHandle base;
    auto package = context.registry.GetOutermost(context.access, source.clip);
    if (!package) {
        return Result<void>::Failure(package.Error());
    }

    const auto readData = [&](const AnimationClip& clip) noexcept {
        base = readBase ? AnimationClipBaseClip(clip) : ObjectHandle{};
        return WithObject<Package>(
            context.registry, context.access, package.Value(), [&](const Package& value) noexcept {
                return ReadAnimationClipData(clip, context.skeleton, value, *data.Value(),
                                             &context.failure.clip);
            });
    };
    if (auto done =
            WithObject<AnimationClip>(context.registry, context.access, source.clip, readData);
        !done) {
        context.failure.index = source.owner;
        return done;
    }

    SharedAnimationClip read;
    read.data = Move(data.Value());
    if (!base.IsNull()) {
        auto index = FindOrAddBaseClip(context.pending, base, source.owner);
        if (!index) {
            return Result<void>::Failure(index.Error());
        }

        read.baseClip = index.Value();
    }

    if (auto pushed = clips.TryPushBack(Move(read)); !pushed) {
        return Result<void>::Failure(pushed.Error());
    }

    return Result<void>::Success();
}

} // namespace shared_animation_clip_reader

Result<void> ReadSharedAnimationClips(ObjectRegistry& registry, const ObjectAccessContext& access,
                                      const Skeleton& skeleton, Span<const ObjectHandle> handles,
                                      Array<SharedAnimationClip>& clips,
                                      SharedAnimationClipFailure& failure) noexcept {
    using namespace shared_animation_clip_reader;
    ReadContext context{registry, access, skeleton, Array<PendingClip>(clips.GetAllocator()),
                        failure};
    for (uint32 index = 0; index < handles.Size(); ++index) {
        if (auto pushed = context.pending.TryPushBack({handles[index], index}); !pushed) {
            return pushed;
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

} // namespace rocks
