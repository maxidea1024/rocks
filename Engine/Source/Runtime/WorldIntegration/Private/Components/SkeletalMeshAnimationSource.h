#pragma once

#include <Core/Memory/SharedPtr.h>
#include <Object/AssetId.h>
#include <WorldIntegration/Components/AnimationBlendShared.h>
#include <WorldIntegration/Components/AnimationClipShared.h>
#include <WorldIntegration/Components/AnimationGraphShared.h>

#include "SkeletalMeshLayerClips.h"

namespace rocks {

// 단일 재생이나 애니메이션 그래프가 쓰는 재생 자료 하나다. 셋 가운데 하나만 있고, 로드 전이면 모두
// 없다.
// 이벤트를 내는 동안 이 값을 쥐므로, 처리기가 에셋을 바꿔도 이벤트의 배열이 살아 있다.
struct SkeletalMeshAnimationSource {
    // 자료를 읽은 에셋이다. 로그에 쓴다.
    AssetId asset;
    SharedPtr<const AnimationClipShared> clip;
    SharedPtr<const AnimationBlendShared> blend;
    SharedPtr<const AnimationGraphShared> graph;
    // 그래프의 레이어에 넣은 것이다. 없을 수 있다.
    SharedPtr<const SkeletalMeshLayerClips> layers;

    bool IsEmpty() const noexcept {
        return !clip && !blend && !graph;
    }

    // 같은 자료인지 견줄 주소다.
    const void* Identity() const noexcept {
        if (clip) {
            return clip.Get();
        }

        return blend ? static_cast<const void*>(blend.Get())
                     : static_cast<const void*>(graph.Get());
    }

    // 낼 이벤트가 하나라도 있는지다.
    bool HasEvents() const noexcept;

    // QueuedClipEvent::source가 가리키는 클립이다. 이 자료의 클립이 아니면 nullptr이다.
    const AnimationClipData* FindClip(const void* eventSource) const noexcept;
};

} // namespace rocks
