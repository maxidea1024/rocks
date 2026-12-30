#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Meta/Annotations.h>
#include <StateTree/StateTreePropertyRef.h>
#include <StateTreeTestFixtures/BindingUsageData.h>
#include <StateTreeTestFixtures/TestContextValue.h>
#include <StateTreeTestFixtures/TestDerivedContextValue.h>

namespace rocks::state_tree_fixture {

// property ref가 가리키는 노드의 instance data다(Docs/Design/StateTree 8.8절): 출력 멤버, 출력이
// 아닌 멤버, 안쪽 멤버만 출력인 struct, 이어 갈 ref.
ROCKS_STRUCT()
struct PropertyRefSourceData {
    ROCKS_GENERATED_BODY()

    explicit PropertyRefSourceData(Allocator& allocator) noexcept : counts(allocator) {
    }

    ROCKS_PROPERTY(BindOutput) int32 result = 0;
    ROCKS_PROPERTY(BindOutput) float amount = 0.0f;
    ROCKS_PROPERTY(BindOutput) uint8 ready : 1 = 0;
    ROCKS_PROPERTY(BindOutput) uint8 done : 1 = 0;
    ROCKS_PROPERTY(BindOutput) TestContextValue inner;
    ROCKS_PROPERTY(BindOutput) TestDerivedContextValue derived;
    ROCKS_PROPERTY(BindOutput) Array<int32> counts;
    ROCKS_PROPERTY() int32 plain = 0;
    ROCKS_PROPERTY() BindingUsageData usage;
    ROCKS_PROPERTY() StateTreePropertyRef chain = StateTreePropertyRef::ToOptional<int32>();
};

} // namespace rocks::state_tree_fixture
