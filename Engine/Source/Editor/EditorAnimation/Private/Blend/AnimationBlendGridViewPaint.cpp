#include "AnimationBlendGridIcons.h"
#include "AnimationBlendGridMetrics.h"
#include "AnimationBlendGridView.h"

#include <AnimationRuntime/Blend/AnimationBlendInput.h>
#include <Core/Math/MathUtility.h>
#include <ToolElements/Editing/EditPaint.h>
#include <UiCore/Brush.h>
#include <UiCore/PaintList.h>
#include <UiCore/Styles/CoreIcons.h>

#include <Base/InitializerList.h>

// 격자 화면의 그리기다(Docs/Design/AnimationBlend 10.5.1절). 자리는 AnimationBlendGridView.cpp가
// 정한다.

namespace rocks::editor {

namespace animation_blend_grid_paint {

using ui::PaintSolid;
using ui::ThemeSlot;
using ui::WithAlpha;

// 눈금은 글자색에 이 불투명도를 곱한다.
constexpr float GridLineAlpha = 0.12f;
constexpr float CenterLineAlpha = 0.35f;
constexpr float LineWidth = 1.0f;
// 눈금이 이보다 촘촘하면 몇 칸마다 하나만 그린다(픽셀).
constexpr double MinimumLineSpacing = 4.0;
constexpr float TriangleFillAlpha = 0.03f;
constexpr float TriangleEdgeAlpha = 0.6f;
constexpr float ThinFillAlpha = 0.5f;
constexpr float CurrentFillAlpha = 0.2f;
constexpr float CurrentEdgeAlpha = 0.5f;
constexpr float CurrentEdgeWidth = 2.0f;
constexpr float CurrentLineWidth = 4.0f;
// 자기 자리의 가중이 낮다는 원이다.
constexpr float LowWeightRadius = 8.0f;
constexpr float LowWeightAlpha = 0.4f;
// 가중 원의 반지름은 가중 0에서 1까지 이 둘 사이다.
constexpr float WeightRadius = 5.5f;
constexpr float WeightRadiusRange = 10.5f;
constexpr float WeightAlpha = 0.35f;
constexpr float SmoothedAlpha = 0.45f;
// 완화한 점이 입력과 이만큼 떨어지면 그린다(픽셀).
constexpr float SmoothedDistance = 0.5f;
constexpr float SelectedOutline = 2.0f;
constexpr float TagRadius = 3.0f;
constexpr float TagAlpha = 0.85f;

Result<void> PaintDisk(ui::PaintList& list, const ui::Geometry& geometry, Vec2 center, float radius,
                       LinearColor color, int32 layer) noexcept {
    const Vec2 at = center - Vec2{radius, radius};
    return list.TryAddBrush(
        geometry.MakeChild({radius * 2, radius * 2}, {1, 0, 0, 1, at.x, at.y}, {}, {}),
        ui::Brush::PillBox(color), {1, 1, 1, 1}, layer);
}

Result<void> PaintIcon(ui::PaintList& list, const ui::Geometry& geometry, Vec2 center, Vec2 size,
                       ui::VectorImageKey icon, LinearColor color, int32 layer) noexcept {
    const Vec2 at = center - size * 0.5f;
    return list.TryAddBrush(geometry.MakeChild(size, {1, 0, 0, 1, at.x, at.y}, {}, {}),
                            ui::Brush::Vector(icon, size), color, layer);
}

Result<void> PaintLine(ui::PaintList& list, const ui::Geometry& geometry, Vec2 from, Vec2 to,
                       LinearColor color, float width, int32 layer) noexcept {
    const Vec2 points[] = {from, to};
    return list.TryAddLines(geometry, points, {.color = color, .thickness = width}, layer);
}

Result<void> PaintFrame(ui::PaintList& list, const ui::Geometry& geometry, const Box2<float>& box,
                        LinearColor color, float width, int32 layer) noexcept {
    return list.TryAddBrush(
        geometry.MakeChild(box.max - box.min, {1, 0, 0, 1, box.min.x, box.min.y}, {}, {}),
        ui::Brush::RoundedBox({0, 0, 0, 0}, 0.0f, color, width), {1, 1, 1, 1}, layer);
}

// 몇 칸마다 하나를 그릴지다.
uint64 LineStep(float length, uint32 divisions) noexcept {
    const double spacing = static_cast<double>(length) / static_cast<double>(divisions);
    return spacing >= MinimumLineSpacing
               ? 1
               : static_cast<uint64>(math::Ceil(MinimumLineSpacing / spacing));
}

// coordinate(0에서 1)가 든 칸의 양 끝이다. 표본이 퍼지지 않은 축(점 하나)은 전체가 한 칸이다.
Vec2d CellSpan(double coordinate, uint32 points) noexcept {
    if (points <= 1) {
        return {0, 1};
    }

    const double cells = static_cast<double>(points - 1);
    const double cell =
        math::Min(math::Floor(math::Clamp(coordinate, 0.0, 1.0) * cells), cells - 1);
    return {cell / cells, (cell + 1) / cells};
}

} // namespace animation_blend_grid_paint

ui::ThemeSlot AnimationBlendGridView::SampleColor(uint32 sample) const noexcept {
    const bool isSelected = selected_ == Optional<uint32>(sample);
    if (isSelected && gesture_ == Gesture::MoveSample) {
        return ui::ThemeSlot::PrimaryHover;
    }

    // 고른 것은 밝은 테두리로도 보이므로 무효 색이 먼저다.
    if (samples_[sample].isInvalid) {
        return ui::ThemeSlot::Warning;
    }

    if (isSelected) {
        return ui::ThemeSlot::Select;
    }

    return hovered_.sample == Optional<uint32>(sample) ? ui::ThemeSlot::ForegroundHover
                                                       : ui::ThemeSlot::Foreground;
}

Result<void> AnimationBlendGridView::PaintGrid(ui::PaintList& list, int32 layer) const noexcept {
    using namespace animation_blend_grid_paint;
    const ui::Geometry& geometry = GetGeometry();
    const Box2<float>& area = transform_.Area();
    const Vec2 size = area.max - area.min;
    const LinearColor ink = list.Theme().Get(ThemeSlot::Foreground);
    const LinearColor faint = WithAlpha(ink, GridLineAlpha);
    for (uint32 axis = 0; axis < transform_.AxisCount(); ++axis) {
        const uint32 divisions = axes_[axis].gridDivisions;
        if (!transform_.IsUsable(axis) || divisions == 0) {
            continue;
        }

        const float length = axis == 0 ? size.x : size.y;
        const uint64 step = LineStep(length, divisions);
        for (uint64 i = step; i < divisions; i += step) {
            const float offset =
                static_cast<float>(static_cast<double>(length) * static_cast<double>(i) /
                                   static_cast<double>(divisions));
            const float at = math::Round(axis == 0 ? area.min.x + offset : area.max.y - offset);
            const Box2<float> line =
                axis == 0 ? Box2<float>{{at, area.min.y}, {at + LineWidth, area.max.y}}
                          : Box2<float>{{area.min.x, at}, {area.max.x, at + LineWidth}};
            if (auto painted = PaintSolid(list, geometry, line, faint, layer); !painted) {
                return painted;
            }
        }
    }

    if (transform_.AxisCount() == 1) {
        const float middle = math::Round((area.min.y + area.max.y) * 0.5f);
        if (auto painted =
                PaintSolid(list, geometry, {{area.min.x, middle}, {area.max.x, middle + LineWidth}},
                           WithAlpha(ink, CenterLineAlpha), layer);
            !painted) {
            return painted;
        }
    }

    return PaintFrame(list, geometry, area, WithAlpha(ink, CenterLineAlpha), LineWidth, layer);
}

Result<void> AnimationBlendGridView::PaintTriangles(ui::PaintList& list,
                                                    int32 layer) const noexcept {
    using namespace animation_blend_grid_paint;
    if (!hasLayout_ || usesGrid_ || !options_.showsTriangles || transform_.AxisCount() < 2) {
        return Result<void>::Success();
    }

    const ui::Geometry& geometry = GetGeometry();
    const LinearColor edge = WithAlpha(list.Theme().Get(ThemeSlot::Foreground), TriangleEdgeAlpha);
    for (usize i = 1; i < layout_.line.Size(); ++i) {
        if (auto painted =
                PaintLine(list, geometry, samples_[layout_.line[i - 1].sample].center,
                          samples_[layout_.line[i].sample].center, edge, LineWidth, layer);
            !painted) {
            return painted;
        }
    }

    const LinearColor fill = WithAlpha(list.Theme().Get(ThemeSlot::Highlight), TriangleFillAlpha);
    const LinearColor thin = WithAlpha(list.Theme().Get(ThemeSlot::Error), ThinFillAlpha);
    for (usize i = 0; i < layout_.triangles.Size(); ++i) {
        const AnimationBlendTriangle& triangle = layout_.triangles[i];
        const Vec2 corners[AnimationBlendTriangle::VertexCount] = {
            samples_[triangle.samples[0]].center, samples_[triangle.samples[1]].center,
            samples_[triangle.samples[2]].center};
        if (auto painted = list.TryAddTriangles(geometry, corners, thin_[i] ? thin : fill, layer);
            !painted) {
            return painted;
        }
    }

    // 칠하기가 이웃의 변을 덮지 않게 변은 나중에 그린다. 두 삼각형이 나누는 변은 앞의 것만 그린다.
    for (usize i = 0; i < layout_.triangles.Size(); ++i) {
        const AnimationBlendTriangle& triangle = layout_.triangles[i];
        for (uint32 side = 0; side < AnimationBlendTriangle::VertexCount; ++side) {
            if (triangle.neighbors[side] < i) {
                continue;
            }

            const uint32 next = (side + 1) % AnimationBlendTriangle::VertexCount;
            if (auto painted =
                    PaintLine(list, geometry, samples_[triangle.samples[side]].center,
                              samples_[triangle.samples[next]].center, edge, LineWidth, layer);
                !painted) {
                return painted;
            }
        }
    }

    return Result<void>::Success();
}

Result<void> AnimationBlendGridView::PaintCurrentPart(ui::PaintList& list,
                                                      int32 layer) const noexcept {
    using namespace animation_blend_grid_paint;
    const Optional<Vec2d>& input = smoothed_ ? smoothed_ : preview_;
    if (!showsDetail_ || !hasLayout_ || !input) {
        return Result<void>::Success();
    }

    const ui::Geometry& geometry = GetGeometry();
    const LinearColor accent = list.Theme().Get(ThemeSlot::AccentGreen);
    const LinearColor fill = WithAlpha(accent, CurrentFillAlpha);
    const LinearColor edge = WithAlpha(accent, CurrentEdgeAlpha);
    if (usesGrid_) {
        const Vec2d point = NormalizeAnimationBlendInput(
            axes_.View(), ClampAnimationBlendInput(axes_.View(), *input));
        const Vec2d across = CellSpan(point.x, layout_.gridCounts[0]);
        const Vec2d up = CellSpan(point.y, layout_.gridCounts[1]);
        const Box2<float>& area = transform_.Area();
        const Vec2 size = area.max - area.min;
        const Box2<float> cell{{area.min.x + size.x * static_cast<float>(across.x),
                                area.max.y - size.y * static_cast<float>(up.y)},
                               {area.min.x + size.x * static_cast<float>(across.y),
                                area.max.y - size.y * static_cast<float>(up.x)}};
        auto painted = PaintSolid(list, geometry, cell, fill, layer);
        return painted ? PaintFrame(list, geometry, cell, edge, CurrentEdgeWidth, layer)
                       : Move(painted);
    }

    // 삼각형으로 섞으면 셋까지다.
    Vec2 corners[AnimationBlendTriangle::VertexCount];
    uint32 count = 0;
    for (const ShownSample& sample : samples_) {
        if (sample.weight > 0 && count < AnimationBlendTriangle::VertexCount) {
            corners[count++] = sample.center;
        }
    }

    if (count == AnimationBlendTriangle::VertexCount) {
        if (auto painted = list.TryAddTriangles(geometry, corners, fill, layer); !painted) {
            return painted;
        }

        const Vec2 outline[] = {corners[0], corners[1], corners[2], corners[0]};
        return list.TryAddLines(geometry, outline, {.color = edge, .thickness = CurrentEdgeWidth},
                                layer);
    }

    return count == 2
               ? PaintLine(list, geometry, corners[0], corners[1], edge, CurrentLineWidth, layer)
               : Result<void>::Success();
}

Result<void> AnimationBlendGridView::PaintCircles(ui::PaintList& list, int32 layer) const noexcept {
    using namespace animation_blend_grid_paint;
    const LinearColor low = list.Theme().Get(ThemeSlot::Error);
    const LinearColor accent = WithAlpha(list.Theme().Get(ThemeSlot::AccentGreen), WeightAlpha);
    for (const ShownSample& sample : samples_) {
        if (sample.selfWeight <= AnimationBlendLowSelfWeight) {
            const float lack = 1.0f - sample.selfWeight / AnimationBlendLowSelfWeight;
            if (auto painted = PaintDisk(list, GetGeometry(), sample.center, LowWeightRadius,
                                         WithAlpha(low, lack * LowWeightAlpha), layer);
                !painted) {
                return painted;
            }
        }

        if (sample.weight > 0) {
            if (auto painted =
                    PaintDisk(list, GetGeometry(), sample.center,
                              WeightRadius + WeightRadiusRange * sample.weight, accent, layer);
                !painted) {
                return painted;
            }
        }
    }

    return Result<void>::Success();
}

Result<void> AnimationBlendGridView::PaintPreview(ui::PaintList& list, int32 layer) const noexcept {
    using namespace animation_blend_grid_paint;
    if (!preview_) {
        return Result<void>::Success();
    }

    const LinearColor accent = list.Theme().Get(ThemeSlot::AccentGreen);
    const Vec2 center = PointCenter(*preview_);
    if (smoothed_) {
        const Vec2 smoothed = PointCenter(*smoothed_);
        if (Distance(center, smoothed) >= SmoothedDistance) {
            if (auto painted =
                    PaintIcon(list, GetGeometry(), smoothed, icons::BlendPreviewPointSize,
                              icons::BlendPreviewPoint, WithAlpha(accent, SmoothedAlpha), layer);
                !painted) {
                return painted;
            }
        }
    }

    return PaintIcon(list, GetGeometry(), center, icons::BlendPreviewPointSize,
                     icons::BlendPreviewPoint, accent, layer);
}

Result<void> AnimationBlendGridView::PaintSamples(ui::PaintList& list, int32 layer) const noexcept {
    using namespace animation_blend_grid_paint;
    const ui::Geometry& geometry = GetGeometry();
    const auto paint = [&](uint32 index) noexcept {
        const Vec2 center = samples_[index].center;
        if (selected_ == Optional<uint32>(index)) {
            const Vec2 outline{SelectedOutline * 2, SelectedOutline * 2};
            if (auto painted = PaintIcon(list, geometry, center, icons::BlendSampleSize + outline,
                                         icons::BlendSample,
                                         list.Theme().Get(ThemeSlot::ForegroundHover), layer);
                !painted) {
                return painted;
            }
        }

        return PaintIcon(list, geometry, center, icons::BlendSampleSize, icons::BlendSample,
                         list.Theme().Get(SampleColor(index)), layer);
    };
    for (uint32 i = 0; i < samples_.Size(); ++i) {
        if (!(selected_ == Optional<uint32>(i))) {
            if (auto painted = paint(i); !painted) {
                return painted;
            }
        }
    }

    // 고른 것은 가까운 다른 표본에 가리지 않는다.
    if (IsSampleShown(selected_)) {
        if (auto painted = paint(*selected_); !painted) {
            return painted;
        }
    }

    for (const AnimationBlendDropMark& mark : dropMarks_) {
        const ThemeSlot color = mark.isAllowed ? ThemeSlot::AccentGreen : ThemeSlot::Error;
        if (auto painted = PaintIcon(
                list, geometry, transform_.ToLocal(mark.value, transform_.Area()),
                icons::BlendSampleSize, icons::BlendSample, list.Theme().Get(color), layer);
            !painted) {
            return painted;
        }
    }

    return Result<void>::Success();
}

Result<void> AnimationBlendGridView::PaintAxes(ui::PaintList& list, int32 layer) const noexcept {
    using namespace animation_blend_grid_paint;
    using namespace blend_grid;
    constexpr ui::VectorImageKey Arrows[AnimationBlendGridAxes] = {ui::icons::ChevronRight,
                                                                   ui::icons::ChevronUp};
    for (usize i = 0; i < axisLabels_; ++i) {
        const usize axis = i / LabelsPerAxis;
        const bool isName = i % LabelsPerAxis == NameLabel;
        if (isName && !showsAxisName_[axis]) {
            continue;
        }

        if (auto painted = labels_.PaintOne(list, i, layer); !painted) {
            return painted;
        }

        if (isName) {
            if (auto painted =
                    PaintIcon(list, GetGeometry(), axisArrowAt_[axis] + ArrowSize * 0.5f, ArrowSize,
                              Arrows[axis], list.Theme().Get(ThemeSlot::Foreground), layer);
                !painted) {
                return painted;
            }
        }
    }

    return Result<void>::Success();
}

Result<void> AnimationBlendGridView::PaintTags(ui::PaintList& list, int32 layer) const noexcept {
    using namespace animation_blend_grid_paint;
    const LinearColor fill = WithAlpha(list.Theme().Get(ThemeSlot::Dropdown), TagAlpha);
    for (const Tag& tag : tags_) {
        auto painted = list.TryAddBrush(
            GetGeometry().MakeChild(tag.box.max - tag.box.min,
                                    {1, 0, 0, 1, tag.box.min.x, tag.box.min.y}, {}, {}),
            ui::Brush::RoundedBox(fill, TagRadius), {1, 1, 1, 1}, layer);
        if (painted) {
            painted = labels_.PaintOne(list, tag.label, layer);
        }

        if (!painted) {
            return painted;
        }
    }

    return Result<void>::Success();
}

Result<void> AnimationBlendGridView::OnPaint(ui::PaintList& list, int32 layer) const noexcept {
    using namespace animation_blend_grid_paint;
    auto painted =
        PaintSolid(list, GetGeometry(), Bounds(), list.Theme().Get(ThemeSlot::Recessed), layer);
    if (!painted || source_ == nullptr || !transform_.IsVisible()) {
        return painted;
    }

    using Part = Result<void> (AnimationBlendGridView::*)(ui::PaintList&, int32) const noexcept;
    constexpr Part Parts[] = {
        &AnimationBlendGridView::PaintGrid,        &AnimationBlendGridView::PaintTriangles,
        &AnimationBlendGridView::PaintCurrentPart, &AnimationBlendGridView::PaintCircles,
        &AnimationBlendGridView::PaintPreview,     &AnimationBlendGridView::PaintSamples,
        &AnimationBlendGridView::PaintAxes,        &AnimationBlendGridView::PaintTags};
    for (const Part part : Parts) {
        if (auto done = (this->*part)(list, layer); !done) {
            return done;
        }
    }

    return painted;
}

} // namespace rocks::editor
