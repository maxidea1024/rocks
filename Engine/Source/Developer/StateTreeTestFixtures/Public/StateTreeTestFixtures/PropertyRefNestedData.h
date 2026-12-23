#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Meta/Annotations.h>
#include <Object/InstancedStruct.h>
#include <StateTreeTestFixtures/PropertyRefBadData.h>
#include <StateTreeTestFixtures/PropertyRefRequiredData.h>

namespace rocks::state_tree_fixture {

// property ref가 첫 단계 멤버가 아닌 시험 instance data다(Docs/Design/StateTree 8.8절): 배열 원소와
// 안쪽 struct의 ref, 그리고 ref가 가리킬 InstancedStruct 출력.
ROCKS_STRUCT()
struct PropertyRefNestedData {
    ROCKS_GENERATED_BODY()

    explicit PropertyRefNestedData(Allocator& allocator) noexcept : items(allocator) {
    }

    ROCKS_PROPERTY(BindOutput) InstancedStruct<> box;
    ROCKS_PROPERTY() Array<PropertyRefRequiredData> items;
    // 용도 플래그는 바깥 struct의 것이다(안쪽 ref에는 없다).
    ROCKS_PROPERTY(BindInput, BindOptional) PropertyRefRequiredData input;
    // 안쪽 ref에 용도 플래그가 있다.
    ROCKS_PROPERTY() PropertyRefBadData bad;
};

} // namespace rocks::state_tree_fixture
