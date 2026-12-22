#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks::state_tree_fixture {

// probe task·evaluator가 콜백마다 result에 쓰는 값의 덧셈 수다(result = value + 이 값 — binding
// 출력 시험, Docs/Design/StateTree 7.10절).
inline constexpr int32 TestOutputOffset = 100;

// 시험 노드의 instance data다(Docs/Design/StateTree 3.10절). 기본값 복사·자리 확인에 쓴다. result는
// binding 출력 칸이다(7.3절 BindOutput).
ROCKS_STRUCT()
struct TestTaskInstanceData {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY(Edit, Category = "Test") int32 value = 0;
    ROCKS_PROPERTY(BindOutput) int32 result = 0;
};

} // namespace rocks::state_tree_fixture
