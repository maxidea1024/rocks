#pragma once

#include <Meta/Annotations.h>
#include <Object/Object.h>

namespace rocks::save_game_fixture {

// SaveData가 아닌 객체다(참조 대상과 잘못된 저장 대상).
ROCKS_CLASS()
class PlainObject final : public Object {
    ROCKS_GENERATED_BODY()

public:
    ROCKS_PROPERTY() uint32 number = 0;
};

} // namespace rocks::save_game_fixture
