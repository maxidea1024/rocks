#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "SoundLoudnessView.h"

#include "SoundAnalyzers.h"
#include "SoundLevelScale.h"

#include <Core/Math/MathUtility.h>
#include <Localization/Loc.h>
#include <UiCore/PaintList.h>

namespace rocks::editor {

namespace {

// UE LoudnessScaleRange의 기본값이다.
constexpr SoundLevelScale LoudnessScale{.bottomDb = -60.0f, .topDb = 0.0f};
constexpr float MaxBarWidth = 24.0f;
constexpr float TargetThickness = 1.0f;

} // namespace

SoundLoudnessView::SoundLoudnessView(Allocator& allocator, const SharedPtr<ui::TextShaper>& shaper,
                                     const SharedPtr<const SoundAnalyzers>& analyzers) noexcept
    : SoundAnalyzerView(allocator, shaper, analyzers,
                        Loc("SoundAnalyzers.LoudnessName", "Momentary and short term loudness")) {
}

Result<void> SoundLoudnessView::Initialize() noexcept {
    struct Row {
        float loudness;
        TextLiteral text;
    };

    const Row rows[] = {{0.0f, Invariant("0")},
                        {-20.0f, Invariant("-20")},
                        {-40.0f, Invariant("-40")},
                        {-60.0f, Invariant("-60")}};
    for (const Row& row : rows) {
        if (auto added = AddMark(MarkSide::Left, 1.0f - LoudnessScale.FromDecibels(row.loudness),
                                 Text(row.text));
            !added) {
            return added;
        }
    }

    auto added =
        AddMark(MarkSide::BottomText, 0.25f, Text(Loc("SoundAnalyzers.MomentaryShort", "M")));
    return added ? AddMark(MarkSide::BottomText, 0.75f,
                           Text(Loc("SoundAnalyzers.ShortTermShort", "S")))
                 : Result<void>::Failure(added.Error());
}

void SoundLoudnessView::SetTarget(float target) noexcept {
    if (target != target_) {
        target_ = target;
        InvalidatePaint();
    }
}

Result<void> SoundLoudnessView::PaintPlot(ui::PaintList& list, const ui::Geometry& plot,
                                          int32 layer) const noexcept {
    const SoundLoudnessValues& values = Analyzers().Loudness().Values();
    const Optional<float>* const bars[] = {&values.momentary, &values.shortTerm};
    constexpr float BarCount = 2.0f;
    const float slot = plot.size.x / BarCount;
    const float width = math::Min(slot * 0.6f, MaxBarWidth);
    float middle = slot * 0.5f;
    for (const Optional<float>* bar : bars) {
        const float top = *bar ? LoudnessScale.FromDecibels(**bar) : 0.0f;
        if (top > 0.0f) {
            const float left = math::Round(middle - width * 0.5f);
            const float right = left + width;
            const float y = plot.size.y * (1.0f - top);
            const Vec2 corners[] = {{left, y}, {right, y},           {right, plot.size.y},
                                    {left, y}, {right, plot.size.y}, {left, plot.size.y}};
            if (auto added = list.TryAddTriangles(
                    plot, corners, list.Theme().Get(ui::ThemeSlot::AccentGreen), layer);
                !added) {
                return added;
            }
        }

        middle += slot;
    }

    const float y = math::Round(plot.size.y * (1.0f - LoudnessScale.FromDecibels(target_)));
    const Vec2 line[] = {{0.0f, y}, {plot.size.x, y}};
    return list.TryAddLines(plot, line,
                            {.color = list.Theme().Get(ui::ThemeSlot::AccentOrange),
                             .thickness = TargetThickness,
                             .antialias = false},
                            layer);
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
