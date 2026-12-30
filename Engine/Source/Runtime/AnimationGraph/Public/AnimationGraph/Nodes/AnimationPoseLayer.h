#pragma once

#include <Animation/BranchFilter.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Text/Name.h>
#include <Meta/Annotations.h>

namespace rocks {

// 본별 섞기의 층 하나다(AnimationLayeredBlendProperties). 노드의 방식에 따라 둘 가운데 하나를 쓴다.
ROCKS_STRUCT()
struct AnimationPoseLayer {
    ROCKS_GENERATED_BODY()

    explicit AnimationPoseLayer(Allocator& allocator) noexcept : branches(allocator) {
    }

    // Branch일 때 덮는 가지다. 앞에서부터 적용한다.
    ROCKS_PROPERTY(Edit, Category = "Layer") Array<BranchFilter> branches;
    // Mask일 때 쓰는 스켈레톤의 블렌드 마스크다.
    ROCKS_PROPERTY(Edit, Category = "Layer", DisplayName = "Blend Mask") Name mask;
};

} // namespace rocks
