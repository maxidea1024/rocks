#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Types.h>

namespace rocks {

// 식생 standing그루에서 removed를 지우고 added를 심어도 limit를 넘지 않는지다. 수가 늘지 않으면
// 이미 넘었어도 참이다.
constexpr bool HasFoliageSceneRoom(usize standing, usize removed, usize added,
                                   usize limit) noexcept {
    return added <= removed || standing - removed + added <= limit;
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
