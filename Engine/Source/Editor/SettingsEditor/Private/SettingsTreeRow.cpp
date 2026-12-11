#include "SettingsTreeRow.h"

#include "SettingsEditorLog.h"
#include "SettingsView.h"

#include <Core/Diagnostics/Log.h>
#include <UiCore/PaintList.h>
#include <UiCore/Style.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiFramework/Lists/ExpanderArrow.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>

namespace rocks::editor {

namespace {

// 칸 사이 간격이다(Asset Browser 폴더 행과 같다).
constexpr float SettingsTreeRowGap = 4.0f;

Result<void> PlaceSettingsTreeCell(ui::Element& child, const ui::Geometry& row, float x,
                                   Vec2 size) noexcept {
    return child.ArrangeIfNeeded(
        row.MakeChild(size, {1, 0, 0, 1, x, (row.size.y - size.y) * 0.5f}, {}, {}));
}

} // namespace

SettingsTreeRow::SettingsTreeRow(Allocator& allocator, SettingsView& view) noexcept
    : Element(allocator), allocator_(allocator), view_(view) {
}

SettingsTreeRow::~SettingsTreeRow() noexcept = default;

Result<void> SettingsTreeRow::Initialize() noexcept {
    if (initialized_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    auto expander = SharedPtr<ui::ExpanderArrow>::TryMake(allocator_, allocator_);
    auto name = SharedPtr<ui::TextLabel>::TryMake(allocator_, allocator_);
    if (!expander || !name) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    auto ready = TryAddChild(expander.Value());
    if (ready) {
        ready = TryAddChild(name.Value());
    }

    if (!ready) {
        return ready;
    }

    expander_ = expander.Value();
    name_ = name.Value();
    name_->SetVisibility(ui::Visibility::HitTestInvisible);
    initialized_ = true;
    return Result<void>::Success();
}

Result<void> SettingsTreeRow::Bind(ui::TableItem item) noexcept {
    const Text* label = view_.TreeLabel(item.key);
    if (!initialized_ || label == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    item_ = item;
    expander_->Bind(item);
    auto bound = ui::BindPlainLabel(*name_, view_.Shaper(), *label, ui::NormalFontSize);
    if (!bound) {
        Log::Warning(LogSettingsEditor, "Settings tree row {Key} could not be bound ({Error})",
                     item.key, ErrorCodeName(bound.Error()));
    }

    InvalidateLayout();
    return bound;
}

void SettingsTreeRow::SetSelected(bool selected) noexcept {
    if (selected_ != selected) {
        selected_ = selected;
        InvalidatePaint();
    }
}

Vec2 SettingsTreeRow::ComputeDesiredSize(float) const noexcept {
    return {0, SettingsTreeRowHeight};
}

Result<void> SettingsTreeRow::Arrange(const ui::Geometry& geometry) noexcept {
    SetGeometry(geometry);
    if (!initialized_) {
        return Result<void>::Success();
    }

    float x = SettingsTreeRowGap;
    const Vec2 expanderSize = expander_->ComputeDesiredSize(1);
    auto arranged = PlaceSettingsTreeCell(*expander_, geometry, x, expanderSize);
    x += expanderSize.x + SettingsTreeRowGap;
    if (arranged) {
        const float width = geometry.size.x > x ? geometry.size.x - x : 0.0f;
        arranged = PlaceSettingsTreeCell(*name_, geometry, x, {width, name_->GetDesiredSize().y});
    }

    return arranged;
}

Result<void> SettingsTreeRow::OnPaint(ui::PaintList& list, int32 layer) const noexcept {
    if (!selected_) {
        return Result<void>::Success();
    }

    const ui::StyleBrush brush = ui::StyleBrush::Color(ui::ThemeSlot::Select);
    return list.TryAddBrush(GetGeometry(), brush.Resolve(list.Theme(), list.ColorContext()),
                            LinearColor{1, 1, 1, 1}, layer);
}

} // namespace rocks::editor
