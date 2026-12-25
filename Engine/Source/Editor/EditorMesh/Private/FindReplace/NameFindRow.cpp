#include "NameFindRow.h"

#include "NameFindList.h"
#include "NameFindResultText.h"
#include "NameFindState.h"

#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiFramework/Lists/HeaderRow.h>
#include <UiFramework/Popups/TextToolTip.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>
#include <UiFramework/Text/TextShaper.h>

namespace rocks::editor {

namespace name_find_row_file {

namespace {

constexpr float CellGap = 4.0f;

} // namespace

} // namespace name_find_row_file

using namespace name_find_row_file;

static_assert(NameFindRow::ColumnCount == NameFindPathColumn + 1);

NameFindRow::NameFindRow(Allocator& allocator, NameFindList& list) noexcept
    : Element(allocator), allocator_(allocator), list_(list) {
}

NameFindRow::~NameFindRow() noexcept = default;

Result<void> NameFindRow::Initialize() noexcept {
    if (cells_[0]) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    for (SharedPtr<ui::TextLabel>& cell : cells_) {
        auto label = SharedPtr<ui::TextLabel>::TryMake(allocator_, allocator_);
        if (!label) {
            return Result<void>::Failure(label.Error());
        }

        label.Value()->SetClipping(ui::ElementClipping::OnDemand);
        if (auto added = TryAddChild(label.Value()); !added) {
            return added;
        }

        cell = Move(label.Value());
    }

    return Result<void>::Success();
}

Result<void> NameFindRow::Bind(ui::TableItem item) noexcept {
    const NameFindResult* const result = list_.ItemOf(item.key);
    NamePool* const names = list_.State().Names();
    if (!cells_[NameFindPathColumn] || result == nullptr || names == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    auto matches = MakeNameFindResultText(allocator_, *names, *result);
    if (!matches) {
        return Result<void>::Failure(matches.Error());
    }

    item_ = item;
    asset_ = result->id;
    const Text texts[ColumnCount] = {Text::FromValue(result->Name()), Move(matches.Value()),
                                     list_.TypeText(result->type),
                                     Text::FromValue(result->path.View())};
    InvalidateLayout();
    for (usize column = 0; column < ColumnCount; ++column) {
        auto bound =
            ui::BindPlainLabel(*cells_[column], list_.Shaper(), texts[column], ui::NormalFontSize);
        if (bound) {
            // 좁은 열에서 잘린 글도 읽을 수 있다.
            bound = ui::SetTextToolTip(*cells_[column], allocator_, list_.Shaper(), texts[column]);
        }

        if (!bound) {
            return bound;
        }
    }

    return Result<void>::Success();
}

ui::TextLabel* NameFindRow::Cell(usize column) const noexcept {
    return column < ColumnCount ? cells_[column].Get() : nullptr;
}

Vec2 NameFindRow::ComputeDesiredSize(float) const noexcept {
    return {0, NameFindRowHeight};
}

Result<void> NameFindRow::Arrange(const ui::Geometry& geometry) noexcept {
    SetGeometry(geometry);
    const ui::HeaderRow* const header = list_.Header();
    for (usize column = 0; header != nullptr && column < ColumnCount; ++column) {
        if (!cells_[column]) {
            break;
        }

        // 열의 왼쪽에 붙이고, 열보다 길면 자른다.
        const ui::HeaderColumnLayout place = header->ColumnLayout(column);
        const Vec2 size = cells_[column]->GetDesiredSize();
        const float width = math::Min(size.x, math::Max(0.0f, place.width - CellGap * 2.0f));
        auto placed = cells_[column]->ArrangeIfNeeded(geometry.MakeChild(
            {width, size.y}, {1, 0, 0, 1, place.x + CellGap, (geometry.size.y - size.y) * 0.5f}, {},
            {}));
        if (!placed) {
            return placed;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::editor
