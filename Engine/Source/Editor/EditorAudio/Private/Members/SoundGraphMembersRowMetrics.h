#pragma once

#include <Core/Math/Vector2.h>
#include <Core/Result.h>
#include <UiCore/Element.h>
#include <UiCore/Geometry.h>

// Members 줄의 칸 값이다. Outliner·컴포넌트 트리 줄과 같다.
namespace rocks::editor {

inline constexpr float MemberRowHeight = 22.0f;
inline constexpr float MemberRowCellGap = 4.0f;
inline constexpr Vec2 MemberRowIconSize{16.0f, 16.0f};

// 칸 하나를 줄의 x에 세로 가운데로 둔다.
inline Result<void> PlaceMemberRowCell(ui::Element& child, const ui::Geometry& row, float x,
                                       Vec2 size) noexcept {
    if (child.GetVisibility() == ui::Visibility::Collapsed) {
        return Result<void>::Success();
    }

    return child.ArrangeIfNeeded(
        row.MakeChild(size, {1, 0, 0, 1, x, (row.size.y - size.y) * 0.5f}, {}, {}));
}

} // namespace rocks::editor
