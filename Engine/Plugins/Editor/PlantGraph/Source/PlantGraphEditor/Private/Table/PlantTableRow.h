#pragma once

#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <UiCore/Element.h>

namespace rocks::ui {

class HeaderRow;

} // namespace rocks::ui

namespace rocks::plant {

// 목록의 SetRowHeight와 같아야 한다.
inline constexpr float PlantTableRowHeight = 22.0f;

// 머리글의 열을 따라 칸을 놓는 행이다. 칸은 열의 차례로 더한 자식이다. UI 스레드 전용이다.
class PlantTableRow final : public ui::Element {
    ROCKS_UI_ELEMENT(PlantTableRow, ui::Element)

public:
    PlantTableRow(Allocator& allocator, SharedPtr<ui::HeaderRow> header) noexcept;
    ~PlantTableRow() noexcept override;

    Vec2 ComputeDesiredSize(float scale) const noexcept override;
    Result<void> Arrange(const ui::Geometry& geometry) noexcept override;

private:
    SharedPtr<ui::HeaderRow> header_;
};

} // namespace rocks::plant
