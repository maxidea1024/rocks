#pragma once

#include <AnimationGraph/Nodes/AnimationRandomEntry.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Meta/Annotations.h>

namespace rocks {

// 무작위 재생 노드의 속성이다(Docs/Design/AnimationGraph 17.7절, UE FAnimNode_RandomPlayer).
ROCKS_STRUCT()
struct AnimationPlayRandomProperties {
    ROCKS_GENERATED_BODY()

    explicit AnimationPlayRandomProperties(Allocator& allocator) noexcept : entries(allocator) {
    }

    // 재생할 클립이다. 하나 이상 있어야 한다. 가산 클립과 보통 클립을 함께 넣지 못한다.
    ROCKS_PROPERTY(Edit, Category = "Random", MaxElements = 32) Array<AnimationRandomEntry> entries;
    // 모두 한 번씩 재생한 뒤에 순서를 다시 섞는다.
    ROCKS_PROPERTY(Edit, Category = "Random", DisplayName = "Shuffle Mode") bool shuffle = false;
    // 켜면 상태 기계의 자동 전이와 남은 시간이 이 재생을 세지 않는다.
    ROCKS_PROPERTY(Edit, Category = "Random", DisplayName = "Ignore for Automatic Transitions")
    bool ignoreForAutomatic = false;
};

} // namespace rocks
