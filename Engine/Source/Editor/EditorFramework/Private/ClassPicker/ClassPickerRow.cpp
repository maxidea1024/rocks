// 클래스 고르기 목록의 줄(Docs/Design/RocksStrata 56.4절).
#include "ClassPickerRow.h"

#include <Core/Error.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <EditorFramework/ClassPicker/ClassChoice.h>
#include <UiCore/PaintList.h>
#include <UiCore/Style.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiFramework/Layout/Frame.h>
#include <UiFramework/Popups/TextToolTip.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>

namespace rocks::editor {

namespace {

constexpr float ClassPickerRowInset = 8.0f;
constexpr float ClassPickerRowIconGap = 6.0f;
constexpr Vec2 ClassPickerRowIconSize{16.0f, 16.0f};
constexpr float ClassPickerRowHoveredOpacity = 0.45f;

// child를 줄의 세로 가운데에 둔다.
Result<void> PlaceClassPickerCell(ui::Element& child, const ui::Geometry& row, float x,
                                  Vec2 size) noexcept {
    return child.ArrangeIfNeeded(
        row.MakeChild(size, {1, 0, 0, 1, x, (row.size.y - size.y) * 0.5f}, {}, {}));
}

} // namespace

ClassPickerRow::ClassPickerRow(Allocator& allocator, SharedPtr<ui::TextShaper> shaper) noexcept
    : Element(allocator), allocator_(allocator), shaper_(Move(shaper)) {
}

ClassPickerRow::~ClassPickerRow() noexcept = default;

Result<void> ClassPickerRow::Initialize() noexcept {
    if (icon_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    auto icon = SharedPtr<ui::Frame>::TryMake(allocator_, allocator_);
    auto name = SharedPtr<ui::TextLabel>::TryMake(allocator_, allocator_);
    if (!icon || !name) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    auto ready = TryAddChild(icon.Value());
    if (ready) {
        ready = TryAddChild(name.Value());
    }

    if (!ready) {
        return ready;
    }

    icon_ = icon.Value();
    icon_->SetDesiredSize(ClassPickerRowIconSize);
    icon_->SetVisibility(ui::Visibility::HitTestInvisible);
    name_ = name.Value();
    name_->SetVisibility(ui::Visibility::HitTestInvisible);
    name_->SetColor(ui::ColorRef::FromTheme(ui::ThemeSlot::Foreground));
    name_->SetClipping(ui::ElementClipping::OnDemand);
    return Result<void>::Success();
}

Result<void> ClassPickerRow::Bind(const ClassChoice& choice) noexcept {
    if (!icon_) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    auto bound = icon_->SetStyleBrush(
        ui::StyleBrush::Svg(choice.icon, ClassPickerRowIconSize, ui::ThemeSlot::White));
    if (bound) {
        bound = ui::BindPlainLabel(*name_, shaper_, choice.name, ui::NormalFontSize);
    }

    if (bound) {
        bound = ui::SetTextToolTip(*this, allocator_, shaper_,
                                   choice.help.IsEmpty() ? choice.name : choice.help);
    }

    InvalidateLayout();
    return bound;
}

StringView ClassPickerRow::ShownText() const noexcept {
    return name_ ? name_->GetText() : StringView();
}

Vec2 ClassPickerRow::ComputeDesiredSize(float) const noexcept {
    return {0, ClassPickerRowHeight};
}

Result<void> ClassPickerRow::Arrange(const ui::Geometry& geometry) noexcept {
    SetGeometry(geometry);
    if (!icon_) {
        return Result<void>::Success();
    }

    auto arranged =
        PlaceClassPickerCell(*icon_, geometry, ClassPickerRowInset, ClassPickerRowIconSize);
    const float x = ClassPickerRowInset + ClassPickerRowIconSize.x + ClassPickerRowIconGap;
    const float width = math::Max(geometry.size.x - x - ClassPickerRowInset, 0.0f);
    return arranged ? PlaceClassPickerCell(*name_, geometry, x, {width, name_->GetDesiredSize().y})
                    : Move(arranged);
}

Result<void> ClassPickerRow::OnPaint(ui::PaintList& list, int32 layer) const noexcept {
    if (hoverCount_ == 0) {
        return Result<void>::Success();
    }

    ui::StyleBrush background = ui::StyleBrush::Color(ui::ThemeSlot::Hover);
    background.opacity = ClassPickerRowHoveredOpacity;
    return list.TryAddBrush(GetGeometry(), background.Resolve(list.Theme(), list.ColorContext()),
                            LinearColor{1, 1, 1, 1}, layer);
}

void ClassPickerRow::OnMouseEnter(uint32) noexcept {
    if (++hoverCount_ == 1) {
        InvalidatePaint();
    }
}

void ClassPickerRow::OnMouseLeave(uint32) noexcept {
    if (hoverCount_ != 0 && --hoverCount_ == 0) {
        InvalidatePaint();
    }
}

} // namespace rocks::editor
