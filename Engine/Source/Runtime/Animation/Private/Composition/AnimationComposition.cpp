#include <Animation/Composition/AnimationComposition.h>

#include <Animation/AnimationClip.generated.h>
#include <Animation/Composition/AnimationComposition.generated.h>
#include <Animation/Skeleton.h>
#include <Object/ObjectRegistry.h>

// 애니메이션 컴포지션의 기본값 채우기와 클립 목록이다(Docs/Design/AnimationComposition 4.1절).
namespace rocks {

Result<void> InitializeAnimationComposition(AnimationComposition& composition,
                                            NamePool& names) noexcept {
    if (!composition.slotTracks.IsEmpty() || !composition.sections.IsEmpty()) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    auto slot = names.TryIntern(DefaultAnimationSlotName);
    if (!slot) {
        return Result<void>::Failure(slot.Error());
    }

    auto section = names.TryIntern(DefaultAnimationCompositionSectionName);
    if (!section) {
        return Result<void>::Failure(section.Error());
    }

    if (auto reserved = composition.slotTracks.TryReserve(1); !reserved) {
        return reserved;
    }

    if (auto reserved = composition.sections.TryReserve(1); !reserved) {
        return reserved;
    }

    AnimationCompositionSlotTrack track(composition.slotTracks.GetAllocator());
    track.slot = slot.Value();
    AnimationCompositionSection first;
    first.name = section.Value();
    // 자리를 이미 잡아 실패하지 않는다.
    (void)composition.slotTracks.TryPushBack(Move(track));
    (void)composition.sections.TryPushBack(first);
    return Result<void>::Success();
}

Result<uint32> AddAnimationCompositionClip(ObjectRegistry& registry,
                                           const ObjectAccessContext& access,
                                           ObjectHandle composition, ObjectHandle clip) noexcept {
    if (clip.IsNull()) {
        return Result<uint32>::Failure(ErrorCode::InvalidArgument);
    }

    auto borrowed = registry.ResolveForWrite<AnimationComposition>(access, composition);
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

    if (auto added = registry.AddReference(access, composition, clips, clip); !added) {
        return Result<uint32>::Failure(added.Error());
    }

    return Result<uint32>::Success(static_cast<uint32>(index));
}

} // namespace rocks
