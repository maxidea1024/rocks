#include "AssetAdvancedCopyTreeRow.h"

#include "../Actions/AssetAdvancedCopyPlan.h"
#include "../AssetBrowserLog.h"
#include "../AssetBrowserPathLeaf.h"
#include "AssetAdvancedCopyReport.h"
#include "AssetAdvancedCopyTreeSource.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Text/String.h>
#include <UiCore/PaintList.h>
#include <UiCore/Style.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiFramework/Controls/CheckBox.h>
#include <UiFramework/Lists/ExpanderArrow.h>
#include <UiFramework/Lists/HeaderRow.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>

namespace rocks::editor {

namespace {

// 칸 사이 간격이다(Outliner 행과 같다).
constexpr float AdvancedCopyCellGap = 4.0f;
// 올린 행·번갈이 행 바탕의 불투명도다(Outliner 행과 같다).
constexpr float AdvancedCopyHoveredRowOpacity = 0.45f;
constexpr float AdvancedCopyAlternateRowOpacity = 0.65f;

Result<void> PlaceAdvancedCopyCell(ui::Element& child, const ui::Geometry& row, float x,
                                   Vec2 size) noexcept {
    return child.ArrangeIfNeeded(
        row.MakeChild(size, {1, 0, 0, 1, x, (row.size.y - size.y) * 0.5f}, {}, {}));
}

// 열 안 글자 칸을 놓는다(열이 좁으면 폭 0 — 글자는 잘린다).
Result<void> PlaceAdvancedCopyText(ui::TextLabel& label, const ui::Geometry& row, float left,
                                   float right) noexcept {
    const float width = right > left ? right - left : 0.0f;
    return PlaceAdvancedCopyCell(label, row, left, {width, label.GetDesiredSize().y});
}

} // namespace

AssetAdvancedCopyTreeRow::AssetAdvancedCopyTreeRow(Allocator& allocator,
                                                   AssetAdvancedCopyReport& report) noexcept
    : Element(allocator), allocator_(allocator), report_(report) {
}

AssetAdvancedCopyTreeRow::~AssetAdvancedCopyTreeRow() noexcept = default;

Result<void> AssetAdvancedCopyTreeRow::Initialize() noexcept {
    if (initialized_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    auto expander = SharedPtr<ui::ExpanderArrow>::TryMake(allocator_, allocator_);
    auto check = SharedPtr<ui::CheckBox>::TryMake(allocator_, allocator_);
    auto name = SharedPtr<ui::TextLabel>::TryMake(allocator_, allocator_);
    auto source = SharedPtr<ui::TextLabel>::TryMake(allocator_, allocator_);
    auto destination = SharedPtr<ui::TextLabel>::TryMake(allocator_, allocator_);
    if (!expander || !check || !name || !source || !destination) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    const SharedPtr<ui::Element> parts[] = {expander.Value(), check.Value(), name.Value(),
                                            source.Value(), destination.Value()};
    for (const SharedPtr<ui::Element>& part : parts) {
        if (auto added = TryAddChild(part); !added) {
            return added;
        }
    }

    expander_ = expander.Value();
    check_ = check.Value();
    name_ = name.Value();
    source_ = source.Value();
    destination_ = destination.Value();
    name_->SetVisibility(ui::Visibility::HitTestInvisible);
    source_->SetVisibility(ui::Visibility::HitTestInvisible);
    destination_->SetVisibility(ui::Visibility::HitTestInvisible);
    // 고르기 칸은 계획 행 고름을 보인다(누르면 보고가 계획을 바꾸고 getter가 따라온다 — Shift면
    // 자손 행 칸도 같이 바뀐다).
    AssetAdvancedCopyTreeRow* self = this;
    check_->BindState(Delegate<ui::CheckState()>::CreateLambda([self]() noexcept {
        const AssetAdvancedCopyPlan& plan = self->report_.Plan();
        const uint32 row = AssetAdvancedCopyTreeSource::RowOfKey(self->item_.key);
        return self->item_.key != 0 && row < plan.RowCount() && plan.Row(row).checked
                   ? ui::CheckState::Checked
                   : ui::CheckState::Unchecked;
    }));
    check_->SetOnChanged(
        Delegate<void(ui::CheckState)>::CreateLambda([self](ui::CheckState state) noexcept {
            if (self->item_.key != 0) {
                self->report_.ToggleRow(AssetAdvancedCopyTreeSource::RowOfKey(self->item_.key),
                                        state == ui::CheckState::Checked,
                                        self->check_->ActivatingUser());
            }
        }));
    initialized_ = true;
    return Result<void>::Success();
}

Result<void> AssetAdvancedCopyTreeRow::Bind(ui::TableItem item) noexcept {
    const AssetAdvancedCopyPlan& plan = report_.Plan();
    const uint32 row = AssetAdvancedCopyTreeSource::RowOfKey(item.key);
    if (!initialized_ || item.key == 0 || row >= plan.RowCount()) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    item_ = item;
    expander_->Bind(item);
    const AssetAdvancedCopyRow& entry = plan.Row(row);
    const SharedPtr<ui::TextShaper>& shaper = report_.Shaper();
    auto bound = ui::BindPlainLabel(*name_, shaper,
                                    Text::FromValue(AssetBrowserPathLeaf(entry.source.View())),
                                    ui::NormalFontSize);
    if (bound) {
        bound = ui::BindPlainLabel(*source_, shaper, Text::FromValue(entry.source.View()),
                                   ui::NormalFontSize);
    }

    if (bound) {
        bound = RefreshDestination();
    }

    if (!bound) {
        Log::Warning(LogAssetBrowser, "Advanced Copy row {Row} could not be bound ({Error})", row,
                     ErrorCodeName(bound.Error()));
    }

    InvalidateLayout();
    return bound;
}

Result<void> AssetAdvancedCopyTreeRow::RefreshDestination() noexcept {
    const uint32 row = AssetAdvancedCopyTreeSource::RowOfKey(item_.key);
    if (!initialized_ || item_.key == 0 || row >= report_.Plan().RowCount()) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    String shown(allocator_);
    if (auto made = report_.DestinationShown(row, shown); !made) {
        return made;
    }

    auto bound = ui::BindPlainLabel(*destination_, report_.Shaper(), Text::FromValue(shown.View()),
                                    ui::NormalFontSize);
    InvalidateLayout();
    return bound;
}

void AssetAdvancedCopyTreeRow::SetSelected(bool selected) noexcept {
    if (selected_ != selected) {
        selected_ = selected;
        InvalidatePaint();
    }
}

ui::CheckBox* AssetAdvancedCopyTreeRow::Check() const noexcept {
    return check_.Get();
}

StringView AssetAdvancedCopyTreeRow::NameShown() const noexcept {
    return name_ ? name_->GetText() : StringView{};
}

StringView AssetAdvancedCopyTreeRow::SourceShown() const noexcept {
    return source_ ? source_->GetText() : StringView{};
}

StringView AssetAdvancedCopyTreeRow::DestinationShown() const noexcept {
    return destination_ ? destination_->GetText() : StringView{};
}

Vec2 AssetAdvancedCopyTreeRow::ComputeDesiredSize(float) const noexcept {
    return {0, AssetAdvancedCopyRowHeight};
}

Result<void> AssetAdvancedCopyTreeRow::Arrange(const ui::Geometry& geometry) noexcept {
    SetGeometry(geometry);
    ui::HeaderRow* header = report_.Header();
    if (!initialized_ || header == nullptr) {
        return Result<void>::Success();
    }

    // 칸은 열 머리의 열 자리를 따른다(UE SMultiColumnTableRow).
    const ui::HeaderColumnLayout asset = header->ColumnLayout(AssetAdvancedCopyAssetColumn);
    const ui::HeaderColumnLayout source = header->ColumnLayout(AssetAdvancedCopySourceColumn);
    const ui::HeaderColumnLayout destination =
        header->ColumnLayout(AssetAdvancedCopyDestinationColumn);
    float x = asset.x + AdvancedCopyCellGap;
    const Vec2 expanderSize = expander_->ComputeDesiredSize(1);
    auto arranged =
        PlaceAdvancedCopyCell(*expander_, geometry, x, {expanderSize.x, geometry.size.y});
    x += expanderSize.x;
    const Vec2 checkSize = check_->GetDesiredSize();
    if (arranged) {
        arranged = PlaceAdvancedCopyCell(*check_, geometry, x, checkSize);
    }

    x += checkSize.x + AdvancedCopyCellGap;
    if (arranged) {
        arranged =
            PlaceAdvancedCopyText(*name_, geometry, x, asset.x + asset.width - AdvancedCopyCellGap);
    }

    if (arranged) {
        arranged = PlaceAdvancedCopyText(*source_, geometry, source.x + AdvancedCopyCellGap,
                                         source.x + source.width - AdvancedCopyCellGap);
    }

    if (arranged) {
        arranged =
            PlaceAdvancedCopyText(*destination_, geometry, destination.x + AdvancedCopyCellGap,
                                  destination.x + destination.width - AdvancedCopyCellGap);
    }

    return arranged;
}

Result<void> AssetAdvancedCopyTreeRow::OnPaint(ui::PaintList& list, int32 layer) const noexcept {
    ui::StyleBrush background;
    if (selected_) {
        background = ui::StyleBrush::Color(ui::ThemeSlot::Select);
    } else if (hoverCount_ != 0) {
        background = ui::StyleBrush::Color(ui::ThemeSlot::Hover);
        background.opacity = AdvancedCopyHoveredRowOpacity;
    } else if (item_.listIndex % 2 != 0) {
        background = ui::StyleBrush::Color(ui::ThemeSlot::Header);
        background.opacity = AdvancedCopyAlternateRowOpacity;
    } else {
        return Result<void>::Success();
    }

    return list.TryAddBrush(GetGeometry(), background.Resolve(list.Theme(), list.ColorContext()),
                            LinearColor{1, 1, 1, 1}, layer);
}

void AssetAdvancedCopyTreeRow::OnMouseEnter(uint32) noexcept {
    if (++hoverCount_ == 1) {
        InvalidatePaint();
    }
}

void AssetAdvancedCopyTreeRow::OnMouseLeave(uint32) noexcept {
    if (hoverCount_ != 0 && --hoverCount_ == 0) {
        InvalidatePaint();
    }
}

} // namespace rocks::editor
