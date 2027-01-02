#pragma once

#include <Base/Types.h>

namespace rocks {

// 일부만 구울 때 대신 하나를 어떻게 다룰지다(Docs/Design/Hlod 3.7.1절).
enum class HlodStandInScope : uint8 {
    // 고른 것이다. key를 보고 굽는다. --force면 key를 보지 않는다.
    Chosen,
    // 고르지 않았지만 소스의 목록이 달라졌거나 달라졌을 수 있다. key를 보고 굽는다.
    Checked,
    // 앞 결과를 잇는다. 소스를 이번에 다시 구웠을 때만 key를 본다.
    Kept
};

} // namespace rocks
