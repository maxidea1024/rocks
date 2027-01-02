#pragma once

#include <Base/Types.h>

namespace rocks {

// 일부만 구울 수 없는 까닭이다(Docs/Design/Hlod 3.7.1절).
enum class HlodPartialProblem : uint8 {
    None,
    // 고른 것에 맞는 대신이 없다.
    NothingChosen,
    // 이을 앞 결과가 없다.
    NoResult,
    // 격자가 달라졌다. 이으면 옛 가시 거리로 구운 것이 새 범위의 것으로 적힌다.
    GridsChanged,
    // 셀이 달라져 이을 대신이 모자란다.
    CellsChanged,
    // 이을 대신을 앞 HLOD 레벨에서 찾을 수 없다.
    ResultLost,
    // 이을 대신이 쓰는 에셋이 없거나 읽을 수 없다.
    AssetLost
};

} // namespace rocks
