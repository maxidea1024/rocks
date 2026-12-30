#include "ChartLegendItem.h"

#include <Core/Diagnostics/Log.h>
#include <UiCore/PaintList.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiCore/UiHostServices.h>
#include <UiFramework/Text/TextLabel.h>

namespace rocks::ui {

namespace {

constexpr LogCategory LogChartLegend{"UiFramework.Charts"};
// 색 견본 크기·숨김 흐림(px·알파)이다.
constexpr Vec2 LegendSwatchSize{12, 3};
constexpr float LegendHiddenOpacity = 0.35f;
// 점선 견본은 세 토막이다.
constexpr int32 LegendDashPieces = 3;

Brush Solid() noexcept {
    Brush brush;
    brush.mode = BrushMode::Image;
    return brush;
}

} // namespace

ChartLegendItem::ChartLegendItem(Allocator& allocator) noexcept : Element(allocator) {
}

Result<void> ChartLegendItem::Initialize(SharedPtr<TextLabel> label, LinearColor color, bool dashed,
                                         Delegate<void()>&& toggle) noexcept {
    auto added = TryAddChild(label);
    if (!added) {
        return added;
    }

    label_ = Move(label);
    label_->SetVisibility(Visibility::HitTestInvisible);
    color_ = color;
    dashed_ = dashed;
    toggle_ = Move(toggle);
    return Result<void>::Success();
}

void ChartLegendItem::SetAppearance(LinearColor color, bool dashed) noexcept {
    if (color_ == color && dashed_ == dashed) {
        return;
    }

    color_ = color;
    dashed_ = dashed;
    InvalidatePaint();
}

void ChartLegendItem::SetShown(bool shown) noexcept {
    if (shown_ == shown) {
        return;
    }

    shown_ = shown;
    if (auto dimmed = SetRenderOpacity(shown ? 1.0f : LegendHiddenOpacity); !dimmed) {
        Log::Warning(LogChartLegend, "The chart legend opacity could not be changed: {Error}",
                     ErrorCodeName(dimmed.Error()));
    }
}

bool ChartLegendItem::IsShown() const noexcept {
    return shown_;
}

bool ChartLegendItem::IsDashed() const noexcept {
    return dashed_;
}

LinearColor ChartLegendItem::SwatchColor() const noexcept {
    return color_;
}

void ChartLegendItem::ApplyStyles(const UiHostServices& host) noexcept {
    const ChartStyle* style = host.FindStyle<ChartStyle>(ChartStyleName);
    const float gap = (style ? *style : DefaultChartStyle()).legendSwatchGap;
    if (gap != swatchGap_) {
        swatchGap_ = gap;
        InvalidateLayout();
    }
}

Vec2 ChartLegendItem::ComputeDesiredSize(float) const noexcept {
    const Vec2 text = label_ ? label_->GetDesiredSize() : Vec2{};
    return {LegendSwatchSize.x + swatchGap_ + text.x, math::Max(text.y, LegendSwatchSize.y)};
}

Result<void> ChartLegendItem::Arrange(const Geometry& geometry) noexcept {
    SetGeometry(geometry);
    if (!label_) {
        return Result<void>::Success();
    }

    const Vec2 text = label_->GetDesiredSize();
    return label_->ArrangeIfNeeded(geometry.MakeChild(
        text, {1, 0, 0, 1, LegendSwatchSize.x + swatchGap_, (geometry.size.y - text.y) * 0.5f}, {},
        {}));
}

Result<void> ChartLegendItem::OnPaint(PaintList& list, int32 layer) const noexcept {
    const Geometry& geometry = GetGeometry();
    const float y = (geometry.size.y - LegendSwatchSize.y) * 0.5f;
    const int32 pieces = dashed_ ? LegendDashPieces : 1;
    const float piece = LegendSwatchSize.x / static_cast<float>(pieces * 2 - 1);
    for (int32 i = 0; i < pieces; ++i) {
        const float x = piece * static_cast<float>(i * 2);
        const float w = dashed_ ? piece : LegendSwatchSize.x;
        auto painted = list.TryAddBrush(
            geometry.MakeChild({w, LegendSwatchSize.y}, {1, 0, 0, 1, x, y}, {}, {}), Solid(),
            color_, layer);
        if (!painted) {
            return painted;
        }
    }

    return Result<void>::Success();
}

PointerReply ChartLegendItem::OnPointerEvent(const PointerEvent& event) noexcept {
    if (event.type == PointerEventType::Down && event.button == input::MouseButton::Left) {
        toggle_.ExecuteIfBound();
        return {.handled = true};
    }

    return Element::OnPointerEvent(event);
}

bool ChartLegendItem::SupportsKeyboardFocus() const noexcept {
    return true;
}

KeyReply ChartLegendItem::OnKeyEvent(const KeyEvent& key) noexcept {
    if (key.input.type == input::InputEventType::KeyDown && !key.input.repeat &&
        (key.input.key == input::Key::Space || key.input.key == input::Key::Enter)) {
        toggle_.ExecuteIfBound();
        return KeyReply::Handled();
    }

    return Element::OnKeyEvent(key);
}

AccessibleRole ChartLegendItem::GetAccessibleRole() const noexcept {
    return AccessibleRole::CheckBox;
}

AccessibleState ChartLegendItem::GetAccessibleState() const noexcept {
    AccessibleState state;
    state.checked = shown_ ? AccessibleCheck::Checked : AccessibleCheck::Unchecked;
    return state;
}

AccessibleActions ChartLegendItem::GetAccessibleActions() const noexcept {
    return AccessibleActions(AccessibleAction::Toggle);
}

bool ChartLegendItem::PerformAccessibleAction(AccessibleAction action,
                                              const AccessibleArgument&) noexcept {
    if (action != AccessibleAction::Toggle) {
        return false;
    }

    toggle_.ExecuteIfBound();
    return true;
}

} // namespace rocks::ui
