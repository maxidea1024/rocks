#pragma once

#include <AnimationGraph/Nodes/AnimationSelectBlend.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Text/Name.h>
#include <Meta/Annotations.h>

namespace rocks {

// 이름으로 고르는 노드의 속성이다(Docs/Design/AnimationGraph 14.8절).
ROCKS_STRUCT()
struct AnimationSelectByNameProperties {
    ROCKS_GENERATED_BODY()

    explicit AnimationSelectByNameProperties(Allocator& allocator) noexcept : names(allocator) {
    }

    // 입력마다의 이름이다. 비었거나 겹치면 컴파일이 실패한다. 어느 것과도 다른 값이면 Default
    // 입력을 고른다.
    ROCKS_PROPERTY(Edit, Category = "Select", FixedSize, MaxElements = 64) Array<Name> names;
    ROCKS_PROPERTY(Edit, Category = "Select") AnimationSelectBlend blend;
};

} // namespace rocks
