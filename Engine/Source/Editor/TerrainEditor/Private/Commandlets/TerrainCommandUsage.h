#pragma once

#include <Core/Text/StringView.h>

namespace rocks {

// 명령의 인자가 틀린 까닭이다(Docs/Design/Terrain 8.9.8절 명령줄).
struct TerrainCommandUsage {
    // 까닭이다(영어, 상수).
    StringView reason;
    // 틀린 인자나 빠진 옵션의 이름이다. 받은 인자의 것이라 명령이 끝날 때까지 산다.
    StringView argument;
};

} // namespace rocks
