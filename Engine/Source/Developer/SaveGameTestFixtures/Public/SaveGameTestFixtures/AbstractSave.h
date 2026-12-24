#pragma once

#include <SaveGame/SaveData.h>

namespace rocks::save_game_fixture {

// 만들 수 없는 저장 클래스다. 스크립트가 새로 만들려 하면 링크가 거부하는지 본다.
ROCKS_CLASS(Abstract)
class AbstractSave : public SaveData {
    ROCKS_GENERATED_BODY()

public:
    using SaveData::SaveData;

    ROCKS_PROPERTY() uint32 score = 0;
};

} // namespace rocks::save_game_fixture
