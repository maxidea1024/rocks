#pragma once

#include <Meta/Annotations.h>
#include <StateTree/StateTreeDelegateDispatcher.h>
#include <StateTree/StateTreeDelegateListener.h>

namespace rocks::state_tree_fixture {

// DelegateData 안쪽의 delegate 멤버다(Docs/Design/StateTree 9.12절 — 안쪽 경로와 배열 원소 시험).
ROCKS_STRUCT()
struct DelegateLinkData {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY() StateTreeDelegateDispatcher dispatcher;
    ROCKS_PROPERTY() StateTreeDelegateListener listener;
};

} // namespace rocks::state_tree_fixture
