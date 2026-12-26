#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>
#include <StateTree/StateTreeParameterRef.h>

namespace rocks::state_tree_fixture {

// 매개변수 ref 하나를 가진 노드의 instance다(Docs/Design/StateTree 8.7·13.11절). 매개변수 묶음의
// 멤버로도 쓴다.
ROCKS_STRUCT()
struct ParameterRefNodeData {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY() StateTreeParameterRef reference = StateTreeParameterRef::ToOptional<int32>();
};

} // namespace rocks::state_tree_fixture
