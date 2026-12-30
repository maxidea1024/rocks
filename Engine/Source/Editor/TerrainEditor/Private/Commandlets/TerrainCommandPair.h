#pragma once

#include <Core/Text/StringView.h>

namespace rocks {

// 여러 번 줄 수 있는 옵션 `<이름>=<key>=<value>` 하나다(`--weight=Grass=Grass.png`). 받은 인자의
// 문자열을 빌린다. key에는 '='을 쓸 수 없고 value에는 쓸 수 있다.
struct TerrainCommandPair {
    StringView key;
    StringView value;
};

} // namespace rocks
