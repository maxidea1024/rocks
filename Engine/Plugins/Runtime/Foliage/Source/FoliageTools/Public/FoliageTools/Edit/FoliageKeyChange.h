#pragma once

#include <FoliageTools/Search/FoliageInstanceKey.h>

namespace rocks {

// 고치면서 번호가 바뀐 식생 하나다(Docs/Design/Foliage 11.4절). 칸을 넘으면 새 칸의 번호를 받고,
// 복사하면 before가 처음 식생, after가 사본이다. 고른 것의 집합을 가진 쪽이 before를 after로
// 바꾼다.
struct FoliageKeyChange {
    FoliageInstanceKey before;
    FoliageInstanceKey after;
};

} // namespace rocks
