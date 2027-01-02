#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "TextureHistogramView.h"

#include <Base/InitializerList.h>
#include <Core/Math/Color.h>
#include <Core/Math/MathUtility.h>
#include <UiCore/LineStyle.h>
#include <UiCore/PaintList.h>
#include <UiCore/Styles/StyleBrush.h>
#include <UiCore/ThemeColors.h>

namespace rocks::editor {

namespace {

constexpr Vec2 HistogramDesiredSize{160.0f, 96.0f};
constexpr ui::ThemeSlot HistogramColors[TextureHistogramChannels] = {
    ui::ThemeSlot::AccentRed, ui::ThemeSlot::AccentGreen, ui::ThemeSlot::AccentBlue};
constexpr float HistogramFillAlpha = 0.3f;

} // namespace

TextureHistogramView::TextureHistogramView(Allocator& allocator) noexcept : Element(allocator) {
}

void TextureHistogramView::Show(const TextureHistogram& histogram) noexcept {
    histogram_ = histogram;
    InvalidatePaint();
}

Vec2 TextureHistogramView::ComputeDesiredSize(float) const noexcept {
    return HistogramDesiredSize;
}

Result<void> TextureHistogramView::OnPaint(ui::PaintList& list, int32 layer) const noexcept {
    const ui::Geometry& area = GetGeometry();
    const ui::StyleBrush background = ui::StyleBrush::Color(ui::ThemeSlot::Recessed);
    if (auto drawn = list.TryAddBrush(area, background.Resolve(list.Theme(), list.ColorContext()),
                                      LinearColor::White(), layer);
        !drawn || histogram_.texels == 0) {
        return drawn;
    }

    uint32 highest = 1;
    for (const auto& channel : histogram_.counts) {
        for (const uint32 count : channel) {
            highest = math::Max(highest, count);
        }
    }

    const float step = area.size.x / static_cast<float>(TextureHistogramBins - 1);
    for (uint32 channel = 0; channel < TextureHistogramChannels; ++channel) {
        Vec2 line[TextureHistogramBins];
        for (uint32 bin = 0; bin < TextureHistogramBins; ++bin) {
            const float share =
                static_cast<float>(histogram_.counts[channel][bin]) / static_cast<float>(highest);
            line[bin] =
                Vec2(step * static_cast<float>(bin), area.size.y * (1.0f - math::Sqrt(share)));
        }

        Vec2 fill[(TextureHistogramBins - 1) * 6];
        usize at = 0;
        for (uint32 bin = 0; bin + 1 < TextureHistogramBins; ++bin) {
            const Vec2 left(line[bin].x, area.size.y);
            const Vec2 right(line[bin + 1].x, area.size.y);
            for (const Vec2 point : {left, line[bin], line[bin + 1], left, line[bin + 1], right}) {
                fill[at++] = point;
            }
        }

        LinearColor color = list.Theme().Get(HistogramColors[channel]);
        if (auto drawn = list.TryAddLines(area, line, {.color = color}, layer); !drawn) {
            return drawn;
        }

        color.a = HistogramFillAlpha;
        if (auto drawn = list.TryAddTriangles(area, fill, color, layer); !drawn) {
            return drawn;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
