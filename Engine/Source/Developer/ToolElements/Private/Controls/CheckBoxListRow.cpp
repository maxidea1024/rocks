#include "CheckBoxListRow.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <ToolElements/ToolElementsLog.h>
#include <UiFramework/Controls/CheckBox.h>
#include <UiFramework/Lists/HeaderRow.h>

namespace rocks::ui {

namespace {

// 열 번호다(CheckBoxList가 이 순서로 더한다).
constexpr usize CheckColumn = 0;
constexpr usize ItemColumn = 1;

} // namespace

CheckBoxListRow::CheckBoxListRow(Allocator& allocator, const HeaderRow& header) noexcept
    : Element(allocator), allocator_(allocator), header_(header) {
}

CheckBoxListRow::~CheckBoxListRow() noexcept = default;

Result<void> CheckBoxListRow::Initialize() noexcept {
    if (check_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    auto check = SharedPtr<CheckBox>::TryMake(allocator_, allocator_);
    if (!check) {
        return Result<void>::Failure(check.Error());
    }

    if (auto added = TryAddChild(check.Value()); !added) {
        return added;
    }

    check_ = check.Value();
    return Result<void>::Success();
}

Result<void> CheckBoxListRow::Bind(const SharedPtr<Element>& item) noexcept {
    if (!item) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (item_ == item) {
        return Result<void>::Success();
    }

    Unbind();
    // 반납 전에 다른 행에 묶였던 항목이면 그 행에서 뗀다. 행이 아닌 부모는 계약 위반이다.
    if (Element* parent = item->Parent(); parent) {
        auto* row = ElementCast<CheckBoxListRow>(parent);
        if (!row) {
            Log::Error(LogToolElements, "A check list item is in another tree; it was not bound");
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        row->Unbind();
    }

    if (auto added = TryAddChild(item); !added) {
        return added;
    }

    item_ = item;
    InvalidateLayout();
    return Result<void>::Success();
}

void CheckBoxListRow::Unbind() noexcept {
    if (!item_) {
        return;
    }

    if (item_->Parent() == this) {
        (void)RemoveChild(*item_);
    }

    item_ = nullptr;
    InvalidateLayout();
}

CheckBox& CheckBoxListRow::Check() const noexcept {
    return *check_;
}

Element* CheckBoxListRow::Item() const noexcept {
    return item_.Get();
}

AccessibleRole CheckBoxListRow::GetAccessibleRole() const noexcept {
    return AccessibleRole::ListItem;
}

Vec2 CheckBoxListRow::ComputeDesiredSize(float) const noexcept {
    const Vec2 check = check_ ? check_->GetDesiredSize() : Vec2{};
    const Vec2 item = item_ ? item_->GetDesiredSize() : Vec2{};
    return {check.x + item.x, math::Max(check.y, item.y)};
}

Result<void> CheckBoxListRow::Arrange(const Geometry& geometry) noexcept {
    SetGeometry(geometry);
    Result<void> arranged = Result<void>::Success();
    if (check_) {
        // 체크 상자는 첫 열 가운데다(UE SMultiColumnTableRow 칸 — 고정 폭 23).
        const HeaderColumnLayout column = header_.ColumnLayout(CheckColumn);
        const Vec2 size = check_->GetDesiredSize();
        const float x = column.x + math::Max(0.0f, column.width - size.x) * 0.5f;
        const float y = (geometry.size.y - size.y) * 0.5f;
        arranged = check_->ArrangeIfNeeded(geometry.MakeChild(size, {1, 0, 0, 1, x, y}, {}, {}));
    }

    if (arranged && item_) {
        const HeaderColumnLayout column = header_.ColumnLayout(ItemColumn);
        const float height = math::Min(item_->GetDesiredSize().y, geometry.size.y);
        arranged = item_->ArrangeIfNeeded(
            geometry.MakeChild({math::Max(0.0f, column.width), height},
                               {1, 0, 0, 1, column.x, (geometry.size.y - height) * 0.5f}, {}, {}));
    }

    return arranged;
}

} // namespace rocks::ui
