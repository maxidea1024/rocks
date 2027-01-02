#include "SaveContentListRow.h"

#include "SaveContentList.h"

#include <Core/Math/MathUtility.h>
#include <Localization/Text.h>
#include <UiCore/Style.h>
#include <UiCore/Styles/CoreIcons.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiFramework/Controls/CheckBox.h>
#include <UiFramework/Layout/Frame.h>
#include <UiFramework/Lists/HeaderRow.h>
#include <UiFramework/Popups/TextToolTip.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>

namespace rocks::editor {

namespace SaveContentListRow_cpp {

namespace {

// 고르기 칸의 왼쪽 여백과 글 칸의 사방 여백이다(UE SPackagesDialog — FMargin(10, 3, 6, 3)과
// RowPadding 3).
constexpr float CheckLeft = 10.0f;
constexpr float CellPadding = 3.0f;

// 행 왼쪽에서 x인 자리에 세로로 가운데 놓는다.
Result<void> PlaceCell(ui::Element& child, const ui::Geometry& row, float x, Vec2 size) noexcept {
    return child.ArrangeIfNeeded(
        row.MakeChild(size, {1, 0, 0, 1, x, (row.size.y - size.y) * 0.5f}, {}, {}));
}

// 글을 left에서 right까지의 칸에 놓는다.
Result<void> PlaceText(ui::TextLabel& label, const ui::Geometry& row, float left,
                       float right) noexcept {
    return PlaceCell(label, row, left, {math::Max(right - left, 0.0f), label.GetDesiredSize().y});
}

} // namespace

} // namespace SaveContentListRow_cpp

SaveContentListRow::SaveContentListRow(Allocator& allocator, SaveContentList& list) noexcept
    : Element(allocator), allocator_(allocator), list_(list) {
}

SaveContentListRow::~SaveContentListRow() noexcept = default;

Result<void> SaveContentListRow::Initialize() noexcept {
    auto check = SharedPtr<ui::CheckBox>::TryMake(allocator_, allocator_);
    auto icon = SharedPtr<ui::Frame>::TryMake(allocator_, allocator_);
    if (!check || !icon) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    check_ = check.Value();
    icon_ = icon.Value();
    icon_->SetDesiredSize(ui::icons::Icon16);
    auto built = TryAddChild(check_);
    if (built) {
        built = TryAddChild(icon_);
    }

    SharedPtr<ui::TextLabel>* const labels[] = {&name_, &path_, &type_};
    for (SharedPtr<ui::TextLabel>* label : labels) {
        if (!built) {
            return built;
        }

        auto made = ui::MakePlainLabel(allocator_, list_.Shaper(), ui::BlankIfEmpty(Text{}),
                                       ui::NormalFontSize);
        if (!made) {
            return Result<void>::Failure(made.Error());
        }

        *label = made.Value();
        built = ui::EnableEllipsis(*made.Value(), allocator_, list_.Shaper(), ui::NormalFontSize);
        if (built) {
            built = TryAddChild(made.Value());
        }
    }

    if (!built) {
        return built;
    }

    // 경로 칸의 툴팁은 파일 경로다(UE). 잘린 글의 툴팁과 함께 쓰지 않는다.
    if (auto set = path_->SetFullTextToolTip(false); !set) {
        return set;
    }

    SaveContentListRow* self = this;
    check_->BindState(Delegate<ui::CheckState()>::CreateLambda([self]() noexcept {
        return self->key_ != 0 && self->list_.IsChosen(SaveContentList::IndexOf(self->key_))
                   ? ui::CheckState::Checked
                   : ui::CheckState::Unchecked;
    }));
    check_->SetOnChanged(
        Delegate<void(ui::CheckState)>::CreateLambda([self](ui::CheckState state) noexcept {
            if (self->key_ != 0) {
                self->list_.ToggleRow(SaveContentList::IndexOf(self->key_),
                                      state == ui::CheckState::Checked);
            }
        }));
    return Result<void>::Success();
}

Result<void> SaveContentListRow::Bind(ui::TableItem item) noexcept {
    if (item.key == 0 || SaveContentList::IndexOf(item.key) >= list_.RowCount()) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    key_ = item.key;
    const SaveContentRow& row = list_.Row(SaveContentList::IndexOf(key_));
    const SharedPtr<ui::TextShaper>& shaper = list_.Shaper();
    icon_->SetVisibility(row.icon.IsNull() ? ui::Visibility::Hidden : ui::Visibility::Visible);
    Result<void> bound = Result<void>::Success();
    if (!row.icon.IsNull()) {
        bound = icon_->SetStyleBrush(ui::StyleBrush::Svg(row.icon, ui::icons::Icon16, row.tint));
        if (bound) {
            bound = ui::SetTextToolTip(*icon_, allocator_, shaper, row.typeName);
        }
    }

    if (bound) {
        bound = ui::BindPlainLabel(*name_, shaper, Text::FromValue(row.name.View()),
                                   ui::NormalFontSize);
    }

    if (bound) {
        bound = ui::BindPlainLabel(*path_, shaper, Text::FromValue(row.path.View()),
                                   ui::NormalFontSize);
    }

    // 파일 경로를 모르면 패키지 경로를 보인다(다시 쓴 행에 앞 행의 툴팁이 남지 않게).
    if (bound) {
        bound = ui::SetTextToolTip(
            *path_, allocator_, shaper,
            Text::FromValue(row.file.IsEmpty() ? row.path.View() : row.file.View()));
    }

    if (bound) {
        bound =
            ui::BindPlainLabel(*type_, shaper, ui::BlankIfEmpty(row.typeName), ui::NormalFontSize);
    }

    InvalidateLayout();
    return bound;
}

Vec2 SaveContentListRow::ComputeDesiredSize(float) const noexcept {
    return {0, SaveContentRowHeight};
}

Result<void> SaveContentListRow::Arrange(const ui::Geometry& geometry) noexcept {
    using namespace SaveContentListRow_cpp;
    SetGeometry(geometry);
    const ui::HeaderRow* header = list_.Header();
    if (header == nullptr || !type_) {
        return Result<void>::Success();
    }

    const ui::HeaderColumnLayout check = header->ColumnLayout(SaveContentCheckColumn);
    const ui::HeaderColumnLayout asset = header->ColumnLayout(SaveContentAssetColumn);
    const ui::HeaderColumnLayout file = header->ColumnLayout(SaveContentFileColumn);
    const ui::HeaderColumnLayout type = header->ColumnLayout(SaveContentTypeColumn);
    auto placed = PlaceCell(*check_, geometry, check.x + CheckLeft, check_->GetDesiredSize());
    if (placed) {
        placed = PlaceCell(*icon_, geometry, asset.x + CellPadding, ui::icons::Icon16);
    }

    // 아이콘 칸은 좌우 여백까지 22고 그 뒤가 이름 칸이다.
    if (placed) {
        const float left = asset.x + CellPadding * 3 + ui::icons::Icon16.x;
        placed = PlaceText(*name_, geometry, left, asset.x + asset.width - CellPadding);
    }

    if (placed) {
        placed =
            PlaceText(*path_, geometry, file.x + CellPadding, file.x + file.width - CellPadding);
    }

    if (placed) {
        placed =
            PlaceText(*type_, geometry, type.x + CellPadding, type.x + type.width - CellPadding);
    }

    return placed;
}

} // namespace rocks::editor
