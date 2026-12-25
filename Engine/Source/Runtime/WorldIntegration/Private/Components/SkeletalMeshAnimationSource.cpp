#include "SkeletalMeshAnimationSource.h"

namespace rocks {

namespace skeletal_mesh_animation_source {

bool HasEvents(Span<const SharedAnimationClip> clips) noexcept {
    for (const SharedAnimationClip& shared : clips) {
        if (!shared.data->events.IsEmpty()) {
            return true;
        }
    }

    return false;
}

const AnimationClipData* Find(Span<const SharedAnimationClip> clips, const void* data) noexcept {
    for (const SharedAnimationClip& shared : clips) {
        if (shared.data.Get() == data) {
            return shared.data.Get();
        }
    }

    return nullptr;
}

} // namespace skeletal_mesh_animation_source

bool SkeletalMeshAnimationSource::HasEvents() const noexcept {
    if (clip) {
        return !clip->events.IsEmpty();
    }

    if (blend) {
        return skeletal_mesh_animation_source::HasEvents(blend->clips.View());
    }

    if (!graph) {
        return false;
    }

    for (const SharedPtr<const AnimationBlendData>& used : graph->blends) {
        if (skeletal_mesh_animation_source::HasEvents(used->clips.View())) {
            return true;
        }
    }

    return skeletal_mesh_animation_source::HasEvents(graph->clips.View());
}

const AnimationClipData*
SkeletalMeshAnimationSource::FindClip(const void* eventSource) const noexcept {
    if (clip) {
        const AnimationClipData* data = clip.Get();
        return data == eventSource ? data : nullptr;
    }

    if (blend) {
        return skeletal_mesh_animation_source::Find(blend->clips.View(), eventSource);
    }

    if (!graph) {
        return nullptr;
    }

    // 그래프가 바로 재생하는 클립과, 그래프가 쓰는 블렌드 안의 클립이다.
    const AnimationClipData* found =
        skeletal_mesh_animation_source::Find(graph->clips.View(), eventSource);
    for (usize index = 0; found == nullptr && index < graph->blends.Size(); ++index) {
        found =
            skeletal_mesh_animation_source::Find(graph->blends[index]->clips.View(), eventSource);
    }

    return found;
}

} // namespace rocks
