#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks::state_tree_fixture {

// 음수와 32 bit를 넘는 값을 가진 enum이다(StateTreeAnyEnum 시험 — Docs/Design/StateTree 11.13절).
ROCKS_ENUM()
enum class TestWideEnum : int64 {
    Low = -5,
    High = 1099511627776
};

} // namespace rocks::state_tree_fixture
