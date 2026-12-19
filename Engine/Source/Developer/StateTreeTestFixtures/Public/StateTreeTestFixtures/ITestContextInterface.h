#pragma once

#include <Meta/Annotations.h>

namespace rocks::state_tree_fixture {

// 문맥 data interface 서술 시험의 마커 interface다(Docs/Design/StateTree 6.7절).
ROCKS_INTERFACE()
struct ITestContextInterface {
    ROCKS_GENERATED_BODY()
};

} // namespace rocks::state_tree_fixture
