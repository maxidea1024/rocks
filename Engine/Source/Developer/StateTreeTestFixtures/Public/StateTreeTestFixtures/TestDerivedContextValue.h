#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>
#include <StateTreeTestFixtures/TestContextValue.h>

namespace rocks::state_tree_fixture {

// TestContextValue 파생 struct다(호환 판정 IsA 시험 — Docs/Design/StateTree 6.7절).
ROCKS_STRUCT()
struct TestDerivedContextValue : public TestContextValue {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY(Edit, Category = "Test") int32 extra = 0;
};

} // namespace rocks::state_tree_fixture
