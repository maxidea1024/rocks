#include "ComponentTreeRow.h"

#include "../InspectorLog.h"
#include "ComponentTreeView.h"

#include <Core/Diagnostics/Log.h>
#include <UiCore/PaintList.h>
#include <UiCore/Style.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiFramework/Layout/Frame.h>
#include <UiFramework/Lists/ExpanderArrow.h>
#include <UiFramework/Popups/TextToolTip.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>

namespace rocks::editor {

namespace {

// 칸 값은 Outliner 행과 같다(41장 41.4절 2).
constexpr float ComponentRowCellGap = 4.0f;
constexpr Vec2 ComponentRowIconSize{16.0f, 16.0f};
constexpr float ComponentRowIconGap = 6.0f;
constexpr ui::ThemeSlot ComponentRowIconColor = ui::ThemeSlot::White;
constexpr float ComponentRowHoveredOpacity = 0.45f;
constexpr float ComponentRowAlternateOpacity = 0.65f;

Result<void> PlaceComponentRowCell(ui::Element& child, const ui::Geometry& row, float x,
                                   Vec2 size) noexcept {
    return child.ArrangeIfNeeded(
        row.MakeChild(size, {1, 0, 0, 1, x, (row.size.y - size.y) * 0.5f}, {}, {}));
}

} // namespace

ComponentTreeRow::ComponentTreeRow(Allocator& allocator, ComponentTreeView& view) noexcept
    : Element(allocator), allocator_(allocator), view_(view) {
}

ComponentTreeRow::~ComponentTreeRow() noexcept = default;

Result<void> ComponentTreeRow::Initialize() noexcept {
    if (initialized_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    auto expander = SharedPtr<ui::ExpanderArrow>::TryMake(allocator_, allocator_);
    auto icon = SharedPtr<ui::Frame>::TryMake(allocator_, allocator_);
    auto label = SharedPtr<ui::TextLabel>::TryMake(allocator_, allocator_);
    if (!expander || !icon || !label) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    auto ready = TryAddChild(expander.Value());
    if (ready) {
        ready = TryAddChild(icon.Value());
    }

    if (ready) {
        ready = TryAddChild(label.Value());
    }

    if (!ready) {
        return ready;
    }

    expander_ = expander.Value();
    expander_->SetDrawWires(true);
    icon_ = icon.Value();
    icon_->SetDesiredSize(ComponentRowIconSize);
    icon_->SetVisibility(ui::Visibility::HitTestInvisible);
    label_ = label.Value();
    label_->SetVisibility(ui::Visibility::HitTestInvisible);
    label_->SetColor(ui::ColorRef::FromTheme(ui::ThemeSlot::Foreground));
    // 긴 이름은 행 경계에서 자른다.
    label_->SetClipping(ui::ElementClipping::OnDemand);
    initialized_ = true;
    return Result<void>::Success();
}

Result<void> ComponentTreeRow::Bind(ui::TableItem item) noexcept {
    const ComponentTreeModel& model = view_.Model();
    const uint32 index = model.FindByKey(item.key);
    if (!initialized_ || index == ComponentTreeNoItem) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    item_ = item;
    expander_->Bind(item);
    const ComponentTreeItem& entry = model.Item(index);
    auto bound = icon_->SetStyleBrush(ui::StyleBrush::Svg(
        view_.ClassIcon(entry.type), ComponentRowIconSize, ComponentRowIconColor));
    if (bound) {
        bound = ui::BindPlainLabel(*label_, view_.Shaper(), entry.name, ui::NormalFontSize);
    }

    if (bound) {
        bound = ui::SetTextToolTip(*this, allocator_, view_.Shaper(), entry.toolTip);
    }

    if (!bound) {
        Log::Warning(LogInspector, "Component row {Key} could not be bound ({Error})", item.key,
                     ErrorCodeName(bound.Error()));
    }

    InvalidateLayout();
    return bound;
}

void ComponentTreeRow::SetSelected(bool selected) noexcept {
    if (selected_ != selected) {
        selected_ = selected;
        InvalidatePaint();
    }
}

ui::TextLabel* ComponentTreeRow::Label() const noexcept {
    return label_.Get();
}

ui::Frame* ComponentTreeRow::Icon() const noexcept {
    return icon_.Get();
}

Vec2 ComponentTreeRow::ComputeDesiredSize(float) const noexcept {
    return {0, ComponentTreeRowHeight};
}

Result<void> ComponentTreeRow::Arrange(const ui::Geometry& geometry) noexcept {
    SetGeometry(geometry);
    if (!initialized_) {
        return Result<void>::Success();
    }

    float x = ComponentRowCellGap;
    const Vec2 expanderSize = expander_->ComputeDesiredSize(1);
    auto arranged =
        PlaceComponentRowCell(*expander_, geometry, x, {expanderSize.x, geometry.size.y});
    x += expanderSize.x + ComponentRowCellGap;
    if (arranged) {
        arranged = PlaceComponentRowCell(*icon_, geometry, x, ComponentRowIconSize);
    }

    x += ComponentRowIconSize.x + ComponentRowIconGap;
    const float width = geometry.size.x - ComponentRowCellGap - x;
    if (arranged) {
        arranged = PlaceComponentRowCell(*label_, geometry, x,
                                         {width > 0 ? width : 0.0f, label_->GetDesiredSize().y});
    }

    return arranged;
}

Result<void> ComponentTreeRow::OnPaint(ui::PaintList& list, int32 layer) const noexcept {
    ui::StyleBrush background;
    if (selected_) {
        background = ui::StyleBrush::Color(ui::ThemeSlot::Select);
    } else if (hoverCount_ != 0) {
        background = ui::StyleBrush::Color(ui::ThemeSlot::Hover);
        background.opacity = ComponentRowHoveredOpacity;
    } else if (item_.listIndex % 2 != 0) {
        background = ui::StyleBrush::Color(ui::ThemeSlot::Header);
        background.opacity = ComponentRowAlternateOpacity;
    } else {
        return Result<void>::Success();
    }

    return list.TryAddBrush(GetGeometry(), background.Resolve(list.Theme(), list.ColorContext()),
                            LinearColor{1, 1, 1, 1}, layer);
}

void ComponentTreeRow::OnMouseEnter(uint32) noexcept {
    if (++hoverCount_ == 1) {
        InvalidatePaint();
    }
}

void ComponentTreeRow::OnMouseLeave(uint32) noexcept {
    if (hoverCount_ != 0 && --hoverCount_ == 0) {
        InvalidatePaint();
    }
}

} // namespace rocks::editor
