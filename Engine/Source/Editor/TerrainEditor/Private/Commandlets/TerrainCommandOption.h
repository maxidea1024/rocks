#pragma once

#include "TerrainCommandPair.h"

#include <Core/Containers/Array.h>
#include <Core/Text/StringView.h>

namespace rocks {

// 명령이 받는 옵션 하나다(Docs/Design/Terrain 8.9.8절 명령줄). value가 있으면 `<name>=<값>`이고,
// flag가 있으면 `<name>`이다. pairs가 있으면 `<name>=<key>=<value>`이고 여러 번 줄 수 있다. 셋
// 가운데 하나만 둔다.
struct TerrainCommandOption {
    // "--level"처럼 '='을 뺀 이름이다.
    StringView name;
    StringView* value = nullptr;
    bool* flag = nullptr;
    // 준 차례로 더한다. 같은 key(대소문자 무시)는 두 번 줄 수 없다.
    Array<TerrainCommandPair>* pairs = nullptr;
    bool isRequired = false;
    // ReadTerrainCommandOptions가 켠다. 두 번 준 인자와 빠진 인자를 찾는다.
    bool isGiven = false;
};

} // namespace rocks
