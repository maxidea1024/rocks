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

// 그래프가 바로 재생하는 클립, 쓰는 블렌드 안의 클립, 부르는 그래프의 클립이다. 부르는 깊이와
// 그래프 수에 상한이 있어 재귀가 깊어지지 않는다.
bool HasEvents(const AnimationGraphData& graph) noexcept {
    for (const SharedPtr<const AnimationBlendData>& used : graph.blends) {
        if (HasEvents(used->clips.View())) {
            return true;
        }
    }

    for (const SharedPtr<const AnimationGraphData>& called : graph.graphs) {
        if (HasEvents(*called)) {
            return true;
        }
    }

    return HasEvents(graph.clips.View());
}

const AnimationClipData* Find(const AnimationGraphData& graph, const void* data) noexcept {
    const AnimationClipData* found = Find(graph.clips.View(), data);
    for (usize index = 0; found == nullptr && index < graph.blends.Size(); ++index) {
        found = Find(graph.blends[index]->clips.View(), data);
    }

    for (usize index = 0; found == nullptr && index < graph.graphs.Size(); ++index) {
        found = Find(*graph.graphs[index], data);
    }

    return found;
}

} // namespace skeletal_mesh_animation_source

bool SkeletalMeshAnimationSource::HasEvents() const noexcept {
    if (clip) {
        return !clip->events.IsEmpty();
    }

    if (blend) {
        return skeletal_mesh_animation_source::HasEvents(blend->clips.View());
    }

    for (usize index = 0; layers && index < layers->graphs.Size(); ++index) {
        if (skeletal_mesh_animation_source::HasEvents(*layers->graphs[index])) {
            return true;
        }
    }

    return graph && skeletal_mesh_animation_source::HasEvents(*graph);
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

    const AnimationClipData* found =
        graph ? skeletal_mesh_animation_source::Find(*graph, eventSource) : nullptr;
    for (usize index = 0; found == nullptr && layers && index < layers->graphs.Size(); ++index) {
        found = skeletal_mesh_animation_source::Find(*layers->graphs[index], eventSource);
    }

    return found;
}

} // namespace rocks
