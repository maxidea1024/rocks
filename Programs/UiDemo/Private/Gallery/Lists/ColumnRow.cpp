#include "ColumnRow.h"

#include "ColumnTable.h"
#include "NumberRow.h"

#include <Core/Math/MathUtility.h>
#include <Core/Text/StringBuilder.h>

namespace rocks::ui::gallery {

namespace {

// 칸 안 좌우 여백이다.
constexpr float ColumnCellInset = 6.0f;

} // namespace

ColumnRow::ColumnRow(Allocator& allocator, GalleryContext& context,
                     const HeaderRow& header) noexcept
    : Element(allocator), allocator_(allocator), context_(context), header_(header) {
}

Result<void> ColumnRow::Initialize() noexcept {
    for (SharedPtr<TextLabel>& cell : cells_) {
        auto label = MakeText(context_, {});
        if (!label) {
            return Result<void>::Failure(label.Error());
        }

        label.Value()->SetVisibility(Visibility::HitTestInvisible);
        label.Value()->SetClipToBounds(true);
        if (auto added = TryAddChild(label.Value()); !added) {
            return added;
        }

        cell = label.Value();
    }

    return Result<void>::Success();
}

Result<void> ColumnRow::Bind(uint32 row) noexcept {
    StringBuilder<> name(allocator_);
    StringBuilder<> value(allocator_);
    auto bound = name.TryAppendFormat("Item {}", row);
    if (bound) {
        bound = value.TryAppendFormat("{}", ColumnTable::ValueOf(row));
    }

    const StringView texts[ColumnTableColumnCount] = {
        name.View(), value.View(), ColumnTable::IsEven(row) ? StringView{"Even"} : "Odd"};
    for (usize i = 0; bound && i < ColumnTableColumnCount; ++i) {
        bound = context_.text.SetText(*cells_[i], texts[i], NormalFont);
    }

    InvalidateLayout();
    return bound;
}

Vec2 ColumnRow::ComputeDesiredSize(float) const noexcept {
    return {0, NumberRowHeight};
}

Result<void> ColumnRow::Arrange(const Geometry& geometry) noexcept {
    SetGeometry(geometry);
    Result<void> arranged = Result<void>::Success();
    for (usize i = 0; arranged && i < ColumnTableColumnCount; ++i) {
        TextLabel& cell = *cells_[i];
        const HeaderColumnLayout column = header_.ColumnLayout(i);
        cell.SetVisibility(column.visible ? Visibility::HitTestInvisible : Visibility::Collapsed);
        if (!column.visible) {
            continue;
        }

        const float height = cell.GetDesiredSize().y;
        const float width = math::Max(0.0f, column.width - ColumnCellInset * 2);
        arranged = cell.ArrangeIfNeeded(geometry.MakeChild(
            {width, height},
            {1, 0, 0, 1, column.x + ColumnCellInset, (geometry.size.y - height) * 0.5f}, {}, {}));
    }

    return arranged;
}

} // namespace rocks::ui::gallery
