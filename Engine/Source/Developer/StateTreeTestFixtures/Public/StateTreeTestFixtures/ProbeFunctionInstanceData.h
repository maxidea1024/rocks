#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks::state_tree_fixture {

// ProbeFunction이 left에 곱하는 수다(result = left * 이 값 + right — 두 입력을 자리로 가른다).
inline constexpr int32 ProbeFunctionScale = 10;

// 시험 property function의 instance data다(Docs/Design/StateTree 10.7절).
ROCKS_STRUCT()
struct ProbeFunctionInstanceData {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY(Edit, Category = "Test") int32 left = 0;
    ROCKS_PROPERTY(Edit, Category = "Test") int32 right = 0;
    ROCKS_PROPERTY(BindOutput) int32 result = 0;
};

} // namespace rocks::state_tree_fixture
