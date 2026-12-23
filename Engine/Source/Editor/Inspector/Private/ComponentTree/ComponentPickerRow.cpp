#include "ComponentPickerRow.h"

#include "../InspectorLog.h"
#include "ComponentPicker.h"

#include <Core/Diagnostics/Log.h>
#include <UiCore/PaintList.h>
#include <UiCore/Style.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiFramework/Layout/Frame.h>
#include <UiFramework/Popups/TextToolTip.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>

namespace rocks::editor {

namespace {

// 항목 줄은 제목보다 안쪽이다(UE SComponentClassCombo — 제목 4, 항목 8).
constexpr float PickerLineHeadingInset = 4.0f;
constexpr float PickerLineEntryInset = 8.0f;
constexpr float PickerLineRightInset = 4.0f;
constexpr Vec2 PickerLineIconSize{16.0f, 16.0f};
constexpr float PickerLineIconGap = 6.0f;
constexpr float PickerLineHoveredOpacity = 0.45f;
// 묶음 제목 글꼴이다(메뉴 묶음 제목과 같다).
constexpr ui::FontStyle PickerLineHeadingFont{ui::Typeface::Bold, ui::MenuHeadingFontSize,
                                              ui::MenuHeadingLetterSpacing};

Result<void> PlacePickerLineCell(ui::Element& child, const ui::Geometry& row, float x,
                                 Vec2 size) noexcept {
    return child.ArrangeIfNeeded(
        row.MakeChild(size, {1, 0, 0, 1, x, (row.size.y - size.y) * 0.5f}, {}, {}));
}

} // namespace

ComponentPickerRow::ComponentPickerRow(Allocator& allocator, ComponentPicker& picker) noexcept
    : Element(allocator), allocator_(allocator), picker_(picker) {
}

ComponentPickerRow::~ComponentPickerRow() noexcept = default;

Result<void> ComponentPickerRow::Initialize() noexcept {
    if (initialized_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    auto icon = SharedPtr<ui::Frame>::TryMake(allocator_, allocator_);
    auto name = SharedPtr<ui::TextLabel>::TryMake(allocator_, allocator_);
    // 글은 줄이 정해질 때 바뀐다(빈 Text는 묶을 수 없어 빈 글 값이다).
    auto title = ui::MakeStyledLabel(allocator_, picker_.Shaper(), Text::FromValue(StringView()),
                                     PickerLineHeadingFont);
    if (!title) {
        return Result<void>::Failure(title.Error());
    }

    if (!icon || !name) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    auto ready = title.Value()->SetTransformPolicy(ui::TextTransformPolicy::ToUpper);
    if (ready) {
        ready = TryAddChild(icon.Value());
    }

    if (ready) {
        ready = TryAddChild(name.Value());
    }

    if (ready) {
        ready = TryAddChild(title.Value());
    }

    if (!ready) {
        return ready;
    }

    icon_ = icon.Value();
    icon_->SetDesiredSize(PickerLineIconSize);
    icon_->SetVisibility(ui::Visibility::HitTestInvisible);
    name_ = name.Value();
    name_->SetVisibility(ui::Visibility::HitTestInvisible);
    name_->SetColor(ui::ColorRef::FromTheme(ui::ThemeSlot::Foreground));
    name_->SetClipping(ui::ElementClipping::OnDemand);
    title_ = title.Value();
    title_->SetVisibility(ui::Visibility::Collapsed);
    title_->SetColor(ui::ColorRef{ui::ColorSource::SubduedForeground});
    title_->SetClipping(ui::ElementClipping::OnDemand);
    initialized_ = true;
    return Result<void>::Success();
}

Result<void> ComponentPickerRow::Bind(ui::TableItem item) noexcept {
    const usize index = ComponentPicker::LineOfKey(item.key);
    if (!initialized_ || index >= picker_.Lines().Size()) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    const ComponentPickerLine line = picker_.Lines()[index];
    const ComponentCatalogEntry& entry = picker_.Entries()[line.entry];
    heading_ = line.heading;
    icon_->SetVisibility(heading_ ? ui::Visibility::Collapsed : ui::Visibility::HitTestInvisible);
    name_->SetVisibility(heading_ ? ui::Visibility::Collapsed : ui::Visibility::HitTestInvisible);
    title_->SetVisibility(heading_ ? ui::Visibility::HitTestInvisible : ui::Visibility::Collapsed);
    Result<void> bound = Result<void>::Success();
    if (heading_) {
        bound = title_->BindText(entry.group, picker_.Shaper(), PickerLineHeadingFont);
        if (bound) {
            // 제목 줄에는 툴팁이 없다(앞 항목의 것을 뗀다).
            bound = ui::SetTextToolTip(*this, allocator_, picker_.Shaper(), Text());
        }
    } else {
        bound = icon_->SetStyleBrush(
            ui::StyleBrush::Svg(entry.icon, PickerLineIconSize, ui::ThemeSlot::White));
        if (bound) {
            bound = ui::BindPlainLabel(*name_, picker_.Shaper(), entry.name, ui::NormalFontSize);
        }

        if (bound) {
            bound = ui::SetTextToolTip(*this, allocator_, picker_.Shaper(),
                                       entry.help.IsEmpty() ? entry.name : entry.help);
        }
    }

    if (!bound) {
        Log::Warning(LogInspector, "Add list line {Key} could not be bound ({Error})", item.key,
                     ErrorCodeName(bound.Error()));
    }

    InvalidateLayout();
    return bound;
}

StringView ComponentPickerRow::ShownText() const noexcept {
    if (!initialized_) {
        return {};
    }

    return heading_ ? title_->GetText() : name_->GetText();
}

Vec2 ComponentPickerRow::ComputeDesiredSize(float) const noexcept {
    return {0, ComponentPickerRowHeight};
}

Result<void> ComponentPickerRow::Arrange(const ui::Geometry& geometry) noexcept {
    SetGeometry(geometry);
    if (!initialized_) {
        return Result<void>::Success();
    }

    if (heading_) {
        const float width = geometry.size.x - PickerLineHeadingInset - PickerLineRightInset;
        return PlacePickerLineCell(*title_, geometry, PickerLineHeadingInset,
                                   {width > 0 ? width : 0.0f, title_->GetDesiredSize().y});
    }

    auto arranged = PlacePickerLineCell(*icon_, geometry, PickerLineEntryInset, PickerLineIconSize);
    const float x = PickerLineEntryInset + PickerLineIconSize.x + PickerLineIconGap;
    const float width = geometry.size.x - x - PickerLineRightInset;
    if (arranged) {
        arranged = PlacePickerLineCell(*name_, geometry, x,
                                       {width > 0 ? width : 0.0f, name_->GetDesiredSize().y});
    }

    return arranged;
}

Result<void> ComponentPickerRow::OnPaint(ui::PaintList& list, int32 layer) const noexcept {
    if (hoverCount_ == 0 || heading_) {
        return Result<void>::Success();
    }

    ui::StyleBrush background = ui::StyleBrush::Color(ui::ThemeSlot::Hover);
    background.opacity = PickerLineHoveredOpacity;
    return list.TryAddBrush(GetGeometry(), background.Resolve(list.Theme(), list.ColorContext()),
                            LinearColor{1, 1, 1, 1}, layer);
}

void ComponentPickerRow::OnMouseEnter(uint32) noexcept {
    if (++hoverCount_ == 1) {
        InvalidatePaint();
    }
}

void ComponentPickerRow::OnMouseLeave(uint32) noexcept {
    if (hoverCount_ != 0 && --hoverCount_ == 0) {
        InvalidatePaint();
    }
}

} // namespace rocks::editor
