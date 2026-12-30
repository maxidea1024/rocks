#pragma once

#include <Base/Types.h>

// 원천 표 칸(handle·listener)의 세대 규칙이다(Docs/Design/AssetSystem 22.4.1). 모듈 안에서만 쓴다.
namespace rocks::detail {

// 칸을 다시 쓸 때의 다음 세대다(1씩 오르고 넘치면 빈 값 0을 건너뛴다).
inline uint32 NextEditorSlotGeneration(uint32 generation) noexcept {
    return generation + 1 == 0 ? 1 : generation + 1;
}

} // namespace rocks::detail
