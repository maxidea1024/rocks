#include "MaterialTableRow.h"

#include <Core/Delegate.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <UiFramework/Lists/HeaderColumnLayout.h>
#include <UiFramework/Lists/HeaderRow.h>
#include <UiFramework/Lists/ListView.h>

namespace rocks::editor {

namespace {

// 칸 안 좌우 여백이다(머리 글자와 맞춘다).
constexpr float MaterialTableCellPadding = 6.0f;

} // namespace

MaterialTableRow::MaterialTableRow(Allocator& allocator, SharedPtr<ui::HeaderRow> header,
                                   float height) noexcept
    : Element(allocator), header_(Move(header)), height_(height) {
}

MaterialTableRow::~MaterialTableRow() noexcept = default;

Result<void> MaterialTableRow::AddCell(const SharedPtr<ui::Element>& cell) noexcept {
    return ChildCount() < header_->ColumnCount()
               ? TryAddChild(cell)
               : Result<void>::Failure(ErrorCode::InvalidArgument);
}

Vec2 MaterialTableRow::ComputeDesiredSize(float) const noexcept {
    return {0.0f, height_};
}

Result<void> MaterialTableRow::Arrange(const ui::Geometry& geometry) noexcept {
    SetGeometry(geometry);
    for (usize column = 0; column < ChildCount(); ++column) {
        const ui::HeaderColumnLayout place = header_->ColumnLayout(column);
        ui::Element& cell = *ChildAt(column);
        const float width =
            place.visible ? math::Max(place.width - MaterialTableCellPadding * 2.0f, 0.0f) : 0.0f;
        const float height = math::Min(cell.GetDesiredSize().y, geometry.size.y);
        const float top = (geometry.size.y - height) * 0.5f;
        if (auto arranged = cell.ArrangeIfNeeded(geometry.MakeChild(
                {width, height}, {1, 0, 0, 1, place.x + MaterialTableCellPadding, top}, {}, {}));
            !arranged) {
            return arranged;
        }
    }

    return Result<void>::Success();
}

void LinkMaterialTableColumns(ui::HeaderRow& header, ui::ListView& list) noexcept {
    ui::ListView* rows = &list;
    header.SetOnColumnsChanged(Delegate<void()>::CreateLambda([rows]() noexcept {
        for (usize at = 0; at < rows->RowCount(); ++at) {
            rows->ChildAt(at)->InvalidateArrangement();
            rows->ChildAt(at)->InvalidatePaint();
        }
    }));
}

} // namespace rocks::editor
