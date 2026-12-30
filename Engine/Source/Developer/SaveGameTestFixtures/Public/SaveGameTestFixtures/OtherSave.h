#pragma once

#include <SaveGame/SaveData.h>

namespace rocks::save_game_fixture {

// HeroSave가 아닌 저장 객체다(기대한 클래스와 다른 파일). 버전을 마이그레이션 없이 올린 클래스다.
ROCKS_CLASS(Version = 2)
class OtherSave : public SaveData {
    ROCKS_GENERATED_BODY()

public:
    using SaveData::SaveData;

    ROCKS_PROPERTY() uint32 score = 0;
};

} // namespace rocks::save_game_fixture
