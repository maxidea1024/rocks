#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "PlantTableRow.h"

#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <UiFramework/Lists/HeaderRow.h>

namespace rocks::plant {

namespace {

constexpr float TableCellPadding = 6.0f;

} // namespace

PlantTableRow::PlantTableRow(Allocator& allocator, SharedPtr<ui::HeaderRow> header) noexcept
    : Element(allocator), header_(Move(header)) {
}

PlantTableRow::~PlantTableRow() noexcept = default;

Vec2 PlantTableRow::ComputeDesiredSize(float) const noexcept {
    return {0.0f, PlantTableRowHeight};
}

Result<void> PlantTableRow::Arrange(const ui::Geometry& geometry) noexcept {
    SetGeometry(geometry);
    for (usize column = 0; column < ChildCount(); ++column) {
        const ui::HeaderColumnLayout place = header_->ColumnLayout(column);
        ui::Element& cell = *ChildAt(column);
        const float width =
            place.visible ? math::Max(place.width - TableCellPadding * 2.0f, 0.0f) : 0.0f;
        const float height = math::Min(cell.GetDesiredSize().y, geometry.size.y);
        if (auto arranged = cell.ArrangeIfNeeded(geometry.MakeChild(
                {width, height},
                {1, 0, 0, 1, place.x + TableCellPadding, (geometry.size.y - height) * 0.5f}, {},
                {}));
            !arranged) {
            return arranged;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::plant

#endif // ROCKS_WITH_EDITOR_DATA
