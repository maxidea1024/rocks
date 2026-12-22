#pragma once

#include <Core/Memory/Allocator.h>
#include <Core/Text/String.h>
#include <Meta/Annotations.h>

namespace rocks::state_tree_fixture {

// allocator로만 만드는 값 struct다(Docs/Design/StateTree 8.8절): 기본 생성되지 않는 원소의 배열을
// property ref로 읽고 쓰는 시험이 쓴다.
ROCKS_STRUCT()
struct PropertyRefLine {
    ROCKS_GENERATED_BODY()

    explicit PropertyRefLine(Allocator& allocator) noexcept : text(allocator) {
    }

    ROCKS_PROPERTY() String text;
};

} // namespace rocks::state_tree_fixture
