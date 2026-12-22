#pragma once

#include <StateTree/Runtime/StateTreeRuntimeTask.h>

namespace rocks::gameplay_state_tree_fixture {

// TestAiTask의 실행 노드다(계속 돈다).
class TestAiTaskRuntime final : public StateTreeRuntimeTask {};

} // namespace rocks::gameplay_state_tree_fixture
