#pragma once

#include <Base/Types.h>

namespace rocks {

// 식생 모드의 도구다(Docs/Design/Foliage 11.8절). 누르면 바로 한 번 하는 명령(All, Deselect,
// Invalid, Remove)은 도구가 아니다.
enum class FoliageToolKind : uint8 {
    Select,
    Lasso,
    Paint,
    Reapply,
    Single,
    Fill,
    Erase
};

// 고른 것을 다루는 도구인지다. 이때만 gizmo가 보이고 Delete와 End가 듣는다.
constexpr bool IsFoliageSelectionTool(FoliageToolKind kind) noexcept {
    return kind == FoliageToolKind::Select || kind == FoliageToolKind::Lasso;
}

// 뷰포트에서 붓을 끄는 도구인지다. Select와 Fill은 누른 것을 화면에서 집는다.
constexpr bool IsFoliageBrushTool(FoliageToolKind kind) noexcept {
    return kind != FoliageToolKind::Select && kind != FoliageToolKind::Fill;
}

} // namespace rocks
