#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>
#include <StateTree/StateTreeParameterRef.h>

namespace rocks::state_tree_fixture {

// 매개변수 묶음에만 둘 수 있는 매개변수 ref를 노드에 둔 instance다(Docs/Design/StateTree 8.7절 —
// 묶으면 오류).
ROCKS_STRUCT()
struct ParameterRefNodeData {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY() StateTreeParameterRef reference = StateTreeParameterRef::ToOptional<int32>();
};

} // namespace rocks::state_tree_fixture
