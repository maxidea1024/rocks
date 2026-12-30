#pragma once

#include <AnimationGraph/AnimationGraphData.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/SharedPtr.h>

namespace rocks {

// 레이어에 넣은 그래프의 자료다(Docs/Design/AnimationGraph 19.8절). 만든 뒤 바꾸지 않는다. 이벤트를
// 내는 쪽이 함께 쥐므로, 처리기가 레이어를 바꿔도 물러난 그래프의 클립이 살아 있다.
struct SkeletalMeshLayerClips {
    explicit SkeletalMeshLayerClips(Allocator& allocator) noexcept : graphs(allocator) {
    }

    Array<SharedPtr<const AnimationGraphData>> graphs;
};

} // namespace rocks
