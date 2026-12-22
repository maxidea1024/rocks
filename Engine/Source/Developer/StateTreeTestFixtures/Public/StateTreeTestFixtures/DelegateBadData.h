#pragma once

#include <Meta/Annotations.h>
#include <StateTree/StateTreeDelegateListener.h>

namespace rocks::state_tree_fixture {

// 컴파일이 거부하는 용도 플래그의 listener다(Docs/Design/StateTree 9.12절).
ROCKS_STRUCT()
struct DelegateBadData {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY(BindOutput) StateTreeDelegateListener output;
};

} // namespace rocks::state_tree_fixture
