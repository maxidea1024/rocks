#include "SkeletalMeshAnimationSource.h"

namespace rocks {

bool SkeletalMeshAnimationSource::HasEvents() const noexcept {
    if (clip) {
        return !clip->events.IsEmpty();
    }

    if (blend) {
        for (const SharedAnimationClip& shared : blend->clips) {
            if (!shared.data->events.IsEmpty()) {
                return true;
            }
        }
    }

    return false;
}

const AnimationClipData*
SkeletalMeshAnimationSource::FindClip(const void* eventSource) const noexcept {
    if (clip) {
        const AnimationClipData* data = clip.Get();
        return data == eventSource ? data : nullptr;
    }

    if (blend) {
        for (const SharedAnimationClip& shared : blend->clips) {
            if (shared.data.Get() == eventSource) {
                return shared.data.Get();
            }
        }
    }

    return nullptr;
}

} // namespace rocks
