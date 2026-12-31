#pragma once

#include <Base/Types.h>

namespace rocks {

// 도구 줄에서 누르면 바로 한 번 하는 일이다(Docs/Design/Foliage 11.8절). 켜고 끈 타입과 상관없이
// 모든 타입을 다룬다.
enum class FoliageToolCommand : uint8 {
    SelectAll,
    Deselect,
    // 고른 것을 비우고 틀린 것만 고른다.
    SelectInvalid,
    RemoveSelected
};

} // namespace rocks
