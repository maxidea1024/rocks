#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "SoundMeterView.h"

#include "SoundAnalyzers.h"
#include "SoundLevelScale.h"

#include <Core/Math/MathUtility.h>
#include <Localization/Loc.h>
#include <UiCore/PaintList.h>

namespace rocks::editor {

namespace {

constexpr SoundLevelScale MeterScale{.bottomDb = -60.0f, .topDb = 0.0f};
constexpr float MaxBarWidth = 24.0f;
constexpr float BarGap = 2.0f;
constexpr float HeldThickness = 2.0f;
constexpr float PeakOpacity = 0.35f;

// 막대가 이 dB부터 색을 바꾼다.
struct MeterBand {
    float fromDb;
    ui::ThemeSlot color;
};

constexpr MeterBand MeterBands[] = {{-60.0f, ui::ThemeSlot::AccentGreen},
                                    {-12.0f, ui::ThemeSlot::AccentYellow},
                                    {-3.0f, ui::ThemeSlot::AccentOrange}};

Result<void> AddRect(ui::PaintList& list, const ui::Geometry& plot, Vec2 min, Vec2 max,
                     LinearColor color, int32 layer) noexcept {
    const Vec2 corners[] = {min, {max.x, min.y}, max, min, max, {min.x, max.y}};
    return max.y > min.y ? list.TryAddTriangles(plot, corners, color, layer)
                         : Result<void>::Success();
}

// 바닥에서 top(0에서 1)까지 dB 구간마다의 색으로 채운다.
Result<void> AddBar(ui::PaintList& list, const ui::Geometry& plot, float left, float right,
                    float top, float opacity, int32 layer) noexcept {
    const float height = plot.size.y;
    constexpr usize Count = sizeof(MeterBands) / sizeof(MeterBands[0]);
    for (usize at = 0; at < Count; ++at) {
        const float from = MeterScale.FromDecibels(MeterBands[at].fromDb);
        const float to = math::Min(
            top, at + 1 < Count ? MeterScale.FromDecibels(MeterBands[at + 1].fromDb) : 1.0f);
        LinearColor color = list.Theme().Get(MeterBands[at].color);
        color.a *= opacity;
        if (auto added = AddRect(list, plot, {left, height * (1.0f - to)},
                                 {right, height * (1.0f - from)}, color, layer);
            !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

} // namespace

SoundMeterView::SoundMeterView(Allocator& allocator, const SharedPtr<ui::TextShaper>& shaper,
                               const SharedPtr<const SoundAnalyzers>& analyzers) noexcept
    : SoundAnalyzerView(allocator, shaper, analyzers,
                        Loc("SoundAnalyzers.MeterName", "Sound level of each channel")) {
}

Result<void> SoundMeterView::Initialize() noexcept {
    struct Row {
        float decibels;
        TextLiteral text;
    };

    const Row rows[] = {{0.0f, Invariant("0")},     {-12.0f, Invariant("-12")},
                        {-24.0f, Invariant("-24")}, {-36.0f, Invariant("-36")},
                        {-48.0f, Invariant("-48")}, {-60.0f, Invariant("-60")}};
    for (const Row& row : rows) {
        if (auto added = AddMark(MarkSide::Left, 1.0f - MeterScale.FromDecibels(row.decibels),
                                 Text(row.text));
            !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<void> SoundMeterView::PaintPlot(ui::PaintList& list, const ui::Geometry& plot,
                                       int32 layer) const noexcept {
    const Span<const SoundMeterLevel> levels = Analyzers().Meter().Levels();
    if (levels.IsEmpty()) {
        return Result<void>::Success();
    }

    const float count = static_cast<float>(levels.Size());
    const float slot = math::Min(plot.size.x / count, MaxBarWidth + BarGap);
    const float width = math::Max(slot - BarGap, 1.0f);
    float left = math::Round((plot.size.x - slot * count + BarGap) * 0.5f);
    for (const SoundMeterLevel& level : levels) {
        const float right = left + width;
        auto painted =
            AddBar(list, plot, left, right, MeterScale.FromLinear(level.peak), PeakOpacity, layer);
        if (painted) {
            painted =
                AddBar(list, plot, left, right, MeterScale.FromLinear(level.rms), 1.0f, layer);
        }

        const float held = MeterScale.FromLinear(level.heldPeak);
        if (painted && held > 0.0f) {
            const float y = math::Round((plot.size.y - HeldThickness) * (1.0f - held));
            painted = AddRect(list, plot, {left, y}, {right, y + HeldThickness},
                              list.Theme().Get(level.hasClipped ? ui::ThemeSlot::Error
                                                                : ui::ThemeSlot::ForegroundHover),
                              layer);
        }

        if (!painted) {
            return painted;
        }

        left += slot;
    }

    return Result<void>::Success();
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
