#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Meta/Annotations.h>
#include <StateTree/StateTreeDelegateDispatcher.h>
#include <StateTree/StateTreeDelegateListener.h>
#include <StateTreeTestFixtures/DelegateLinkData.h>

namespace rocks::state_tree_fixture {

// delegate 시험의 instance data다(Docs/Design/StateTree 9.12절): 알리는 쪽 둘과 듣는 쪽 둘,
// 안쪽 struct와 배열의 것.
ROCKS_STRUCT()
struct DelegateData {
    ROCKS_GENERATED_BODY()

    explicit DelegateData(Allocator& allocator) noexcept : links(allocator) {
    }

    ROCKS_PROPERTY() StateTreeDelegateDispatcher first;
    ROCKS_PROPERTY() StateTreeDelegateDispatcher second;
    ROCKS_PROPERTY() StateTreeDelegateListener listener;
    ROCKS_PROPERTY() StateTreeDelegateListener other;
    ROCKS_PROPERTY() DelegateLinkData link;
    ROCKS_PROPERTY() Array<DelegateLinkData> links;
    ROCKS_PROPERTY() int32 count = 0;
};

} // namespace rocks::state_tree_fixture
