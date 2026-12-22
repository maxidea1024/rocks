#pragma once

#include <Meta/Annotations.h>
#include <StateTree/StateTreeDelegateListener.h>

namespace rocks::state_tree_fixture {

// 반드시 이어야 하는 listener다(Docs/Design/StateTree 9.12절).
ROCKS_STRUCT()
struct DelegateUsageData {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY(BindInput) StateTreeDelegateListener required;
};

} // namespace rocks::state_tree_fixture
