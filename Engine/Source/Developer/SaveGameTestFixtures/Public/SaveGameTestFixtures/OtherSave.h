#pragma once

#include <SaveGame/SaveData.h>

namespace rocks::save_game_fixture {

// HeroSave가 아닌 저장 객체다(기대한 클래스와 다른 파일).
ROCKS_CLASS()
class OtherSave final : public SaveData {
    ROCKS_GENERATED_BODY()

public:
    ROCKS_PROPERTY() uint32 score = 0;
};

} // namespace rocks::save_game_fixture
