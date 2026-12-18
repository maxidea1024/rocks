#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks::state_tree_fixture {

// 시험 노드의 instance data다(Docs/Design/StateTree 3.10절). 기본값 복사·자리 확인에 쓴다.
ROCKS_STRUCT()
struct TestTaskInstanceData {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY(Edit, Category = "Test") int32 value = 0;
};

} // namespace rocks::state_tree_fixture
