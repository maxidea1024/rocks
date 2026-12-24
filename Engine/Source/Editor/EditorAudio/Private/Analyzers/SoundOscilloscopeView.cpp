#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "SoundOscilloscopeView.h"

#include "SoundAnalyzers.h"

#include <Core/Math/MathUtility.h>
#include <Localization/Loc.h>
#include <UiCore/PaintList.h>

namespace rocks::editor {

namespace {

constexpr TextLiteral WindowText = Loc("SoundAnalyzers.WindowLength", "{Milliseconds} ms");
constexpr float WaveThickness = 1.0f;
// 이보다 넓은 그림은 점 사이가 넓어진다.
constexpr uint32 MaxColumns = 1024;

// 채널 번호의 색이다. 모자라면 되풀이한다.
constexpr ui::ThemeSlot ChannelColors[] = {ui::ThemeSlot::AccentBlue,   ui::ThemeSlot::AccentOrange,
                                           ui::ThemeSlot::AccentGreen,  ui::ThemeSlot::AccentPurple,
                                           ui::ThemeSlot::AccentYellow, ui::ThemeSlot::AccentPink,
                                           ui::ThemeSlot::AccentRed,    ui::ThemeSlot::AccentBrown};

} // namespace

SoundOscilloscopeView::SoundOscilloscopeView(
    Allocator& allocator, const SharedPtr<ui::TextShaper>& shaper,
    const SharedPtr<const SoundAnalyzers>& analyzers) noexcept
    : SoundAnalyzerView(allocator, shaper, analyzers,
                        Loc("SoundAnalyzers.OscilloscopeName", "Waveform of each channel")) {
}

Result<void> SoundOscilloscopeView::Initialize() noexcept {
    auto added = AddMark(MarkSide::Left, 0.0f, Text(Invariant("1")));
    if (added) {
        added = AddMark(MarkSide::Left, 0.5f, Text(Invariant("0")));
    }

    if (added) {
        added = AddMark(MarkSide::Left, 1.0f, Text(Invariant("-1")));
    }

    return added ? ShowWindowLength() : Result<void>::Failure(added.Error());
}

Result<void> SoundOscilloscopeView::ShowWindowLength() noexcept {
    return SetCornerText(Text::Format(
        WindowText, {{"Milliseconds", Analyzers().Oscilloscope().Settings().windowMs}}));
}

Result<void> SoundOscilloscopeView::PaintPlot(ui::PaintList& list, const ui::Geometry& plot,
                                              int32 layer) const noexcept {
    const SoundOscilloscope& scope = Analyzers().Oscilloscope();
    const uint32 frames = scope.WindowFrames();
    if (scope.Channels() == 0 || frames < 2) {
        return Result<void>::Success();
    }

    const auto place = [&plot](float x, float sample) noexcept {
        return Vec2{plot.size.x * x,
                    plot.size.y * (0.5f - math::Clamp(sample, -1.0f, 1.0f) * 0.5f)};
    };
    // 표본이 칸보다 많으면 칸마다 최소와 최대를 잇는다.
    const uint32 columns = math::Min(static_cast<uint32>(math::Ceil(plot.size.x)), MaxColumns);
    const bool reduced = frames > columns;
    Vec2 points[MaxColumns * 2];
    constexpr usize ColorCount = sizeof(ChannelColors) / sizeof(ChannelColors[0]);
    for (uint32 channel = 0; channel < scope.Channels(); ++channel) {
        usize count = 0;
        if (reduced) {
            for (uint32 column = 0; column < columns; ++column) {
                const uint32 begin = column * frames / columns;
                const uint32 end = (column + 1) * frames / columns;
                float low = scope.Sample(channel, begin);
                float high = low;
                for (uint32 frame = begin + 1; frame < end; ++frame) {
                    const float sample = scope.Sample(channel, frame);
                    low = math::Min(low, sample);
                    high = math::Max(high, sample);
                }

                const float x = (static_cast<float>(column) + 0.5f) / static_cast<float>(columns);
                points[count++] = place(x, low);
                points[count++] = place(x, high);
            }
        } else {
            for (uint32 frame = 0; frame < frames; ++frame) {
                points[count++] = place(static_cast<float>(frame) / static_cast<float>(frames - 1),
                                        scope.Sample(channel, frame));
            }
        }

        if (auto added =
                list.TryAddLines(plot, Span<const Vec2>(points, count),
                                 {.color = list.Theme().Get(ChannelColors[channel % ColorCount]),
                                  .thickness = WaveThickness},
                                 layer);
            !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
