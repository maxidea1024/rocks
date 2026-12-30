#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks::state_tree_fixture {

// 문맥·외부 data 시험 struct다(Docs/Design/StateTree 6.7절).
ROCKS_STRUCT()
struct TestContextValue {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY(Edit, Category = "Test") int32 value = 0;
};

} // namespace rocks::state_tree_fixture
