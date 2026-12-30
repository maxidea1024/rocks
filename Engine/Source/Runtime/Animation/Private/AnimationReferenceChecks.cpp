#include "AnimationInternal.h"

#include <Animation/AnimationClip.generated.h>
#include <Animation/Skeleton.h>
#include <Object/ObjectRegistry.h>

// 컴포지션과 애니메이션 블렌드의 검증이 함께 쓰는 참조 검사다(Docs/Design/AnimationComposition
// 4.3절, Docs/Design/AnimationBlend 3.2절).
namespace rocks::animation_detail {

Result<bool> HasMatchingBaseClip(ObjectRegistry& registry, const ObjectAccessContext& access,
                                 const AnimationClip& clip, ObjectHandle skeleton) noexcept {
    const ObjectHandle base = AnimationClipBaseClip(clip);
    if (base.IsNull()) {
        return Result<bool>::Success(true);
    }

    auto borrowed = registry.Resolve<AnimationClip>(access, base);
    if (!borrowed) {
        return Result<bool>::Failure(borrowed.Error());
    }

    auto value = borrowed.Value().Get();
    if (!value) {
        return Result<bool>::Failure(value.Error());
    }

    return Result<bool>::Success(value.Value()->skeleton.Handle() == skeleton);
}

const BoneBlendProfile* FindBlendProfile(const Skeleton& skeleton, Name name) noexcept {
    for (const BoneBlendProfile& profile : skeleton.blendProfiles) {
        if (profile.name == name) {
            return &profile;
        }
    }

    return nullptr;
}

} // namespace rocks::animation_detail
