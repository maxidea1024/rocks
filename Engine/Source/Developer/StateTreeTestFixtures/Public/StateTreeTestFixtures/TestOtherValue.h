#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks::state_tree_fixture {

// TestContextValue와 관계없는 struct다(형식 다름 시험 — Docs/Design/StateTree 6.7절).
ROCKS_STRUCT()
struct TestOtherValue {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY(Edit, Category = "Test") int32 other = 0;
};

} // namespace rocks::state_tree_fixture
