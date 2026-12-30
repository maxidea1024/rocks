#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Meta/Annotations.h>
#include <StateTree/StateTreeParameterRef.h>
#include <StateTreeTestFixtures/TestContextEnum.h>
#include <StateTreeTestFixtures/TestContextValue.h>

namespace rocks::state_tree_fixture {

// 매개변수 ref를 배열로 가진 노드의 instance다(Docs/Design/StateTree 13.11절). 가리킬 형식은 시험이
// 정한다. 뒤의 멤버는 다른 노드의 ref가 가리키는 C++ 값이다.
ROCKS_STRUCT()
struct ParameterRefListData {
    ROCKS_GENERATED_BODY()

    explicit ParameterRefListData(Allocator& allocator) noexcept
        : entries(allocator), modes(allocator), labels(allocator) {
    }

    ROCKS_PROPERTY() Array<StateTreeParameterRef> entries;
    ROCKS_PROPERTY(BindOutput) uint8 flag : 1 = 0;
    ROCKS_PROPERTY(BindOutput) uint8 neighbor : 1 = 0;
    ROCKS_PROPERTY(BindOutput) Array<TestContextEnum> modes;
    ROCKS_PROPERTY(BindOutput) Array<TestContextValue> labels;
};

} // namespace rocks::state_tree_fixture
