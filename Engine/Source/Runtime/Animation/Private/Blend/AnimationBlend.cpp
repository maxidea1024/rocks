#include <Animation/Blend/AnimationBlend.h>

#include <Animation/AnimationClip.generated.h>
#include <Animation/Blend/AnimationBlend.generated.h>
#include <Object/ObjectRegistry.h>

// 애니메이션 블렌드의 기본값 채우기와 클립 목록이다(Docs/Design/AnimationBlend 3.1절).
namespace rocks {

Result<void> InitializeAnimationBlend(AnimationBlend& blend, uint32 axisCount) noexcept {
    if (axisCount == 0 || axisCount > AnimationBlendMaxAxes) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (!blend.axes.IsEmpty()) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    return blend.axes.TryResize(axisCount);
}

Result<uint32> AddAnimationBlendClip(ObjectRegistry& registry, const ObjectAccessContext& access,
                                     ObjectHandle blend, ObjectHandle clip) noexcept {
    if (clip.IsNull()) {
        return Result<uint32>::Failure(ErrorCode::InvalidArgument);
    }

    auto borrowed = registry.ResolveForWrite<AnimationBlend>(access, blend);
    if (!borrowed) {
        return Result<uint32>::Failure(borrowed.Error());
    }

    auto value = borrowed.Value().Get();
    if (!value) {
        return Result<uint32>::Failure(value.Error());
    }

    ObjectRefArray<AnimationClip>& clips = value.Value()->clips;
    const usize index = clips.IndexOf(clip);
    if (index != clips.Size()) {
        return Result<uint32>::Success(static_cast<uint32>(index));
    }

    if (auto added = registry.AddReference(access, blend, clips, clip); !added) {
        return Result<uint32>::Failure(added.Error());
    }

    return Result<uint32>::Success(static_cast<uint32>(index));
}

} // namespace rocks
