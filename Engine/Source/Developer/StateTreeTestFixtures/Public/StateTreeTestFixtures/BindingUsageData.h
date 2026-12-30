#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks::state_tree_fixture {

// property binding 용도 마커 시험의 instance data다(Docs/Design/StateTree 7.6절): 필수 입력·선택
// 입력·출력 멤버.
ROCKS_STRUCT()
struct BindingUsageData {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY(BindInput) int32 required = 0;
    ROCKS_PROPERTY(BindInput, BindOptional) int32 optional = 0;
    ROCKS_PROPERTY(BindOutput) int32 result = 0;
    ROCKS_PROPERTY() int32 plain = 0;
};

} // namespace rocks::state_tree_fixture
