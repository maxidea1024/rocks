#pragma once

#include <Localization/Text.h>

namespace rocks {

// edit layer 목록의 일 하나를 지금 할 수 있는지다(TerrainEditLayerEditing::Check).
struct TerrainEditLayerCheck {
    bool isAllowed = false;
    // 할 수 있으면 하는 일의 글이고, 없으면 까닭이다. 단추와 메뉴의 툴팁이 그대로 보인다.
    Text toolTip;
};

} // namespace rocks
