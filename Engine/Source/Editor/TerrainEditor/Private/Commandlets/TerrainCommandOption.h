#pragma once

#include <Core/Text/StringView.h>

namespace rocks {

// 명령이 받는 옵션 하나다(Docs/Design/Terrain 8.9.8절 명령줄). value가 있으면 `<name>=<값>`이고,
// flag가 있으면 `<name>`이다. 둘 가운데 하나만 둔다.
struct TerrainCommandOption {
    // "--level"처럼 '='을 뺀 이름이다.
    StringView name;
    StringView* value = nullptr;
    bool* flag = nullptr;
    bool isRequired = false;
    // ReadTerrainCommandOptions가 켠다. 두 번 준 인자와 빠진 인자를 찾는다.
    bool isGiven = false;
};

} // namespace rocks
