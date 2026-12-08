#include "ChartOverlay.h"

#include <UiCore/PaintList.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiCore/UiHostServices.h>
#include <UiFramework/Text/TextLabel.h>

namespace rocks::ui {

namespace {

constexpr float CursorThickness = 1;

Brush Solid() noexcept {
    Brush brush;
    brush.mode = BrushMode::Image;
    return brush;
}

} // namespace

ChartOverlay::ChartOverlay(Allocator& allocator) noexcept : Element(allocator) {
    SetVisibility(Visibility::SelfHitTestInvisible);
}

Result<void> ChartOverlay::Initialize(SharedPtr<TextLabel> label) noexcept {
    if (!label) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    label_ = Move(label);
    return Result<void>::Success();
}

TextLabel* ChartOverlay::Label() const noexcept {
    return label_.Get();
}

void ChartOverlay::Show(Box2<float> plot, Optional<float> cursor) noexcept {
    plot_ = plot;
    cursor_ = cursor;
    InvalidateArrangement();
    InvalidatePaint();
}

Optional<float> ChartOverlay::Cursor() const noexcept {
    return cursor_;
}

void ChartOverlay::ApplyStyles(const UiHostServices& host) noexcept {
    const ChartStyle* style = host.FindStyle<ChartStyle>(ChartStyleName);
    const ChartStyle& look = style ? *style : DefaultChartStyle();
    if (look.readoutPadding != readoutPadding_ || look.readoutGap != readoutGap_) {
        readoutPadding_ = look.readoutPadding;
        readoutGap_ = look.readoutGap;
        InvalidateArrangement();
        InvalidatePaint();
    }
}

Vec2 ChartOverlay::ComputeDesiredSize(float) const noexcept {
    return {};
}

Box2<float> ChartOverlay::PanelBounds() const noexcept {
    // 트리 밖 레이블이라 Prepass가 없다 — 원하는 크기를 직접 잰다.
    const Vec2 text = label_ ? label_->ComputeDesiredSize(1) : Vec2{};
    const Vec2 size{text.x + readoutPadding_.x + readoutPadding_.z,
                    text.y + readoutPadding_.y + readoutPadding_.w};
    const float cursor = plot_.min.x + (cursor_ ? *cursor_ : 0.0f);
    // 커서 오른쪽, 넘치면 왼쪽에 둔다.
    float x = cursor + readoutGap_;
    if (x + size.x > plot_.max.x) {
        x = cursor - readoutGap_ - size.x;
    }

    const float y = plot_.min.y + readoutGap_;
    return {{x, y}, {x + size.x, y + size.y}};
}

Result<void> ChartOverlay::Arrange(const Geometry& geometry) noexcept {
    SetGeometry(geometry);
    if (!label_ || !cursor_) {
        return Result<void>::Success();
    }

    const Box2<float> panel = PanelBounds();
    return label_->Arrange(geometry.MakeChild(
        label_->ComputeDesiredSize(1),
        {1, 0, 0, 1, panel.min.x + readoutPadding_.x, panel.min.y + readoutPadding_.y}, {}, {}));
}

Result<void> ChartOverlay::OnPaint(PaintList& list, int32 layer) const noexcept {
    if (!cursor_) {
        return Result<void>::Success();
    }

    const ThemeColors& theme = list.Theme();
    const float x = plot_.min.x + *cursor_;
    const Geometry& geometry = GetGeometry();
    auto painted = list.TryAddBrush(geometry.MakeChild({CursorThickness, plot_.max.y - plot_.min.y},
                                                       {1, 0, 0, 1, x, plot_.min.y}, {}, {}),
                                    Solid(), theme.Get(ThemeSlot::Primary), layer);
    if (!painted) {
        return painted;
    }

    // 판 바탕은 툴팁 바탕이다.
    const Box2<float> panel = PanelBounds();
    const StyleBrush& background =
        FindStyle<ToolTipStyle>(ToolTipStyleName, DefaultToolTipStyle()).background;
    painted = list.TryAddBrush(
        geometry.MakeChild(panel.max - panel.min, {1, 0, 0, 1, panel.min.x, panel.min.y}, {}, {}),
        background.Resolve(theme, list.ColorContext()), {1, 1, 1, 1}, layer);
    if (!painted || !label_) {
        return painted;
    }

    return label_->OnPaint(list, layer);
}

} // namespace rocks::ui
