#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks::state_tree_fixture {

// 문맥 자동 binding 시험의 instance data다: 문맥 멤버가 struct·객체 참조가 아니다(컴파일 Error —
// Docs/Design/StateTree 7.6절).
ROCKS_STRUCT()
struct BindingBadContextData {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY(BindContext) int32 number = 0;
};

} // namespace rocks::state_tree_fixture
