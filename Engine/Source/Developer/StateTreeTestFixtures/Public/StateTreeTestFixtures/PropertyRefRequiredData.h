#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>
#include <StateTree/StateTreePropertyRef.h>

namespace rocks::state_tree_fixture {

// 꼭 묶어야 하는 property ref가 있는 시험 instance data다(Docs/Design/StateTree 8.8절).
ROCKS_STRUCT()
struct PropertyRefRequiredData {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY() StateTreePropertyRef count = StateTreePropertyRef::To<int32>();
};

} // namespace rocks::state_tree_fixture
