#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "SoundAnalyzerView.h"

#include "SoundAnalyzers.h"

#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <UiCore/PaintList.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiCore/UiHostServices.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>

namespace rocks::editor {

namespace {

constexpr Vec2 DefaultViewSize{180.0f, 120.0f};
constexpr float GridThickness = 1.0f;

ui::Brush Solid() noexcept {
    ui::Brush brush;
    brush.mode = ui::BrushMode::Image;
    return brush;
}

} // namespace

SoundAnalyzerView::SoundAnalyzerView(Allocator& allocator, const SharedPtr<ui::TextShaper>& shaper,
                                     const SharedPtr<const SoundAnalyzers>& analyzers,
                                     TextLiteral name) noexcept
    : Element(allocator), allocator_(allocator), shaper_(shaper), analyzers_(analyzers),
      name_(name), marks_(allocator) {
    SetClipToBounds(true);
}

SoundAnalyzerView::~SoundAnalyzerView() noexcept = default;

void SoundAnalyzerView::Refresh() noexcept {
    if (shownRevision_ != analyzers_->Revision()) {
        shownRevision_ = analyzers_->Revision();
        InvalidatePaint();
    }
}

Result<SharedPtr<ui::TextLabel>> SoundAnalyzerView::AddLabel(const Text& text) noexcept {
    auto label = ui::MakePlainLabel(allocator_, shaper_, text, ui::SmallFontSize);
    if (!label) {
        return label;
    }

    if (auto added = TryAddChild(label.Value()); !added) {
        return Result<SharedPtr<ui::TextLabel>>::Failure(added.Error());
    }

    label.Value()->SetVisibility(ui::Visibility::HitTestInvisible);
    return label;
}

Result<void> SoundAnalyzerView::AddMark(MarkSide side, float position, const Text& text) noexcept {
    auto label = AddLabel(text);
    return label ? marks_.TryPushBack(
                       {.side = side, .position = position, .label = Move(label.Value())})
                 : Result<void>::Failure(label.Error());
}

Result<void> SoundAnalyzerView::SetCornerText(const Text& text) noexcept {
    if (corner_) {
        return ui::BindPlainLabel(*corner_, shaper_, text, ui::SmallFontSize);
    }

    auto label = AddLabel(text);
    if (!label) {
        return Result<void>::Failure(label.Error());
    }

    corner_ = Move(label.Value());
    return Result<void>::Success();
}

void SoundAnalyzerView::ApplyStyles(const ui::UiHostServices& host) noexcept {
    const ui::ChartStyle* style = host.FindStyle<ui::ChartStyle>(ui::ChartStyleName);
    const float gap = (style != nullptr ? *style : ui::DefaultChartStyle()).axisLabelGap;
    if (gap != labelGap_) {
        labelGap_ = gap;
        InvalidateLayout();
    }
}

Box2<float> SoundAnalyzerView::PlotBounds() const noexcept {
    float left = 0.0f;
    float bottom = corner_ ? corner_->GetDesiredSize().y : 0.0f;
    float top = 0.0f;
    for (const Mark& mark : marks_) {
        const Vec2 size = mark.label->GetDesiredSize();
        if (mark.side == MarkSide::Left) {
            left = math::Max(left, size.x + labelGap_);
            // 맨 위 글자의 위 절반이 들어갈 자리다.
            top = math::Max(top, size.y * 0.5f);
        } else {
            bottom = math::Max(bottom, size.y);
        }
    }

    const Vec2 size = GetGeometry().size;
    // 아래 글자가 없으면 맨 아래 왼쪽 글자의 아래 절반만큼 비운다.
    bottom = math::Max(bottom, top);
    return {{left, top}, {math::Max(size.x, left), math::Max(size.y - bottom, top)}};
}

Vec2 SoundAnalyzerView::ComputeDesiredSize(float) const noexcept {
    return DefaultViewSize;
}

Result<void> SoundAnalyzerView::Arrange(const ui::Geometry& geometry) noexcept {
    SetGeometry(geometry);
    const Box2<float> plot = PlotBounds();
    const auto place = [&geometry](ui::TextLabel& label, Vec2 at) noexcept {
        return label.ArrangeIfNeeded(
            geometry.MakeChild(label.GetDesiredSize(), {1, 0, 0, 1, at.x, at.y}, {}, {}));
    };
    for (const Mark& mark : marks_) {
        const Vec2 size = mark.label->GetDesiredSize();
        Vec2 at{};
        if (mark.side == MarkSide::Left) {
            at = {plot.min.x - labelGap_ - size.x,
                  math::Lerp(plot.min.y, plot.max.y, mark.position) - size.y * 0.5f};
        } else {
            at = {math::Lerp(plot.min.x, plot.max.x, mark.position) - size.x * 0.5f, plot.max.y};
        }

        if (auto placed = place(*mark.label, at); !placed) {
            return placed;
        }
    }

    return corner_ ? place(*corner_, {plot.max.x - corner_->GetDesiredSize().x, plot.max.y})
                   : Result<void>::Success();
}

Result<void> SoundAnalyzerView::OnPaint(ui::PaintList& list, int32 layer) const noexcept {
    const ui::ThemeColors& theme = list.Theme();
    const Box2<float> bounds = PlotBounds();
    const Vec2 size = bounds.max - bounds.min;
    if (size.x < 1.0f || size.y < 1.0f) {
        return Result<void>::Success();
    }

    const ui::Geometry plot =
        GetGeometry().MakeChild(size, {1, 0, 0, 1, bounds.min.x, bounds.min.y}, {}, {});
    if (auto painted = list.TryAddBrush(plot, Solid(), theme.Get(ui::ThemeSlot::Recessed), layer);
        !painted) {
        return painted;
    }

    const ui::LineStyle grid{
        .color = theme.Get(ui::ThemeSlot::White25), .thickness = GridThickness, .antialias = false};
    for (const Mark& mark : marks_) {
        if (mark.side == MarkSide::BottomText) {
            continue;
        }

        const bool horizontal = mark.side == MarkSide::Left;
        const float at = math::Round((horizontal ? size.y : size.x) * mark.position);
        const Vec2 line[] = {horizontal ? Vec2{0.0f, at} : Vec2{at, 0.0f},
                             horizontal ? Vec2{size.x, at} : Vec2{at, size.y}};
        if (auto painted = list.TryAddLines(plot, line, grid, layer); !painted) {
            return painted;
        }
    }

    if (auto clipped = list.PushClip(plot); !clipped) {
        return clipped;
    }

    Result<void> painted = PaintPlot(list, plot, layer);
    list.PopClip();
    return painted;
}

ui::AccessibleRole SoundAnalyzerView::GetAccessibleRole() const noexcept {
    return ui::AccessibleRole::Image;
}

Text SoundAnalyzerView::DefaultAccessibleText() const noexcept {
    return Text(name_);
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
