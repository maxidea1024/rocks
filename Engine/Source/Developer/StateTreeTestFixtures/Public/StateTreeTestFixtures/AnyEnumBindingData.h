#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Meta/Annotations.h>
#include <StateTree/StateTreeAnyEnum.h>

namespace rocks::state_tree_fixture {

// 아무 enum 값의 binding 자리를 시험하는 instance data다(Docs/Design/StateTree 11.8절): 출력 멤버와
// 배열 원소.
ROCKS_STRUCT()
struct AnyEnumBindingData {
    ROCKS_GENERATED_BODY()

    explicit AnyEnumBindingData(Allocator& allocator) noexcept : items(allocator) {
    }

    ROCKS_PROPERTY(BindOutput) StateTreeAnyEnum output;
    ROCKS_PROPERTY() Array<StateTreeAnyEnum> items;
};

} // namespace rocks::state_tree_fixture
