#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Meta/Annotations.h>

namespace rocks::state_tree_fixture {

// 복사가 allocator를 거치는 condition instance다(Docs/Design/StateTree 4.14절 — 평가 범위 instance
// 만들기 실패 시험). payload가 비어 있지 않으면 복사가 할당한다.
ROCKS_STRUCT()
struct ProbeAllocatingInstanceData {
    ROCKS_GENERATED_BODY()

    explicit ProbeAllocatingInstanceData(Allocator& allocator) noexcept : payload(allocator) {
    }

    ROCKS_PROPERTY(Edit, Category = "Test") int32 value = 0;
    ROCKS_PROPERTY(Edit, Category = "Test") Array<int32> payload;
};

} // namespace rocks::state_tree_fixture
