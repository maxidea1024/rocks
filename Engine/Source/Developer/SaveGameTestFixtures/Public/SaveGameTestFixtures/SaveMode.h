#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks::save_game_fixture {

// 저장된 값이 없는 enum 값일 때를 본다.
ROCKS_ENUM()
enum class SaveMode : uint8 {
    Easy = 0,
    Hard = 1
};

} // namespace rocks::save_game_fixture
