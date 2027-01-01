#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "FontMetricLabel.h"

#include <Core/Math/MathUtility.h>
#include <Core/Math/Vector2.h>
#include <UiCore/LineStyle.h>
#include <UiCore/PaintList.h>

namespace rocks::editor {

namespace {

namespace font_metric_label_file {

// 표시 하나를 선으로 그린다. 선은 칸의 안쪽에 놓아 칸보다 커지지 않는다.
Result<void> PaintShape(ui::PaintList& list, const ui::Geometry& area, const FontMetricShape& shape,
                        int32 layer) noexcept {
    constexpr float Thickness = 1.0f;
    const ui::LineStyle style{
        .color = FontMetricColor(shape.kind), .thickness = Thickness, .antialias = false};
    const Vec2 low = shape.box.min;
    const Vec2 high = shape.box.max;
    if (shape.kind == FontMetricKind::Baseline) {
        const Vec2 points[] = {low, high};
        return list.TryAddLines(area, points, style, layer);
    }

    const float inset = Thickness * 0.5f;
    const Vec2 a(low.x + inset, low.y + inset);
    const Vec2 b(math::Max(high.x - inset, a.x), math::Max(high.y - inset, a.y));
    const Vec2 points[] = {a, {b.x, a.y}, b, {a.x, b.y}, a};
    return list.TryAddLines(area, points, style, layer);
}

} // namespace font_metric_label_file

} // namespace

using namespace font_metric_label_file;

LinearColor FontMetricColor(FontMetricKind kind) noexcept {
    switch (kind) {
    case FontMetricKind::Glyph:
        return LinearColor::FromSRGB(Color(243, 156, 18));
    case FontMetricKind::Cluster:
        return {1.0f, 1.0f, 0.0f, 1.0f};
    case FontMetricKind::Baseline:
        return {1.0f, 0.0f, 0.0f, 1.0f};
    case FontMetricKind::Line:
        break;
    }

    return {0.0f, 1.0f, 0.0f, 1.0f};
}

FontMetricLabel::FontMetricLabel(Allocator& allocator) noexcept
    : TextLabel(allocator), allocator_(allocator) {
}

void FontMetricLabel::SetDrawsMetrics(bool draws) noexcept {
    if (draws_ != draws) {
        draws_ = draws;
        InvalidatePaint();
    }
}

Result<void> FontMetricLabel::CollectMetrics(Array<FontMetricShape>& out) const noexcept {
    out.Clear();
    const auto clusters = ShapedClusters();
    const auto glyphs = ShapedGlyphs();
    const auto lines = Layout().Lines();
    const auto visual = Layout().VisualClusters();
    const float paragraphAscent = Baseline() > 0.0f ? Baseline() : LineHeight();

    // 글리프는 논리 차례이고 줄은 보이는 차례라, 글자 묶음마다 첫 글리프를 적어 둔다.
    Array<usize> firstGlyphs(allocator_);
    if (auto sized = firstGlyphs.TryResize(clusters.Size() + 1); !sized) {
        return sized;
    }

    usize next = 0;
    for (usize index = 0; index < clusters.Size(); ++index) {
        firstGlyphs[index] = next;
        while (next < glyphs.Size() && glyphs[next].clusterIndex == index) {
            ++next;
        }
    }

    firstGlyphs[clusters.Size()] = next;

    // 글리프 상자는 글자 묶음의 위에서 잰 자리에 있다(TextLabel의 배치와 같은 식 — UiToolkit
    // 27.5절).
    const auto visit = [&](auto&& addCluster) noexcept -> Result<void> {
        for (const text::TextLine& line : lines) {
            for (usize index = 0; index < line.visualCount; ++index) {
                const auto& placed = visual[line.firstVisual + index];
                const text::TextCluster& cluster = clusters[placed.logicalIndex];
                const float ascent = cluster.hasMetrics ? cluster.ascent : paragraphAscent;
                const Vec2 origin(placed.x, line.y + line.baseline - ascent);
                if (auto added = addCluster(placed.logicalIndex, origin); !added) {
                    return added;
                }
            }
        }

        return Result<void>::Success();
    };
    const auto boxOf = [&](usize glyph, Vec2 origin) noexcept {
        const ui::PaintGlyph& shown = glyphs[glyph].glyph;
        const Vec2 low = origin + shown.position;
        return Box2<float>{low, low + shown.size};
    };
    const auto isDrawn = [&](usize glyph) noexcept {
        const Vec2 size = glyphs[glyph].glyph.size;
        return size.x > 0.0f && size.y > 0.0f;
    };

    Result<void> added = visit([&](usize cluster, Vec2 origin) noexcept -> Result<void> {
        for (usize glyph = firstGlyphs[cluster]; glyph < firstGlyphs[cluster + 1]; ++glyph) {
            if (!isDrawn(glyph)) {
                continue;
            }

            if (auto pushed = out.TryPushBack({FontMetricKind::Glyph, boxOf(glyph, origin)});
                !pushed) {
                return pushed;
            }
        }

        return Result<void>::Success();
    });
    if (!added) {
        return added;
    }

    added = visit([&](usize cluster, Vec2 origin) noexcept -> Result<void> {
        Box2<float> bounds{};
        bool isEmpty = true;
        for (usize glyph = firstGlyphs[cluster]; glyph < firstGlyphs[cluster + 1]; ++glyph) {
            if (!isDrawn(glyph)) {
                continue;
            }

            const Box2<float> box = boxOf(glyph, origin);
            if (isEmpty) {
                bounds = box;
                isEmpty = false;
                continue;
            }

            bounds.min = {math::Min(bounds.min.x, box.min.x), math::Min(bounds.min.y, box.min.y)};
            bounds.max = {math::Max(bounds.max.x, box.max.x), math::Max(bounds.max.y, box.max.y)};
        }

        return isEmpty ? Result<void>::Success()
                       : out.TryPushBack({FontMetricKind::Cluster, bounds});
    });
    if (!added) {
        return added;
    }

    for (const text::TextLine& line : lines) {
        const float baseline = line.y + line.baseline;
        added = out.TryPushBack(
            {FontMetricKind::Baseline, {{line.x, baseline}, {line.x + line.width, baseline}}});
        if (added) {
            added =
                out.TryPushBack({FontMetricKind::Line,
                                 {{line.x, line.y}, {line.x + line.width, line.y + line.height}}});
        }

        if (!added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<void> FontMetricLabel::OnPaint(ui::PaintList& list, int32 layer) const noexcept {
    if (auto painted = TextLabel::OnPaint(list, layer); !painted || !draws_) {
        return painted;
    }

    Array<FontMetricShape> shapes(allocator_);
    if (auto collected = CollectMetrics(shapes); !collected) {
        return collected;
    }

    for (const FontMetricShape& shape : shapes) {
        if (auto painted = PaintShape(list, GetGeometry(), shape, layer); !painted) {
            return painted;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
