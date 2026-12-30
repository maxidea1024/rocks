#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks::save_game_fixture {

// 저장 객체 안의 struct다. 버전이 2라서 옛 버전(마이그레이션 없음)과 새 버전을 다 시험할 수 있다.
ROCKS_STRUCT(Version = 2)
struct SaveStats {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY() uint32 kills = 0;
    ROCKS_PROPERTY(Transient) uint32 streak = 3;
};

} // namespace rocks::save_game_fixture
