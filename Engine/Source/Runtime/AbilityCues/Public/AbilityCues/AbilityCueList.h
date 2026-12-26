#pragma once

#include <Base/Types.h>

namespace rocks {

// 연출 에셋의 어느 목록인지다(Docs/Design/Abilities 8.4절). 목록 넷은 신호의 종류와 짝이다.
enum class AbilityCueList : uint8 {
    Started,
    Loop,
    Executed,
    Removed,
};

inline constexpr usize AbilityCueListCount = 4;

} // namespace rocks
