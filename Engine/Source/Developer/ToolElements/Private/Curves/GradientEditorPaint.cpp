#include "CurveKeyDrag.h"
#include "GradientStopTable.h"

#include <ToolElements/Editing/EditPaint.h>
#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>
#include <ToolElements/Curves/CurveIcons.h>
#include <ToolElements/Curves/GradientEditor.h>
#include <UiCore/Checkerboard.h>
#include <UiFramework/Application/UiTimer.h>
#include <UiFramework/Layout/Frame.h>
#include <UiFramework/Popups/MenuAnchor.h>
#include <UiFramework/Text/TextLabel.h>
#include <UiFramework/Text/TextShaper.h>

// 그라데이션 편집기의 막대와 정지점 그림이다(Docs/Design/UiToolkit 53.12.6절).

namespace rocks::ui {

namespace {

// 따로 그릴 때 색이 차지하는 높이다(UE).
constexpr float GradientColorShare = 0.7f;
// 포인터가 올라간 줄의 바탕 불투명도다(UE).
constexpr float GradientStripAlpha = 0.15f;

Geometry ChildBox(const Geometry& geometry, const Box2<float>& box) noexcept {
    return geometry.MakeChild(box.max - box.min, {1, 0, 0, 1, box.min.x, box.min.y}, {}, {});
}

} // namespace

Result<void> GradientEditor::PaintBar(PaintList& list, int32 layer) const noexcept {
    if (colorBar_.IsEmpty()) {
        return Result<void>::Success();
    }

    const Geometry& geometry = GetGeometry();
    const Box2<float> bar = BarBox();
    if (!separate_) {
        auto painted = transparent_ ? PaintCheckerboard(list, ChildBox(geometry, bar), {}, layer)
                                    : Result<void>::Success();
        return painted ? list.TryAddGradient(ChildBox(geometry, bar), colorBar_.View(),
                                             GradientAxis::Horizontal, {}, layer)
                       : Move(painted);
    }

    const float split = math::Round(bar.min.y + (bar.max.y - bar.min.y) * GradientColorShare);
    Array<GradientStop> opaque(allocator_);
    if (auto reserved = opaque.TryReserve(colorBar_.Size()); !reserved) {
        return reserved;
    }

    for (GradientStop stop : colorBar_) {
        stop.color.a = 1;
        (void)opaque.TryPushBack(stop);
    }

    auto painted = list.TryAddGradient(ChildBox(geometry, {bar.min, {bar.max.x, split}}),
                                       opaque.View(), GradientAxis::Horizontal, {}, layer);
    return painted ? list.TryAddGradient(ChildBox(geometry, {{bar.min.x, split}, bar.max}),
                                         opacityBar_.View(), GradientAxis::Horizontal, {}, layer)
                   : Move(painted);
}

bool GradientEditor::IsStopShown(const GradientStopMark& stop) const noexcept {
    // 반 픽셀은 끝 정지점의 반올림이다.
    const Box2<float> bar = BarBox();
    const float x = TimeToX(stop.time);
    return x >= bar.min.x - 0.5f && x <= bar.max.x + 0.5f;
}

Result<void> GradientEditor::PaintStop(PaintList& list, const GradientStopMark& stop, bool selected,
                                       int32 layer) const noexcept {
    if (!IsStopShown(stop)) {
        return Result<void>::Success();
    }

    const float x = TimeToX(stop.time);
    const Geometry& geometry = GetGeometry();
    const Vec2 size = icons::GradientStopSize;
    const Vec2 swatch = icons::GradientStopSwatchSize;
    const bool color = stop.kind == GradientStopKind::Color;
    const Vec2 at{x - size.x * 0.5f, color ? 0.0f : geometry.size.y - size.y};
    auto painted = list.TryAddBrush(
        ChildBox(geometry, {at, at + size}),
        Brush::Vector(color ? icons::GradientStopDown : icons::GradientStopUp, size),
        list.Theme().Get(selected ? ThemeSlot::Primary : ThemeSlot::Foreground), layer);
    if (!painted) {
        return painted;
    }

    LinearColor ink = table_->ColorAt(stop.time);
    if (color) {
        ink = {math::Clamp(ink.r, 0.0f, 1.0f), math::Clamp(ink.g, 0.0f, 1.0f),
               math::Clamp(ink.b, 0.0f, 1.0f), 1};
    } else {
        const float alpha = math::Clamp(ink.a, 0.0f, 1.0f);
        ink = {alpha, alpha, alpha, 1};
    }

    const float inset = icons::GradientStopSwatchInset;
    const Vec2 inner{at.x + (size.x - swatch.x) * 0.5f,
                     color ? at.y + inset : at.y + size.y - inset - swatch.y};
    return PaintSolid(list, geometry, {inner, inner + swatch}, ink, layer);
}

Result<void> GradientEditor::OnPaint(PaintList& list, int32 layer) const noexcept {
    if (!table_ || !table_->HasSources()) {
        return Result<void>::Success();
    }

    auto painted = PaintBar(list, layer);
    if (!painted || !showStops_) {
        return painted;
    }

    if (hoveredStrip_) {
        const Vec2 size = GetGeometry().size;
        const Box2<float> bar = BarBox();
        const float strip = icons::GradientStopSize.y;
        const float top = *hoveredStrip_ == GradientStopKind::Color ? 0.0f : size.y - strip;
        painted = PaintSolid(list, GetGeometry(), {{bar.min.x, top}, {bar.max.x, top + strip}},
                             WithAlpha(list.Theme().Get(ThemeSlot::Foreground), GradientStripAlpha),
                             layer);
    }

    // 고른 정지점을 맨 위에 그린다.
    for (const GradientStopKind kind : {GradientStopKind::Color, GradientStopKind::Opacity}) {
        for (const GradientStopMark& stop : table_->Stops(kind)) {
            if (painted && !(selected_ && stop.SameKeys(*selected_))) {
                painted = PaintStop(list, stop, false, layer);
            }
        }
    }

    return painted && selected_ ? PaintStop(list, *selected_, true, layer) : Move(painted);
}

} // namespace rocks::ui
