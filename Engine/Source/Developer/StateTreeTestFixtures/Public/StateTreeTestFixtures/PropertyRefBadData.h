#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>
#include <StateTree/StateTreePropertyRef.h>

namespace rocks::state_tree_fixture {

// 컴파일이 거부하는 property ref들이다(Docs/Design/StateTree 8.8절).
ROCKS_STRUCT()
struct PropertyRefBadData {
    ROCKS_GENERATED_BODY()

    // 용도 플래그가 있는 ref다.
    ROCKS_PROPERTY(BindInput)
    StateTreePropertyRef input = StateTreePropertyRef::ToOptional<int32>();
    // 받는 형식이 없는 ref다.
    ROCKS_PROPERTY() StateTreePropertyRef untyped;
};

} // namespace rocks::state_tree_fixture
