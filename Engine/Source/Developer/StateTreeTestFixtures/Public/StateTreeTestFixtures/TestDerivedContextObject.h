#pragma once

#include <Meta/Annotations.h>
#include <StateTreeTestFixtures/TestContextObject.h>

namespace rocks::state_tree_fixture {

// TestContextObject 파생 클래스다(호환 판정 IsA 시험 — Docs/Design/StateTree 6.7절).
ROCKS_CLASS()
class TestDerivedContextObject final : public TestContextObject {
    ROCKS_GENERATED_BODY()
};

} // namespace rocks::state_tree_fixture
