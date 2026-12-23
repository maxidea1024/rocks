#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>
#include <StateTreeTestFixtures/ParameterRefNodeData.h>

namespace rocks::state_tree_fixture {

// 매개변수 ref를 담은 struct를 통째로 받고 내보내는 노드 instance다(Docs/Design/StateTree 8.7절 —
// 복사가 ref의 번호를 옮겨 순환을 만드는 시험).
ROCKS_STRUCT()
struct ParameterRefCopyData {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY(BindInput) ParameterRefNodeData input;
    ROCKS_PROPERTY(BindOutput) ParameterRefNodeData output;
};

} // namespace rocks::state_tree_fixture
