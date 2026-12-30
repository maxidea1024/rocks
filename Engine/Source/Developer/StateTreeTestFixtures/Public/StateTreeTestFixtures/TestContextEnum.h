#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks::state_tree_fixture {

// 문맥·외부 data가 될 수 없는 enum이다(종류 Error 시험 — Docs/Design/StateTree 6.7절).
ROCKS_ENUM()
enum class TestContextEnum : uint8 {
    First,
    Second
};

} // namespace rocks::state_tree_fixture
