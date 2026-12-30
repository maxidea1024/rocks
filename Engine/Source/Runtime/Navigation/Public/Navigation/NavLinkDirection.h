#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// navigation link를 지나는 방향이다(Docs/Design/Navigation 6.2절 ND24 — UE ENavLinkDirection).
// 이름 뜻대로 지난다(UE의 교환·REVERSED 겹침과 다르다 — 차이 39).
// - BothWays: left ↔ right 양쪽.
// - LeftToRight: left → right만.
// - RightToLeft: right → left만.
ROCKS_ENUM()
enum class NavLinkDirection : uint8 {
    BothWays,
    LeftToRight,
    RightToLeft
};

} // namespace rocks
